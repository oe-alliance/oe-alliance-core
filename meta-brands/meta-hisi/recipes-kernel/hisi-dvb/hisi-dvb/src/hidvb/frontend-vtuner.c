// SPDX-License-Identifier: GPL-2.0-or-later
/*
 * Virtual tuners for USB tuners: /dev/vtunerN. Enigma2 (eDVBUsbAdapter) opens the device, names the tuner,
 * reads the list of the PIDs that the demuxes need and writes the transport stream of the USB tuner.
 * The stream goes to a memory port of the SDK demux. Enigma2 tunes the USB tuner itself,
 * the frontend registered here only gives it a number.
 */
#include <linux/kfifo.h>
#include <linux/kthread.h>
#include <linux/miscdevice.h>
#include <linux/module.h>
#include <linux/poll.h>
#include <linux/seq_file.h>
#include <linux/uaccess.h>
#include <linux/vmalloc.h>

#include "dvb_frontend.h"
#include "board-profile.h"
#include "frontend-ram.h"
#include "frontend-vtuner.h"

#define TS_PACKET_SIZE	188
#define TS_FULL_PID	0x2000
#define CHUNK_SIZE	(TS_PACKET_SIZE * 256)
/* 2 MB, about 0.3 s of a whole transponder */
#define FIFO_SIZE	(2 * 1024 * 1024)
#define WRITE_TIMEOUT	(HZ / 5)
#define STALL_TIMEOUT	HZ
#define MAX_PIDS	128
/* number of PIDs in a message */
#define MESSAGE_PIDS	30
#define MESSAGE_PIDLIST	14
#define NO_PID		0xffff

/* Enigma2 uses the numbers from 1 or, with VMSG_TYPE2, those from 11. */
enum {
	VTUNER_GET_MESSAGE = 1,
	VTUNER_SET_NAME = 3,
	VTUNER_SET_TYPE,
	VTUNER_SET_HAS_OUTPUTS,
	VTUNER_SET_FE_INFO,
	VTUNER_SET_NUM_MODES,
	VTUNER_SET_MODES,
	VTUNER_TYPE2 = 10,
	VTUNER_SET_DELSYS = 32,
	VTUNER_SET_ADAPTER,
};

struct vtuner_message {
	s32 type;
	u16 pids[MESSAGE_PIDS];
};

struct vtuner {
	struct miscdevice misc;
	char device[12];
	struct dvb_adapter *adapter;
	unsigned int source;
	unsigned long open;
	/* the user of the device: ioctl and write */
	struct mutex lock;
	struct dvb_frontend fe;
	bool registered;
	char name[64];
	char type[8];
	u8 *input;
	unsigned int filled;
	/* PIDs of the running feeds */
	spinlock_t pid_lock;
	struct { u16 pid; u16 users; } pids[MAX_PIDS];
	unsigned int feeds;
	bool changed;
	wait_queue_head_t message;
	/* stream on its way to the memory port, only the thread uses the port */
	struct kfifo fifo;
	void *fifo_memory;
	u8 *chunk;
	wait_queue_head_t space, data;
	struct task_struct *thread;
	struct completion ready;
	int result;
	bool flush;
	struct file sdk_file;
	struct hidvb_ram_ts ram;
};

static struct vtuner *vtuners[HIDVB_BOARD_VTUNERS + 1];
static unsigned int vtuner_first;

static struct vtuner *vtuner_find(unsigned int source)
{
	unsigned int index = source - vtuner_first;

	return source >= vtuner_first && index < HIDVB_BOARD_VTUNERS ? vtuners[index] : NULL;
}

int hidvb_vtuner_port(unsigned int source)
{
	struct vtuner *v = vtuner_find(source);

	return v ? v->ram.port : -ENODEV;
}

void hidvb_vtuner_pid(unsigned int source, u16 pid, bool start)
{
	struct vtuner *v = vtuner_find(source);
	unsigned int i, unused = MAX_PIDS;

	if (!v)
		return;
	spin_lock(&v->pid_lock);
	for (i = 0; i < MAX_PIDS; i++) {
		if (v->pids[i].users && v->pids[i].pid == pid)
			break;
		if (!v->pids[i].users && unused == MAX_PIDS)
			unused = i;
	}
	if (start) {
		if (i == MAX_PIDS && unused < MAX_PIDS) {
			i = unused;
			v->pids[i].pid = pid;
			v->changed = true;
		}
		if (i < MAX_PIDS) {
			v->pids[i].users++;
			v->feeds++;
		}
	} else if (i < MAX_PIDS) {
		if (!--v->pids[i].users)
			v->changed = true;
		/* the rest of the old channel must not reach the next one */
		if (!--v->feeds)
			v->flush = true;
	}
	spin_unlock(&v->pid_lock);
	wake_up(&v->message);
	wake_up(&v->data);
}

static void vtuner_get_pids(struct vtuner *v, struct vtuner_message *message)
{
	unsigned int i, count = 0;

	message->type = MESSAGE_PIDLIST;
	memset(message->pids, 0xff, sizeof(message->pids));
	spin_lock(&v->pid_lock);
	for (i = 0; i < MAX_PIDS; i++) {
		if (!v->pids[i].users)
			continue;
		if (count < MESSAGE_PIDS)
			message->pids[count] = v->pids[i].pid;
		count++;
	}
	v->changed = false;
	spin_unlock(&v->pid_lock);
	if (count > MESSAGE_PIDS) {
		/* more than a message holds: the whole transponder */
		memset(message->pids, 0xff, sizeof(message->pids));
		message->pids[0] = TS_FULL_PID;
	}
}

static int vtuner_ram_reset(struct vtuner *v)
{
	int ret = hidvb_ram_reset(&v->ram);

	/* a live stream comes at its own pace */
	v->ram.preroll_done = true;
	return ret;
}

static void vtuner_feed(struct vtuner *v)
{
	unsigned int length = kfifo_out(&v->fifo, v->chunk, CHUNK_SIZE), done = 0;
	unsigned long stalled = jiffies + STALL_TIMEOUT;
	int ret;

	wake_up(&v->space);
	while (done < length && !READ_ONCE(v->flush) && !kthread_should_stop()) {
		ret = hidvb_ram_write(&v->ram, v->chunk + done, length - done);
		if (ret > 0) {
			done += ret;
			stalled = jiffies + STALL_TIMEOUT;
		} else if (ret == -EAGAIN && time_before(jiffies, stalled)) {
			usleep_range(2000, 4000);
		} else {
			/* a reader of a demux does not take its data: go on with the present stream */
			pr_warn_ratelimited("hi-dvb: %s: demux does not take the stream (%d)\n", v->device, ret);
			WRITE_ONCE(v->flush, true);
		}
	}
}

static int vtuner_thread(void *data)
{
	struct vtuner *v = data;

	/* the SDK gives the buffer of the memory port to the thread that opened the demux */
	v->result = HI_DRV_DMX_Open(&v->sdk_file) == HI_SUCCESS ? 0 : -EIO;
	if (!v->result) {
		/* the DVR devices prefer the ports from 0 up */
		v->result = hidvb_ram_open(&v->ram, 4 - (v->source - vtuner_first), &v->sdk_file);
		if (!v->result)
			v->result = vtuner_ram_reset(v);
		if (v->result) {
			hidvb_ram_close(&v->ram);
			HI_DRV_DMX_Close(&v->sdk_file);
		}
	}
	complete(&v->ready);
	while (!kthread_should_stop()) {
		wait_event_interruptible(v->data, kthread_should_stop() ||
					 (!v->result && (READ_ONCE(v->flush) || !kfifo_is_empty(&v->fifo))));
		if (kthread_should_stop())
			break;
		if (READ_ONCE(v->flush)) {
			WRITE_ONCE(v->flush, false);
			kfifo_reset_out(&v->fifo);
			wake_up(&v->space);
			if (vtuner_ram_reset(v))
				pr_err_ratelimited("hi-dvb: %s: memory port reset failed\n", v->device);
		} else {
			vtuner_feed(v);
		}
	}
	if (!v->result) {
		hidvb_ram_close(&v->ram);
		HI_DRV_DMX_Close(&v->sdk_file);
	}
	return 0;
}

/* Whole packets only, otherwise the memory port loses the packet limits. */
static int vtuner_queue(struct vtuner *v, const u8 *data, unsigned int length)
{
	long ret;

	if (!READ_ONCE(v->feeds))
		return 0;
	/* never longer: Enigma2 reads the list of the PIDs with the same thread */
	ret = wait_event_interruptible_timeout(v->space, kfifo_avail(&v->fifo) >= length, WRITE_TIMEOUT);
	if (ret < 0)
		return ret;
	if (!ret) {
		pr_warn_ratelimited("hi-dvb: %s: %u bytes lost\n", v->device, length);
		return 0;
	}
	kfifo_in(&v->fifo, data, length);
	wake_up(&v->data);
	return 0;
}

static ssize_t vtuner_write(struct file *file, const char __user *buf, size_t count, loff_t *pos)
{
	struct vtuner *v = container_of(file->private_data, struct vtuner, misc);
	unsigned int amount, start, end;
	size_t done = 0;
	int ret = 0;

	if (mutex_lock_interruptible(&v->lock))
		return -ERESTARTSYS;
	while (done < count && !ret) {
		amount = min_t(size_t, count - done, CHUNK_SIZE - v->filled);
		if (copy_from_user(v->input + v->filled, buf + done, amount)) {
			ret = -EFAULT;
			break;
		}
		v->filled += amount;
		done += amount;
		for (start = 0; !ret && v->filled - start >= TS_PACKET_SIZE; start = end) {
			for (end = start; v->filled - end >= TS_PACKET_SIZE && v->input[end] == 0x47; )
				end += TS_PACKET_SIZE;
			if (end == start)
				end++;	/* not at the start of a packet */
			else
				ret = vtuner_queue(v, v->input + start, end - start);
		}
		v->filled -= start;
		memmove(v->input, v->input + start, v->filled);
	}
	mutex_unlock(&v->lock);
	return done ? done : ret;
}

static unsigned int vtuner_poll(struct file *file, poll_table *wait)
{
	struct vtuner *v = container_of(file->private_data, struct vtuner, misc);
	unsigned int mask = 0;

	poll_wait(file, &v->message, wait);
	poll_wait(file, &v->space, wait);
	if (READ_ONCE(v->changed))
		mask |= POLLPRI;
	if (kfifo_avail(&v->fifo) >= CHUNK_SIZE)
		mask |= POLLOUT | POLLWRNORM;
	return mask;
}

static int vtuner_read_status(struct dvb_frontend *fe, enum fe_status *status)
{
	*status = 0;
	return 0;
}

static int vtuner_register(struct vtuner *v)
{
	struct dvb_frontend_ops *ops = &v->fe.ops;
	int ret;

	if (v->registered)
		return -EBUSY;
	memset(&v->fe, 0, sizeof(v->fe));
	strlcpy(ops->info.name, v->name[0] ? v->name : "USB tuner", sizeof(ops->info.name));
	if (!strncmp(v->type, "DVB-S", 5)) {
		ops->delsys[0] = SYS_DVBS;
		ops->delsys[1] = SYS_DVBS2;
		ops->info.frequency_min = 950000;
		ops->info.frequency_max = 2150000;
	} else {
		ops->delsys[0] = !strncmp(v->type, "DVB-C", 5) ? SYS_DVBC_ANNEX_A :
				 !strncmp(v->type, "ATSC", 4) ? SYS_ATSC : SYS_DVBT;
		ops->delsys[1] = !strncmp(v->type, "DVB-T", 5) ? SYS_DVBT2 : 0;
		ops->info.frequency_min = 42000000;
		ops->info.frequency_max = 1002000000;
	}
	ops->read_status = vtuner_read_status;
	v->fe.id = v->source;
	ret = dvb_register_frontend(v->adapter, &v->fe);
	v->registered = !ret;
	return ret;
}

static long vtuner_get_string(char *to, size_t size, unsigned long arg)
{
	long length = strncpy_from_user(to, (const char __user *)arg, size - 1);

	to[length < 0 ? 0 : length] = 0;
	return length < 0 ? length : 0;
}

static long vtuner_ioctl(struct file *file, unsigned int cmd, unsigned long arg)
{
	struct vtuner *v = container_of(file->private_data, struct vtuner, misc);
	struct vtuner_message message;
	char type[sizeof(v->type)];
	long ret = 0;

	if (cmd > VTUNER_TYPE2 && cmd <= VTUNER_TYPE2 + VTUNER_SET_MODES)
		cmd -= VTUNER_TYPE2;
	/* without the lock, a write goes on meanwhile */
	if (cmd == VTUNER_GET_MESSAGE && wait_event_interruptible(v->message, READ_ONCE(v->changed)))
		return -ERESTARTSYS;
	if (mutex_lock_interruptible(&v->lock))
		return -ERESTARTSYS;
	switch (cmd) {
	case VTUNER_GET_MESSAGE:
		vtuner_get_pids(v, &message);
		if (copy_to_user((void __user *)arg, &message, sizeof(message)))
			ret = -EFAULT;
		break;
	case VTUNER_SET_NAME:
		ret = vtuner_get_string(v->name, sizeof(v->name), arg);
		break;
	case VTUNER_SET_TYPE:
		ret = vtuner_get_string(type, sizeof(type), arg);
		if (ret)
			break;
		strcpy(v->type, type);
		ret = vtuner_register(v);
		break;
	case VTUNER_SET_HAS_OUTPUTS:
	case VTUNER_SET_FE_INFO:
	case VTUNER_SET_NUM_MODES:
	case VTUNER_SET_MODES:
	case VTUNER_SET_DELSYS:
	case VTUNER_SET_ADAPTER:
		/* Enigma2 asks the USB tuner itself */
		break;
	default:
		ret = -ENOTTY;
	}
	mutex_unlock(&v->lock);
	return ret;
}

static int vtuner_open(struct inode *inode, struct file *file)
{
	struct vtuner *v = container_of(file->private_data, struct vtuner, misc);

	if (test_and_set_bit(0, &v->open))
		return -EBUSY;
	v->filled = 0;
	/* feeds may be running already */
	WRITE_ONCE(v->changed, true);
	return nonseekable_open(inode, file);
}

static int vtuner_release(struct inode *inode, struct file *file)
{
	struct vtuner *v = container_of(file->private_data, struct vtuner, misc);

	if (v->registered)
		dvb_unregister_frontend(&v->fe);
	v->registered = false;
	v->name[0] = v->type[0] = 0;
	WRITE_ONCE(v->flush, true);
	wake_up(&v->data);
	clear_bit(0, &v->open);
	return 0;
}

static const struct file_operations vtuner_fops = {
	.owner = THIS_MODULE,
	.open = vtuner_open,
	.release = vtuner_release,
	.write = vtuner_write,
	.poll = vtuner_poll,
	.unlocked_ioctl = vtuner_ioctl,
	.llseek = no_llseek,
};

void hidvb_vtuner_nims(struct seq_file *file)
{
	unsigned int i;

	for (i = 0; i < HIDVB_BOARD_VTUNERS; i++) {
		struct vtuner *v = vtuners[i];

		if (v && v->registered)
			seq_printf(file, "NIM Socket %u:\n\tType: %s\n\tName: %s\n\tHas_Outputs: no\n"
				   "\tFrontend_Device: %u\n", HIDVB_BOARD_TUNERS + i, v->type,
				   v->fe.ops.info.name, v->source);
	}
}

static void vtuner_free(struct vtuner *v)
{
	if (v->thread)
		kthread_stop(v->thread);
	vfree(v->fifo_memory);
	vfree(v->input);
	vfree(v->chunk);
	kfree(v);
}

static struct vtuner *vtuner_new(struct dvb_adapter *adapter, unsigned int index)
{
	struct vtuner *v = kzalloc(sizeof(*v), GFP_KERNEL);
	int ret = -ENOMEM;

	if (!v)
		return ERR_PTR(ret);
	v->adapter = adapter;
	v->source = vtuner_first + index;
	mutex_init(&v->lock);
	spin_lock_init(&v->pid_lock);
	init_waitqueue_head(&v->message);
	init_waitqueue_head(&v->space);
	init_waitqueue_head(&v->data);
	init_completion(&v->ready);
	v->fifo_memory = vmalloc(FIFO_SIZE);
	v->input = vmalloc(CHUNK_SIZE);
	v->chunk = vmalloc(CHUNK_SIZE);
	if (!v->fifo_memory || !v->input || !v->chunk)
		goto fail;
	ret = kfifo_init(&v->fifo, v->fifo_memory, FIFO_SIZE);
	if (ret)
		goto fail;
	snprintf(v->device, sizeof(v->device), "vtuner%u", index);
	v->thread = kthread_run(vtuner_thread, v, "hidvb-%s", v->device);
	if (IS_ERR(v->thread)) {
		ret = PTR_ERR(v->thread);
		v->thread = NULL;
		goto fail;
	}
	wait_for_completion(&v->ready);
	ret = v->result;
	if (ret)
		goto fail;
	v->misc.minor = MISC_DYNAMIC_MINOR;
	v->misc.name = v->device;
	v->misc.fops = &vtuner_fops;
	ret = misc_register(&v->misc);
	if (ret)
		goto fail;
	return v;
fail:
	vtuner_free(v);
	return ERR_PTR(ret);
}

int hidvb_vtuner_create(struct dvb_adapter *adapter, unsigned int first)
{
	unsigned int i;

	vtuner_first = first;
	for (i = 0; i < HIDVB_BOARD_VTUNERS; i++) {
		struct vtuner *v = vtuner_new(adapter, i);

		if (IS_ERR(v)) {
			pr_err("hi-dvb: vtuner%u failed (%ld)\n", i, PTR_ERR(v));
			return PTR_ERR(v);
		}
		vtuners[i] = v;
	}
	return 0;
}

/* The module is in use while a device is open, so there is no frontend left. */
void hidvb_vtuner_destroy(void)
{
	unsigned int i;

	for (i = 0; i < HIDVB_BOARD_VTUNERS; i++) {
		if (!vtuners[i])
			continue;
		misc_deregister(&vtuners[i]->misc);
		vtuner_free(vtuners[i]);
		vtuners[i] = NULL;
	}
}

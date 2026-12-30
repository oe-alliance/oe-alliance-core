// SPDX-License-Identifier: GPL-2.0
/* Reconstructed from the SF8008 OEM module and its legacy Enigma2 interface. */
#include <linux/fs.h>
#include <linux/init.h>
#include <linux/kfifo.h>
#include <linux/miscdevice.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/platform_device.h>
#include <linux/poll.h>
#include <linux/slab.h>
#include <linux/uaccess.h>
#include <linux/workqueue.h>
#include "cec_wire.h"

extern int HI_HDMI_DRV_CEC_CmdSend(int id, struct hi_cec_command *command);
extern int HI_HDMI_DRV_CEC_CmdGet(int id, struct hi_cec_command *command);
extern int HI_HDMI_DRV_CEC_CmdTryGet(int id, struct hi_cec_command *command);
extern int HI_HDMI_DRV_CEC_GetStatus(int id, struct hi_cec_status *status);
extern int HI_HDMI_DRV_CEC_CecValidCheck(int id);
extern int HI_HDMI_DRV_CEC_PollWait(struct file *file, int id, poll_table *wait);
extern int HI_HDMI_DRV_CEC_Enable(int id);
extern int HI_HDMI_DRV_Edid_Update(int id);

/* The SDK holds one message until the bus has taken it and refuses all others.
 * Enigma2 sends several in a row and does not repeat a refused one, so they wait here.
 */
#define CEC_SEND_QUEUE 16
#define CEC_SEND_RETRY_MS 100
#define CEC_SEND_TRIES 20

struct hdmicec_state {
	struct miscdevice misc;
	struct mutex lock;
	u8 pending[CEC_LEGACY_FRAME_SIZE];
	unsigned int offset;
	unsigned int remaining;
	DECLARE_KFIFO(send, struct hi_cec_command, CEC_SEND_QUEUE);
	struct delayed_work send_work;
	unsigned int send_tries;
};

/* Only reader of the queue; hdmicec_write() is the only writer and holds the lock. */
static void hdmicec_send(struct work_struct *work)
{
	struct hdmicec_state *state = container_of(to_delayed_work(work), struct hdmicec_state, send_work);
	struct hi_cec_command command;

	if (!kfifo_peek(&state->send, &command))
		return;
	if (!HI_HDMI_DRV_CEC_CmdSend(0, &command) || ++state->send_tries >= CEC_SEND_TRIES) {
		state->send_tries = 0;
		kfifo_skip(&state->send);
	}
	if (!kfifo_is_empty(&state->send))
		schedule_delayed_work(&state->send_work, msecs_to_jiffies(CEC_SEND_RETRY_MS));
}

static struct platform_device *hdmicec_device;
static int hdmicec_enabled;

void hi_hdmicec_enable(void);
void hi_hdmicec_enable(void)
{
	WRITE_ONCE(hdmicec_enabled, 1);
}
EXPORT_SYMBOL(hi_hdmicec_enable);

static int hdmicec_open(struct inode *inode, struct file *file)
{
	struct miscdevice *misc = file->private_data;
	struct hdmicec_state *state = container_of(misc, struct hdmicec_state, misc);
	int result;

	file->private_data = state;
	result = HI_HDMI_DRV_CEC_Enable(0);
	if (result)
		return -EPERM;
	/* The reconstructed DVB core has no OEM private configuration ioctl.
	 * A successful real controller enable is sufficient to expose this ABI. */
	hi_hdmicec_enable();
	return 0;
}

static int hdmicec_release(struct inode *inode, struct file *file)
{
	/* The OEM leaves CEC running when the last descriptor closes. */
	return 0;
}

static ssize_t hdmicec_read(struct file *file, char __user *buffer,
		size_t count, loff_t *position)
{
	struct hdmicec_state *state = file->private_data;
	struct hi_cec_status status = { 0 };
	struct hi_cec_command command = { 0 };
	ssize_t result = -EFAULT;
	int length;

	if (!state || !READ_ONCE(hdmicec_enabled))
		return -EFAULT;
	if (!count)
		return 0;
	if (mutex_lock_interruptible(&state->lock))
		return -ERESTARTSYS;
	if (!state->remaining) {
		if (HI_HDMI_DRV_CEC_GetStatus(0, &status) || !status.enabled)
			goto out;
		result = (file->f_flags & O_NONBLOCK) ?
			HI_HDMI_DRV_CEC_CmdTryGet(0, &command) : HI_HDMI_DRV_CEC_CmdGet(0, &command);
		if (result) {
			if (result != -EAGAIN && result != -ERESTARTSYS && result != -EINTR)
				result = -EFAULT;
			goto out;
		}
		length = cec_wire_encode(&command, state->pending);
		if (length < 0) {
			result = -EIO;
			goto out;
		}
		state->offset = 0;
		state->remaining = length;
	}
	/* E2 reads the two-byte header and then exactly the reported payload. */
	if (count > state->remaining ||
			copy_to_user(buffer, state->pending + state->offset, count)) {
		result = -EFAULT;
		goto out;
	}
	state->offset += count;
	state->remaining -= count;
	if (!state->remaining)
		state->offset = 0;
	result = count;
out:
	mutex_unlock(&state->lock);
	return result;
}

static ssize_t hdmicec_write(struct file *file, const char __user *buffer,
		size_t count, loff_t *position)
{
	struct hdmicec_state *state = file->private_data;
	struct hi_cec_status status = { 0 };
	struct hi_cec_command command = { 0 };
	u8 wire[CEC_LEGACY_MAX_WRITE];
	ssize_t result = -EPERM;

	if (!state || !READ_ONCE(hdmicec_enabled))
		return -EFAULT;
	/* Bound the OEM's unchecked user copy and reject truncated messages. */
	if (count < 3 || count > sizeof(wire))
		return -EINVAL;
	if (mutex_lock_interruptible(&state->lock))
		return -ERESTARTSYS;
	if (copy_from_user(wire, buffer, count))
		goto out;
	if (wire[1] < 1 || wire[1] > 16)
		goto out;
	if (count < 2U + wire[1]) {
		result = -EINVAL;
		goto out;
	}
	if (HI_HDMI_DRV_CEC_GetStatus(0, &status) || !status.enabled)
		goto out;
	if (cec_wire_decode(wire, count, status.logical, &command) < 0)
		goto out;
	if (!kfifo_put(&state->send, command)) {
		result = -EAGAIN;
		goto out;
	}
	schedule_delayed_work(&state->send_work, 0);
	result = count;
out:
	mutex_unlock(&state->lock);
	return result;
}

static long hdmicec_ioctl(struct file *file, unsigned int request,
		unsigned long argument)
{
	struct hdmicec_state *state = file->private_data;
	struct hi_cec_status status = { 0 };
	struct hi_cec_command command = { 0 };
	u8 address[4];
	long result = 0;

	if (!state || !READ_ONCE(hdmicec_enabled))
		return -EFAULT;
	if (mutex_lock_interruptible(&state->lock))
		return -ERESTARTSYS;
	switch (request) {
	case 0:
		/* OEM reset drains hardware RX; a partially read local frame remains. */
		/* Bound work to the actual initial queue count; newly arriving traffic
		 * cannot trap reset in an endless drain, nor can a competing reader
		 * make this operation block on an empty queue. */
		if (HI_HDMI_DRV_CEC_GetStatus(0, &status)) {
			result = -EIO;
			break;
		}
		while (status.enabled && status.received) {
			status.received--;
			if (HI_HDMI_DRV_CEC_CmdTryGet(0, &command))
				break;
		}
		break;
	case 1:
		if (HI_HDMI_DRV_CEC_GetStatus(0, &status)) {
			result = -EFAULT;
			break;
		}
		cec_wire_address(&status, address);
		if (copy_to_user((void __user *)argument, address, sizeof(address)))
			result = -EFAULT;
		break;
	default:
		result = -ENOTTY;
	}
	mutex_unlock(&state->lock);
	return result;
}

static unsigned int hdmicec_poll(struct file *file, poll_table *wait)
{
	struct hi_cec_status status = { 0 };
	struct hdmicec_state *state = file->private_data;
	if (state && READ_ONCE(state->remaining))
		return POLLIN | POLLRDNORM | POLLPRI;

	if (HI_HDMI_DRV_CEC_CecValidCheck(0) != 1)
		return 0;
	if (HI_HDMI_DRV_CEC_PollWait(file, 0, wait) ||
			HI_HDMI_DRV_CEC_GetStatus(0, &status))
		return POLLERR;
	/* Both the genuine hardware queue and a partly read frame are readable. */
	return status.received ? POLLIN | POLLRDNORM | POLLPRI : 0;
}

static int hdmicec_fasync(int fd, struct file *file, int enabled)
{
	/* Original handler is unconditional zero; no SIGIO registration exists. */
	return 0;
}

static const struct file_operations hdmicec_fops = {
	.owner = THIS_MODULE,
	.open = hdmicec_open,
	.release = hdmicec_release,
	.read = hdmicec_read,
	.write = hdmicec_write,
	.unlocked_ioctl = hdmicec_ioctl,
	.poll = hdmicec_poll,
	.fasync = hdmicec_fasync,
};

static int hdmicec_probe(struct platform_device *device)
{
	struct hdmicec_state *state;
	int result;

	BUILD_BUG_ON(sizeof(struct hi_cec_command) != 28);
	BUILD_BUG_ON(sizeof(struct hi_cec_status) != 36);
	state = kzalloc(sizeof(*state), GFP_KERNEL);
	if (!state)
		return -ENOMEM;
	/* Probe-time EDID failure is nonfatal in the OEM. */
	HI_HDMI_DRV_Edid_Update(0);
	mutex_init(&state->lock);
	INIT_KFIFO(state->send);
	INIT_DELAYED_WORK(&state->send_work, hdmicec_send);
	state->misc.minor = MISC_DYNAMIC_MINOR;
	state->misc.name = "hdmi_cec";
	state->misc.fops = &hdmicec_fops;
	state->misc.parent = &device->dev;
	result = misc_register(&state->misc);
	if (result) {
		kfree(state);
		return result;
	}
	platform_set_drvdata(device, state);
	return 0;
}

static int hdmicec_remove(struct platform_device *device)
{
	struct hdmicec_state *state = platform_get_drvdata(device);

	misc_deregister(&state->misc);
	cancel_delayed_work_sync(&state->send_work);
	platform_set_drvdata(device, NULL);
	kfree(state);
	return 0;
}

static int hdmicec_suspend(struct platform_device *device, pm_message_t state)
{
	return 0;
}

static int hdmicec_resume(struct platform_device *device)
{
	return 0;
}

static struct platform_driver hdmicec_driver = {
	.probe = hdmicec_probe,
	.remove = hdmicec_remove,
	.suspend = hdmicec_suspend,
	.resume = hdmicec_resume,
	.driver = {
		.name = "hdmi_cec",
		.owner = THIS_MODULE,
		.suppress_bind_attrs = true,
	},
};

static int __init hdmicec_init(void)
{
	int result = platform_driver_register(&hdmicec_driver);

	if (result)
		return result;
	hdmicec_device = platform_device_register_simple("hdmi_cec", -1, NULL, 0);
	if (IS_ERR(hdmicec_device)) {
		result = PTR_ERR(hdmicec_device);
		platform_driver_unregister(&hdmicec_driver);
		return result;
	}
	if (!platform_get_drvdata(hdmicec_device)) {
		platform_device_unregister(hdmicec_device);
		platform_driver_unregister(&hdmicec_driver);
		return -ENODEV;
	}
	return 0;
}

static void __exit hdmicec_exit(void)
{
	platform_device_unregister(hdmicec_device);
	platform_driver_unregister(&hdmicec_driver);
}

module_init(hdmicec_init);
module_exit(hdmicec_exit);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("Reconstructed SF8008 legacy Enigma2 HDMI CEC bridge");
MODULE_AUTHOR("HiSilicon driver reconstruction project");

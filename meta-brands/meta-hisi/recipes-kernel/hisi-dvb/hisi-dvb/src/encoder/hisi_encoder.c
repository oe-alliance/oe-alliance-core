// SPDX-License-Identifier: GPL-2.0-only
/*
 * Reconstructed encoder userspace transport for the existing SF8008 kernel.
 * Interface evidence: OEM hisi_encoder.ko SHA256
 * 49560e5d2652996c2663419c0421f5898fd3a8206d071e57d5404f2486d6fe80.
 * This module transports an encoded byte stream; it does not operate VENC.
 * See ../hisi_encoder-contract.txt for evidence and deliberate safety changes.
 */
#include <linux/errno.h>
#include <linux/fs.h>
#include <linux/init.h>
#include <linux/kernel.h>
#include <linux/miscdevice.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/platform_device.h>
#include <linux/poll.h>
#include <linux/sched.h>
#include <linux/slab.h>
#include <linux/vmalloc.h>
#include <linux/wait.h>

#include "dvb_ringbuffer.h"

#define ENCODER_NAME "hisi-encoder"
#define ENCODER_COUNT 2
#define ENCODER_BUFFER_SIZE (4 * 1024 * 1024)

struct encoder_state {
	struct miscdevice misc;
	char name[16];
	struct mutex io_lock;
	struct mutex read_lock;
	struct dvb_ringbuffer ring;
	bool reader_open;
	bool dead;
};

static int encoder_open(struct inode *inode, struct file *file)
{
	struct encoder_state *state = container_of(file->private_data,
			struct encoder_state, misc);
	unsigned int mode = file->f_flags & O_ACCMODE;
	void *buffer;
	int ret = 0;

	if (mutex_lock_interruptible(&state->io_lock))
		return -ERESTARTSYS;
	if (state->dead || mode == O_RDWR) {
		ret = -ENODEV;
		goto unlock;
	}
	if (mode == O_RDONLY) {
		if (state->reader_open) {
			ret = -EBUSY;
			goto unlock;
		}
		buffer = vmalloc(ENCODER_BUFFER_SIZE);
		if (!buffer) {
			ret = -ENOMEM;
			goto unlock;
		}
		/* Keep the wait queue intact: writer pollers may already be waiting. */
		state->ring.data = buffer;
		state->ring.size = ENCODER_BUFFER_SIZE;
		state->ring.pread = 0;
		state->ring.pwrite = 0;
		state->ring.error = 0;
		state->reader_open = true;
	}
	file->private_data = state;
unlock:
	mutex_unlock(&state->io_lock);
	return ret;
}

static int encoder_release(struct inode *inode, struct file *file)
{
	struct encoder_state *state = file->private_data;
	void *buffer = NULL;

	if (!state)
		return 0;
	mutex_lock(&state->io_lock);
	if ((file->f_flags & O_ACCMODE) == O_RDONLY) {
		buffer = state->ring.data;
		state->ring.data = NULL;
		state->reader_open = false;
	}
	mutex_unlock(&state->io_lock);
	vfree(buffer);
	wake_up_interruptible(&state->ring.queue);
	return 0;
}

static ssize_t encoder_read(struct file *file, char __user *buffer,
		size_t count, loff_t *position)
{
	struct encoder_state *state = file->private_data;
	size_t done = 0;
	ssize_t ret = 0;
	size_t chunk;

	if (!state)
		return 0;
	if (mutex_lock_interruptible(&state->read_lock))
		return -ERESTARTSYS;
	for (;;) {
		if (mutex_lock_interruptible(&state->io_lock)) {
			ret = -ERESTARTSYS;
			break;
		}
		if (state->dead) {
			ret = -ENODEV;
			goto unlock_done;
		}
		if (!state->ring.data)
			goto unlock_done;
		if (state->ring.error) {
			ret = state->ring.error;
			dvb_ringbuffer_flush(&state->ring);
			goto unlock_done;
		}
		if (done == count)
			goto unlock_done;
		if (dvb_ringbuffer_empty(&state->ring)) {
			mutex_unlock(&state->io_lock);
			if (file->f_flags & O_NONBLOCK) {
				ret = -EAGAIN;
				break;
			}
			ret = wait_event_interruptible(state->ring.queue,
				READ_ONCE(state->dead) ||
				!READ_ONCE(state->ring.data) ||
				READ_ONCE(state->ring.error) ||
				!dvb_ringbuffer_empty(&state->ring));
			if (ret)
				break;
			continue;
		}
		chunk = min_t(size_t, count - done,
				dvb_ringbuffer_avail(&state->ring));
		ret = dvb_ringbuffer_read_user(&state->ring, buffer + done, chunk);
		mutex_unlock(&state->io_lock);
		if (ret < 0)
			break;
		done += ret;
		/* Match the original: a blocking read fills the requested length. */
		if (done == count) {
			ret = 0;
			break;
		}
	}
	mutex_unlock(&state->read_lock);
	return done ? (ssize_t)done : ret;

unlock_done:
	mutex_unlock(&state->io_lock);
	mutex_unlock(&state->read_lock);
	return done ? (ssize_t)done : ret;
}

static ssize_t encoder_write(struct file *file, const char __user *buffer,
		size_t count, loff_t *position)
{
	struct encoder_state *state = file->private_data;
	ssize_t ret;

	if (!state)
		return 0;
	if ((file->f_flags & O_ACCMODE) != O_WRONLY)
		return -EINVAL;
	/* User copies may fault/sleep; the original uses a spinlock here. */
	mutex_lock(&state->io_lock);
	if (state->dead) {
		mutex_unlock(&state->io_lock);
		return -ENODEV;
	}
	if (!state->ring.error && count && state->ring.data) {
		if (count > (size_t)dvb_ringbuffer_free(&state->ring))
			state->ring.error = -EOVERFLOW;
		else {
			ret = dvb_ringbuffer_write_user(&state->ring, buffer, count);
			if (ret < 0)
				state->ring.error = ret;
		}
	}
	mutex_unlock(&state->io_lock);
	wake_up_interruptible(&state->ring.queue);
	/* OEM ABI: no reader/error/overflow still acknowledges the full write. */
	return count;
}

static unsigned int encoder_poll(struct file *file, poll_table *wait)
{
	struct encoder_state *state = file->private_data;
	unsigned int mask = 0;

	if (!state)
		return POLLERR;
	poll_wait(file, &state->ring.queue, wait);
	mutex_lock(&state->io_lock);
	if (state->dead)
		mask = POLLERR;
	else if ((file->f_flags & O_ACCMODE) != O_RDONLY)
		mask = POLLOUT | POLLWRNORM | POLLPRI;
	else {
		if (state->ring.error)
			mask = POLLIN | POLLRDNORM | POLLPRI | POLLERR;
		if (!dvb_ringbuffer_empty(&state->ring))
			mask |= POLLIN | POLLRDNORM | POLLPRI;
	}
	mutex_unlock(&state->io_lock);
	return mask;
}

/* Each of these original handlers consists of an unconditional return 0. */
static long encoder_ioctl(struct file *file, unsigned int command,
		unsigned long argument)
{
	return 0;
}

static int encoder_fasync(int fd, struct file *file, int on)
{
	return 0;
}

static int encoder_suspend(struct platform_device *device, pm_message_t state)
{
	return 0;
}

static int encoder_resume(struct platform_device *device)
{
	return 0;
}

static const struct file_operations encoder_fops = {
	.owner = THIS_MODULE,
	.read = encoder_read,
	.write = encoder_write,
	.poll = encoder_poll,
	.unlocked_ioctl = encoder_ioctl,
	.open = encoder_open,
	.release = encoder_release,
	.fasync = encoder_fasync,
};

static int encoder_probe(struct platform_device *device)
{
	struct encoder_state *state;
	int ret;

	state = kzalloc(sizeof(*state), GFP_KERNEL);
	if (!state)
		return -ENOMEM;
	mutex_init(&state->io_lock);
	mutex_init(&state->read_lock);
	dvb_ringbuffer_init(&state->ring, NULL, 8192);
	state->misc.minor = MISC_DYNAMIC_MINOR;
	snprintf(state->name, sizeof(state->name), "encoder%d", device->id);
	state->misc.name = state->name;
	state->misc.fops = &encoder_fops;
	platform_set_drvdata(device, state);
	ret = misc_register(&state->misc);
	if (ret) {
		platform_set_drvdata(device, NULL);
		kfree(state);
	}
	return ret;
}

static int encoder_remove(struct platform_device *device)
{
	struct encoder_state *state = platform_get_drvdata(device);

	if (!state)
		return 0;
	misc_deregister(&state->misc);
	mutex_lock(&state->io_lock);
	state->dead = true;
	mutex_unlock(&state->io_lock);
	wake_up_interruptible(&state->ring.queue);
	vfree(state->ring.data);
	platform_set_drvdata(device, NULL);
	kfree(state);
	return 0;
}

static struct platform_driver encoder_driver = {
	.probe = encoder_probe,
	.remove = encoder_remove,
	.suspend = encoder_suspend,
	.resume = encoder_resume,
	.driver = {
		.name = ENCODER_NAME,
		.owner = THIS_MODULE,
		.suppress_bind_attrs = true,
	},
};

static struct platform_device *encoder_device[ENCODER_COUNT];

static void encoder_exit(void)
{
	int i;

	platform_driver_unregister(&encoder_driver);
	for (i = 0; i < ENCODER_COUNT; i++)
		platform_device_unregister(encoder_device[i]);
}

static int __init encoder_init(void)
{
	int ret, i;

	ret = platform_driver_register(&encoder_driver);
	if (ret)
		return ret;
	for (i = 0; i < ENCODER_COUNT; i++) {
		encoder_device[i] = platform_device_register_simple(ENCODER_NAME, i, NULL, 0);
		if (IS_ERR(encoder_device[i])) {
			ret = PTR_ERR(encoder_device[i]);
			encoder_device[i] = NULL;
		} else if (!platform_get_drvdata(encoder_device[i])) {
			ret = -ENODEV;
		}
		if (ret) {
			encoder_exit();
			return ret;
		}
	}
	return 0;
}

module_init(encoder_init);
module_exit(encoder_exit);
MODULE_DESCRIPTION("Reconstructed encoder byte-stream transport");
MODULE_AUTHOR("HiSilicon driver reconstruction project");
MODULE_LICENSE("GPL");

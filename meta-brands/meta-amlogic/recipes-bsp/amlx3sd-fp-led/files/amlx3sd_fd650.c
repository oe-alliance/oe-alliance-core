// SPDX-License-Identifier: GPL-2.0
/*
 * Four digit seven segment front display of amlx3sd boxes (Octagon Spirit): an
 * FD650 on two GPIOs (clock and data, bit-banged). Offers what Enigma2 uses for a
 * "7segment" display, as gtx-tm1637 does on the GT Combo:
 *
 *   /dev/dbox/lcd0               text, up to four characters; "12:34" lights
 *                                the colon, a '.' after a character its dot
 *   /proc/stb/lcd/vfd            0 off, 1 on
 *   /proc/stb/lcd/oled_brightness  0..255 (0 off), eight steps on the panel
 *
 * The panel is blanked at power off.
 */
#include <linux/delay.h>
#include <linux/fs.h>
#include <linux/gpio/consumer.h>
#include <linux/kref.h>
#include <linux/map_to_7segment.h>
#include <linux/miscdevice.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/of.h>
#include <linux/platform_device.h>
#include <linux/proc_fs.h>
#include <linux/slab.h>
#include <linux/uaccess.h>

#define DIGITS		4
#define CMD_SYSTEM	0x48	/* second byte: intensity << 4 | display on */
#define CMD_DIGIT0	0x68	/* digits at 0x68, 0x6a, 0x6c, 0x6e */
#define SEG_DOT		0x80
#define COLON_DIGIT	1	/* the dot of the second digit is the colon */

static SEG7_DEFAULT_MAP(fd650_map);

enum { SET_POWER, SET_BRIGHTNESS, SETTINGS };
static const char *const setting_names[SETTINGS] = { "vfd", "oled_brightness" };

struct fd650 {
	struct kref ref;
	struct mutex lock;
	struct gpio_desc *clk, *dio;
	struct miscdevice misc;
	struct proc_dir_entry *dir;
	u8 digits[DIGITS];
	unsigned int brightness;	/* 0..255 */
	bool powered, online;
};

static void bus_delay(void)
{
	usleep_range(5, 15);
}

static void bus_start(struct fd650 *p)
{
	gpiod_set_value_cansleep(p->dio, 1);
	gpiod_set_value_cansleep(p->clk, 1);
	bus_delay();
	gpiod_set_value_cansleep(p->dio, 0);
	bus_delay();
	gpiod_set_value_cansleep(p->clk, 0);
}

static void bus_stop(struct fd650 *p)
{
	gpiod_set_value_cansleep(p->dio, 0);
	bus_delay();
	gpiod_set_value_cansleep(p->clk, 1);
	bus_delay();
	gpiod_set_value_cansleep(p->dio, 1);
	bus_delay();
}

/* MSB first; the ninth clock is the acknowledge of the FD650 (not checked). */
static void bus_byte(struct fd650 *p, u8 byte)
{
	int i;

	for (i = 7; i >= 0; i--) {
		gpiod_set_value_cansleep(p->dio, !!(byte & BIT(i)));
		bus_delay();
		gpiod_set_value_cansleep(p->clk, 1);
		bus_delay();
		gpiod_set_value_cansleep(p->clk, 0);
	}
	gpiod_set_value_cansleep(p->dio, 1);
	bus_delay();
	gpiod_set_value_cansleep(p->clk, 1);
	bus_delay();
	gpiod_set_value_cansleep(p->clk, 0);
}

static void fd650_cmd(struct fd650 *p, u8 a, u8 b)
{
	bus_start(p);
	bus_byte(p, a);
	bus_byte(p, b);
	bus_stop(p);
}

/* Called with the lock held. */
static void fd650_update(struct fd650 *p, const u8 *digits)
{
	unsigned int i, level;

	if (!p->powered || !p->brightness) {
		fd650_cmd(p, CMD_SYSTEM, 0x00);
		return;
	}
	/* E2 uses 0..255, the FD650 eight steps: 1..7, and 0 for the brightest. */
	level = (p->brightness - 1) >> 5;	/* 0..7 */
	fd650_cmd(p, CMD_SYSTEM, (level == 7 ? 0x00 : (level + 1) << 4) | 0x01);
	for (i = 0; i < DIGITS; i++)
		fd650_cmd(p, CMD_DIGIT0 + 2 * i, digits[i]);
}

static void fd650_format(const u8 *input, size_t count, u8 *digits)
{
	unsigned int pos = 0;
	size_t i;

	memset(digits, 0, DIGITS);
	for (i = 0; i < count; i++) {
		int segments;

		if (input[i] == '\n' || input[i] == '\r' || input[i] == 0)
			break;
		if ((input[i] == ':' || input[i] == '.') && pos > 0) {
			if (input[i] == ':' && pos == COLON_DIGIT + 1)
				digits[COLON_DIGIT] |= SEG_DOT;
			else if (input[i] == '.')
				digits[pos - 1] |= SEG_DOT;
			continue;
		}
		if (pos >= DIGITS)
			break;
		segments = map_to_seg7(&fd650_map, input[i]);
		digits[pos++] = segments > 0 ? segments : 0;
	}
}

static void fd650_free(struct kref *ref)
{
	kfree(container_of(ref, struct fd650, ref));
}

static void fd650_put(void *data)
{
	struct fd650 *p = data;

	kref_put(&p->ref, fd650_free);
}

static int lcd_open(struct inode *inode, struct file *file)
{
	struct fd650 *p = container_of(file->private_data, struct fd650, misc);

	/* misc_open serializes this callback against misc_deregister. */
	kref_get(&p->ref);
	file->private_data = p;
	return nonseekable_open(inode, file);
}

static int lcd_release(struct inode *inode, struct file *file)
{
	fd650_put(file->private_data);
	return 0;
}

static ssize_t lcd_write(struct file *file, const char __user *buf, size_t count,
			 loff_t *offset)
{
	struct fd650 *p = file->private_data;
	u8 input[2 * DIGITS + 2], digits[DIGITS];
	size_t length = min(count, sizeof(input));
	int ret = 0;

	if (!length)
		return 0;
	if (copy_from_user(input, buf, length))
		return -EFAULT;
	fd650_format(input, length, digits);
	mutex_lock(&p->lock);
	if (p->online) {
		memcpy(p->digits, digits, DIGITS);
		fd650_update(p, p->digits);
	} else {
		ret = -ENODEV;
	}
	mutex_unlock(&p->lock);
	return ret ? ret : (ssize_t)count;
}

static const struct file_operations lcd_fops = {
	.owner = THIS_MODULE,
	.open = lcd_open,
	.release = lcd_release,
	.write = lcd_write,
	.llseek = no_llseek,
};

struct fd650_control {
	struct fd650 *panel;
	int id;
};

static struct fd650_control controls[SETTINGS];

static ssize_t proc_read(struct file *file, char __user *buf, size_t count, loff_t *offset)
{
	struct fd650_control *ctl = PDE_DATA(file_inode(file));
	struct fd650 *p = ctl->panel;
	char text[8];
	int len;

	mutex_lock(&p->lock);
	len = scnprintf(text, sizeof(text), "%u\n",
			ctl->id == SET_POWER ? p->powered : p->brightness);
	mutex_unlock(&p->lock);
	return simple_read_from_buffer(buf, count, offset, text, len);
}

static ssize_t proc_write(struct file *file, const char __user *buf, size_t count, loff_t *offset)
{
	struct fd650_control *ctl = PDE_DATA(file_inode(file));
	struct fd650 *p = ctl->panel;
	unsigned int value;
	int ret;

	ret = kstrtouint_from_user(buf, count, 10, &value);
	if (ret)
		return ret;
	if (value > (ctl->id == SET_POWER ? 1 : 255))
		return -EINVAL;
	mutex_lock(&p->lock);
	if (ctl->id == SET_POWER)
		p->powered = value;
	else
		p->brightness = value;
	if (p->online)
		fd650_update(p, p->digits);
	mutex_unlock(&p->lock);
	return count;
}

static const struct proc_ops setting_ops = {
	.proc_read = proc_read,
	.proc_write = proc_write,
	.proc_lseek = default_llseek,
};

static int fd650_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	struct fd650 *p;
	int i, ret;

	if (controls[0].panel)
		return -EBUSY;
	p = kzalloc(sizeof(*p), GFP_KERNEL);
	if (!p)
		return -ENOMEM;
	kref_init(&p->ref);
	mutex_init(&p->lock);
	ret = devm_add_action_or_reset(dev, fd650_put, p);
	if (ret)
		return ret;

	p->clk = devm_gpiod_get(dev, "clk", GPIOD_OUT_HIGH);
	if (IS_ERR(p->clk))
		return dev_err_probe(dev, PTR_ERR(p->clk), "no clock GPIO\n");
	p->dio = devm_gpiod_get(dev, "dio", GPIOD_OUT_HIGH);
	if (IS_ERR(p->dio))
		return dev_err_probe(dev, PTR_ERR(p->dio), "no data GPIO\n");

	p->powered = true;
	p->brightness = 255;
	p->online = true;
	/* Until Enigma2 writes: a dash in every digit. */
	memset(p->digits, 0x40, DIGITS);
	mutex_lock(&p->lock);
	fd650_update(p, p->digits);
	mutex_unlock(&p->lock);

	p->dir = proc_mkdir("stb/lcd", NULL);
	if (!p->dir)
		return -ENOMEM;
	for (i = 0; i < SETTINGS; i++) {
		controls[i].panel = p;
		controls[i].id = i;
		if (!proc_create_data(setting_names[i], 0644, p->dir, &setting_ops, &controls[i])) {
			ret = -ENOMEM;
			goto fail;
		}
	}

	p->misc.minor = MISC_DYNAMIC_MINOR;
	p->misc.name = "amlx3sd-lcd0";
	p->misc.nodename = "dbox/lcd0";
	p->misc.parent = dev;
	p->misc.fops = &lcd_fops;
	ret = misc_register(&p->misc);
	if (ret)
		goto fail;
	kref_get(&p->ref);	/* dropped in remove */
	platform_set_drvdata(pdev, p);
	dev_info(dev, "FD650 front display\n");
	return 0;
fail:
	proc_remove(p->dir);
	memset(controls, 0, sizeof(controls));
	return ret;
}

static int fd650_remove(struct platform_device *pdev)
{
	struct fd650 *p = platform_get_drvdata(pdev);

	misc_deregister(&p->misc);
	proc_remove(p->dir);
	mutex_lock(&p->lock);
	fd650_cmd(p, CMD_SYSTEM, 0x00);
	p->online = false;	/* GPIOs are released with the device */
	mutex_unlock(&p->lock);
	memset(controls, 0, sizeof(controls));
	fd650_put(p);
	return 0;
}

/* Power off: blank the panel. */
static void fd650_shutdown(struct platform_device *pdev)
{
	struct fd650 *p = platform_get_drvdata(pdev);

	if (!p)
		return;
	mutex_lock(&p->lock);
	if (p->online)
		fd650_cmd(p, CMD_SYSTEM, 0x00);
	mutex_unlock(&p->lock);
}

static const struct of_device_id fd650_of_match[] = {
	{ .compatible = "oe-alliance,amlx3sd-fd650" },
	{ }
};
MODULE_DEVICE_TABLE(of, fd650_of_match);

static struct platform_driver fd650_driver = {
	.probe = fd650_probe,
	.remove = fd650_remove,
	.shutdown = fd650_shutdown,
	.driver = {
		.name = "amlx3sd-fd650",
		.of_match_table = fd650_of_match,
	},
};
module_platform_driver(fd650_driver);

MODULE_DESCRIPTION("amlx3sd FD650 four digit front display for Enigma2 (/dev/dbox/lcd0)");
MODULE_LICENSE("GPL");

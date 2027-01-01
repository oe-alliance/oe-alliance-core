// SPDX-License-Identifier: GPL-2.0-or-later
/*
 * Two-coloured LED at one GPIO (level of red: HIDVB_BOARD_LED_RED_LEVEL). Enigma2 (FrontPanelLed) reads the possible colours from
 * /proc/stb/fp/led_colors and sets led_color and led_blink. The LED cannot be switched off, so it blinks
 * by changing the colour.
 */
#include <linux/gpio.h>
#include <linux/jiffies.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/seq_file.h>
#include <linux/uaccess.h>
#include <linux/workqueue.h>
#include "panel.h"

#define LED_GREEN	0x00ff00
#define LED_RED		0xff0000
/* unit of the times in led_blink */
#define LED_TICK_MS	31
#define LED_ENDLESS	0xff

enum led_file { LED_COLOR, LED_COLORS, LED_BLINK };

static struct {
	struct delayed_work work;
	struct mutex lock;
	bool red;
	/* blinking: show the other colour, times in ticks, remaining periods */
	bool other;
	u32 blink;
	unsigned int repeats;
} led;

static void led_show(void)
{
	gpio_set_value_cansleep(HIDVB_BOARD_LED_GPIO, (led.red ^ led.other) == HIDVB_BOARD_LED_RED_LEVEL);
}

static void led_blink(struct work_struct *work)
{
	unsigned int on, total;

	mutex_lock(&led.lock);
	on = led.blink >> 16;
	total = (led.blink >> 8) & 0xff;
	if (led.other && led.repeats != LED_ENDLESS)
		led.repeats--;
	led.other = !led.other && led.repeats;
	led_show();
	if (led.other || led.repeats)
		schedule_delayed_work(&led.work, msecs_to_jiffies(LED_TICK_MS *
								  (led.other ? total - on : on)));
	mutex_unlock(&led.lock);
}

static int led_file_show(struct seq_file *file, void *unused)
{
	switch ((unsigned long)file->private) {
	case LED_COLOR:
		seq_printf(file, "%06X\n", led.red ? LED_RED : LED_GREEN);
		break;
	case LED_COLORS:
		seq_printf(file, "%06X %06X\n", LED_GREEN, LED_RED);
		break;
	case LED_BLINK:
		seq_printf(file, "%06X\n", led.blink);
		break;
	}
	return 0;
}

static int led_file_open(struct inode *inode, struct file *file)
{
	return single_open(file, led_file_show, PDE_DATA(inode));
}

static ssize_t led_file_write(struct file *file, const char __user *buf, size_t count, loff_t *pos)
{
	unsigned long id = (unsigned long)((struct seq_file *)file->private_data)->private;
	unsigned int value, on, total;
	int ret = kstrtouint_from_user(buf, count, 16, &value);

	if (ret)
		return ret;
	if (value > 0xffffff)
		return -EINVAL;
	/* a new setting ends the blinking */
	cancel_delayed_work_sync(&led.work);
	mutex_lock(&led.lock);
	led.other = false;
	led.repeats = 0;
	if (id == LED_COLOR) {
		led.blink = 0;
		/* the nearer one of the two colours */
		led.red = (value >> 16) > ((value >> 8) & 0xff);
	} else {
		/* time on, period, number of repeats */
		led.blink = value;
		on = value >> 16;
		total = (value >> 8) & 0xff;
		if (on && on < total)
			led.repeats = value & 0xff;
		if (led.repeats)
			schedule_delayed_work(&led.work, msecs_to_jiffies(LED_TICK_MS * on));
	}
	led_show();
	mutex_unlock(&led.lock);
	return count;
}

static const struct file_operations led_fops = {
	.owner = THIS_MODULE,
	.open = led_file_open,
	.read = seq_read,
	.write = led_file_write,
	.llseek = seq_lseek,
	.release = single_release,
};

static const struct file_operations led_colors_fops = {
	.owner = THIS_MODULE,
	.open = led_file_open,
	.read = seq_read,
	.llseek = seq_lseek,
	.release = single_release,
};

static void led_proc_remove(struct proc_dir_entry *root)
{
	/* also without an entry of the name */
	remove_proc_subtree("fp/led_color", root);
	remove_proc_subtree("fp/led_colors", root);
	remove_proc_subtree("fp/led_blink", root);
}

int panel_led_init(struct proc_dir_entry *root)
{
	int ret;

	if (HIDVB_BOARD_LED_GPIO < 0)
		return -ENODEV;
	mutex_init(&led.lock);
	INIT_DELAYED_WORK(&led.work, led_blink);
	ret = gpio_request_one(HIDVB_BOARD_LED_GPIO,
			       HIDVB_BOARD_LED_RED_LEVEL ? GPIOF_OUT_INIT_LOW : GPIOF_OUT_INIT_HIGH, "panel-led");
	if (ret)
		return ret;
	if (proc_create_data("fp/led_color", 0644, root, &led_fops, (void *)LED_COLOR) &&
	    proc_create_data("fp/led_colors", 0444, root, &led_colors_fops, (void *)LED_COLORS) &&
	    proc_create_data("fp/led_blink", 0644, root, &led_fops, (void *)LED_BLINK))
		return 0;
	led_proc_remove(root);
	gpio_free(HIDVB_BOARD_LED_GPIO);
	return -ENOMEM;
}

void panel_led_exit(void)
{
	led_proc_remove(hidvb_proc_root());
	cancel_delayed_work_sync(&led.work);
	gpio_free(HIDVB_BOARD_LED_GPIO);
}

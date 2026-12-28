// SPDX-License-Identifier: GPL-2.0
/*
 * Front panel RGB LED of amlx3sd boxes. Mecool KM1: three PWM outputs, one per
 * colour. Octagon Spirit: red and blue on two GPIOs (on/off, no green; a colour
 * channel lights at any level above zero). Offers the interface Enigma2's
 * FrontPanelLed uses on other receivers:
 *
 *   /proc/stb/fp/led_color       24 bit RGB, hex
 *   /proc/stb/fp/led_brightness  8 bit, hex
 *   /proc/stb/fp/led_blink       8 bit on time, 8 bit period (both * 31 ms),
 *                                8 bit repeats (FF = until changed), hex
 *   /proc/stb/fp/led_fade        8 bit fade time (* 51 ms), hex
 *
 * Writing a colour or a brightness ends blinking. In GPIO mode also
 *
 *   /proc/stb/fp/led_colors      the colours the LED can show, hex, read only
 *
 * so that Enigma2 offers only these (amlx3sd enigma2.bbappend). A two-colour LED
 * on one pin (Octagon Spirit Pro Max: GPIOD_4 high blue, low red) names the
 * colour it shows with all its GPIOs off in "off-color"; it is listed too. When
 * the colour with the pin on is no mix of the channels either (DreamTV Mini
 * UltraHD: GPIOAO_11 high white, low green), "on-color" names it: then only
 * off-color and on-color are listed, and any colour with the channel set lights
 * the pin.
 *
 * A LED that is dark with its GPIOs off and has one colour (HS86 Pro 16: GPIOD_10
 * low red) says so with "off-is-dark": "off-color" is then only the name Enigma2 gets
 * for the dark LED, and blinking in that colour flashes the channels present.
 *
 * In PWM mode "color-gain" (<red green blue>, 0..255 each, default 255) scales
 * the channels against each other, for a LED whose white is off-white with all
 * three at full (Mecool KM9 Pro: green and blue at 0xa0 for white).
 *
 * FD650 mode (Amiko A5 Combo): the LEDs hang on the segments of an FD650, a chip for
 * a four digit display, on two GPIOs ("fd650-clk-gpios", "fd650-dio-gpios").
 * "<colour>-segments" has the segments of a colour, one byte for each digit, the first
 * digit in the top byte. As in GPIO mode a colour is on or off; led_brightness has the
 * eight steps of the chip.
 */
#include <linux/bits.h>
#include <linux/delay.h>
#include <linux/gpio/consumer.h>
#include <linux/jiffies.h>
#include <linux/kernel.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/namei.h>
#include <linux/of.h>
#include <linux/platform_device.h>
#include <linux/proc_fs.h>
#include <linux/pwm.h>
#include <linux/seq_file.h>
#include <linux/uaccess.h>
#include <linux/workqueue.h>
#include <linux/version.h>

#if LINUX_VERSION_CODE >= KERNEL_VERSION(5, 17, 0)
#define PDE_DATA(inode) pde_data(inode)
#endif
#if LINUX_VERSION_CODE >= KERNEL_VERSION(6, 8, 0)
#define pwm_apply_state pwm_apply_might_sleep
#endif

#define TICK_MS		20
#define BLINK_UNIT_MS	31
#define FADE_UNIT_MS	51
#define LEVEL_MAX	(255 * 256)

enum { RED, GREEN, BLUE, CHANNELS };
static const char *const channel_names[CHANNELS] = { "red", "green", "blue" };

enum { ATTR_COLOR, ATTR_BRIGHTNESS, ATTR_BLINK, ATTR_FADE, ATTRS };
static const char *const attr_names[ATTRS] = {
	"led_color", "led_brightness", "led_blink", "led_fade"
};

#define FD650_DIGITS	4
#define FD650_SYSTEM	0x48	/* second byte: intensity << 4 | display on */
#define FD650_DIGIT0	0x68	/* digits at 0x68, 0x6a, 0x6c, 0x6e */

struct fp_led {
	struct device *dev;
	struct pwm_device *pwm[CHANNELS];	/* PWM mode (KM1) */
	struct gpio_desc *gpio[CHANNELS];	/* GPIO mode, any channel may be missing */
	struct gpio_desc *clk, *dio;		/* FD650 mode */
	u32 segments[CHANNELS];			/* FD650 mode, 0: no such channel */
	bool panel_changed;			/* FD650 mode: to be written */
	struct delayed_work work;
	struct mutex lock;
	u32 value[ATTRS];
	unsigned int level[CHANNELS];	/* current output, 0..LEVEL_MAX */
	unsigned int written[CHANNELS];	/* last value given to the PWM */
	bool blinking;
	unsigned int blink_ms;		/* time in the current blink period */
	unsigned int repeats;		/* periods left, 0xff: until changed */
	bool proc_dir;
	bool proc_colors;
	bool has_off_color;
	u32 off_color;			/* shown with all GPIOs off (two-colour LED) */
	bool off_is_dark;		/* off_color is only a name */
	bool has_on_color;
	u32 on_color;			/* shown with the GPIO on (one-pin LED), if named */
	u32 gain[CHANNELS];		/* PWM mode: full scale of each channel, 0..255 */
};

static struct fp_led *the_led;

static void bus_delay(void)
{
	usleep_range(5, 15);
}

/* MSB first; the ninth clock is the acknowledge of the FD650 (not checked). */
static void bus_byte(struct fp_led *led, u8 byte)
{
	int i;

	for (i = 8; i >= 0; i--) {
		gpiod_set_value_cansleep(led->dio, !i || (byte & BIT(i - 1)));
		bus_delay();
		gpiod_set_value_cansleep(led->clk, 1);
		bus_delay();
		gpiod_set_value_cansleep(led->clk, 0);
	}
}

static void fd650_cmd(struct fp_led *led, u8 a, u8 b)
{
	gpiod_set_value_cansleep(led->dio, 1);
	gpiod_set_value_cansleep(led->clk, 1);
	bus_delay();
	gpiod_set_value_cansleep(led->dio, 0);
	bus_delay();
	gpiod_set_value_cansleep(led->clk, 0);
	bus_byte(led, a);
	bus_byte(led, b);
	gpiod_set_value_cansleep(led->dio, 0);
	bus_delay();
	gpiod_set_value_cansleep(led->clk, 1);
	bus_delay();
	gpiod_set_value_cansleep(led->dio, 1);
	bus_delay();
}

/* FD650 mode: the segments of all channels that are on. */
static void fd650_write(struct fp_led *led)
{
	unsigned int level = led->value[ATTR_BRIGHTNESS] >> 5;	/* 0..7 */
	u32 segments = 0;
	int i;

	if (!led->panel_changed)
		return;
	led->panel_changed = false;
	for (i = 0; i < CHANNELS; i++)
		if (led->written[i])
			segments |= led->segments[i];
	/* intensity 1..7, and 0 for the brightest */
	fd650_cmd(led, FD650_SYSTEM, (level == 7 ? 0 : (level + 1) << 4) | 0x01);
	for (i = 0; i < FD650_DIGITS; i++)
		fd650_cmd(led, FD650_DIGIT0 + 2 * i, segments >> (8 * (FD650_DIGITS - 1 - i)));
}

/* GPIO and FD650 mode: is there a LED of this colour? */
static bool has_channel(struct fp_led *led, int ch)
{
	return led->clk ? led->segments[ch] : !!led->gpio[ch];
}

static void apply(struct fp_led *led, int ch, unsigned int level)
{
	struct pwm_state state;
	unsigned int value = DIV_ROUND_CLOSEST(level, 256);

	if (value == led->written[ch])
		return;
	if (!led->pwm[ch]) {
		if (led->clk)
			led->panel_changed = true;
		else if (led->gpio[ch])
			gpiod_set_value_cansleep(led->gpio[ch], value > 0);
		led->written[ch] = value;
		return;
	}
	pwm_get_state(led->pwm[ch], &state);
	/* the LED is lit while the pin is high */
	state.duty_cycle = div_u64((u64)state.period * value * led->gain[ch], 255 * 255);
	state.enabled = true;
	if (!pwm_apply_state(led->pwm[ch], &state))
		led->written[ch] = value;
}

/* Output level of a channel when the LED is on. */
static unsigned int on_level(struct fp_led *led, int ch)
{
	unsigned int colour = (led->value[ATTR_COLOR] >> (8 * (2 - ch))) & 0xff;

	if (led->off_is_dark && led->value[ATTR_COLOR] == led->off_color)
		return led->blinking && has_channel(led, ch) ? 255 * 255 : 0;
	return colour * led->value[ATTR_BRIGHTNESS];	/* 0..255*255 */
}

static bool blink_on(struct fp_led *led)
{
	unsigned int on = ((led->value[ATTR_BLINK] >> 16) & 0xff) * BLINK_UNIT_MS;

	return led->blink_ms < on;
}

/* One animation step; true while something is still moving. */
static bool step(struct fp_led *led)
{
	/* a GPIO is on at any level: fading out would only lengthen the on time */
	unsigned int fade_ms = led->pwm[RED] || led->pwm[GREEN] || led->pwm[BLUE] ?
			       led->value[ATTR_FADE] * FADE_UNIT_MS : 0;
	unsigned int delta = fade_ms ? DIV_ROUND_UP(LEVEL_MAX * TICK_MS, fade_ms) : LEVEL_MAX;
	bool on = !led->blinking || blink_on(led);
	bool moving = led->blinking;
	int ch;

	for (ch = 0; ch < CHANNELS; ch++) {
		unsigned int target = on ? on_level(led, ch) : 0;
		unsigned int level = led->level[ch];

		if (level < target)
			level = min(target, level + delta);
		else if (level > target)
			level = level > target + delta ? level - delta : target;
		led->level[ch] = level;
		apply(led, ch, level);
		if (level != target)
			moving = true;
	}
	fd650_write(led);

	if (led->blinking) {
		unsigned int period = ((led->value[ATTR_BLINK] >> 8) & 0xff) * BLINK_UNIT_MS;

		led->blink_ms += TICK_MS;
		if (led->blink_ms >= period) {
			led->blink_ms = 0;
			if (led->repeats != 0xff && --led->repeats == 0)
				led->blinking = false;
		}
	}
	return moving;
}

static void work_fn(struct work_struct *work)
{
	struct fp_led *led = container_of(to_delayed_work(work), struct fp_led, work);

	mutex_lock(&led->lock);
	if (step(led))
		schedule_delayed_work(&led->work, msecs_to_jiffies(TICK_MS));
	mutex_unlock(&led->lock);
}

/* Called with the lock held after a setting changed. */
static void changed(struct fp_led *led, int attr)
{
	u32 blink = led->value[ATTR_BLINK];

	switch (attr) {
	case ATTR_COLOR:
	case ATTR_BRIGHTNESS:
		led->blinking = false;
		break;
	case ATTR_BLINK:
		led->blinking = (blink & 0xff) && ((blink >> 8) & 0xff) && ((blink >> 16) & 0xff);
		led->blink_ms = 0;
		led->repeats = blink & 0xff;
		break;
	}
	mod_delayed_work(system_wq, &led->work, 0);
}

static int attr_show(struct seq_file *m, void *v)
{
	struct fp_led *led = the_led;
	long attr = (long)m->private;

	mutex_lock(&led->lock);
	seq_printf(m, "%X\n", led->value[attr]);
	mutex_unlock(&led->lock);
	return 0;
}

static int attr_open(struct inode *inode, struct file *file)
{
	return single_open(file, attr_show, PDE_DATA(inode));
}

static ssize_t attr_write(struct file *file, const char __user *buf, size_t len, loff_t *pos)
{
	struct fp_led *led = the_led;
	long attr = (long)PDE_DATA(file_inode(file));
	static const u32 limits[ATTRS] = { 0xffffff, 0xff, 0xffffff, 0xff };
	u32 value;
	int ret;

	ret = kstrtou32_from_user(buf, len, 16, &value);
	if (ret)
		return ret;
	if (value > limits[attr])
		return -ERANGE;
	mutex_lock(&led->lock);
	led->value[attr] = value;
	changed(led, attr);
	mutex_unlock(&led->lock);
	return len;
}

static const struct proc_ops attr_ops = {
	.proc_open = attr_open,
	.proc_read = seq_read,
	.proc_lseek = seq_lseek,
	.proc_release = single_release,
	.proc_write = attr_write,
};

/* GPIO and FD650 mode: every mix of the colours present, each fully on or off. */
static int colors_show(struct seq_file *m, void *v)
{
	struct fp_led *led = m->private;
	unsigned int mask, ch;
	const char *sep = "";

	if (led->has_off_color) {
		seq_printf(m, "%06X", led->off_color);
		sep = " ";
	}
	if (led->has_on_color) {
		seq_printf(m, "%s%06X\n", sep, led->on_color);
		return 0;
	}
	for (mask = 1; mask < BIT(CHANNELS); mask++) {
		u32 color = 0;

		for (ch = 0; ch < CHANNELS; ch++) {
			if (!(mask & BIT(ch)))
				continue;
			if (!has_channel(led, ch))
				break;
			color |= 0xff << (8 * (2 - ch));
		}
		if (ch < CHANNELS)
			continue;
		seq_printf(m, "%s%06X", sep, color);
		sep = " ";
	}
	seq_putc(m, '\n');
	return 0;
}

static void remove_proc(struct fp_led *led)
{
	char path[32];
	int i;

	if (led->proc_colors)
		remove_proc_entry("stb/fp/led_colors", NULL);
	for (i = 0; i < ATTRS; i++) {
		snprintf(path, sizeof(path), "stb/fp/%s", attr_names[i]);
		remove_proc_entry(path, NULL);
	}
	if (led->proc_dir)
		remove_proc_entry("stb/fp", NULL);
}

static bool proc_dir_exists(const char *name)
{
	struct path path;

	if (kern_path(name, LOOKUP_DIRECTORY, &path))
		return false;
	path_put(&path);
	return true;
}

static int create_proc(struct fp_led *led)
{
	char path[32];
	long i;

	/*
	 * /proc/stb/fp usually exists already (front panel of the STB drivers).
	 * Look first: an entry below a missing directory fails with a kernel
	 * warning (__xlate_proc_name), as on the Mecool KII Pro.
	 */
	if (!proc_dir_exists("/proc/stb/fp")) {
		if (!proc_mkdir("stb/fp", NULL))
			return -ENOENT;
		led->proc_dir = true;
	}
	for (i = 0; i < ATTRS; i++) {
		snprintf(path, sizeof(path), "stb/fp/%s", attr_names[i]);
		if (!proc_create_data(path, 0644, NULL, &attr_ops, (void *)i))
			goto fail;
	}
	if (!led->pwm[RED] && !led->pwm[GREEN] && !led->pwm[BLUE]) {
		if (!proc_create_single_data("stb/fp/led_colors", 0444, NULL, colors_show, led))
			goto fail;
		led->proc_colors = true;
	}
	return 0;
fail:
	remove_proc(led);
	return -ENOMEM;
}

static int fp_led_probe(struct platform_device *pdev)
{
	struct fp_led *led;
	int ch, ret;

	if (the_led)
		return -EBUSY;
	led = devm_kzalloc(&pdev->dev, sizeof(*led), GFP_KERNEL);
	if (!led)
		return -ENOMEM;
	led->dev = &pdev->dev;
	mutex_init(&led->lock);
	INIT_DELAYED_WORK(&led->work, work_fn);

	/* GPIO mode: <colour>-gpios, no PWMs. GPIOD flags give the polarity. */
	if (!of_find_property(pdev->dev.of_node, "pwms", NULL)) {
		bool any = false;

		led->clk = devm_gpiod_get_optional(&pdev->dev, "fd650-clk", GPIOD_OUT_HIGH);
		if (IS_ERR(led->clk))
			return dev_err_probe(&pdev->dev, PTR_ERR(led->clk), "FD650 clock GPIO\n");
		if (led->clk) {
			led->dio = devm_gpiod_get(&pdev->dev, "fd650-dio", GPIOD_OUT_HIGH);
			if (IS_ERR(led->dio))
				return dev_err_probe(&pdev->dev, PTR_ERR(led->dio), "FD650 data GPIO\n");
		}
		for (ch = 0; ch < CHANNELS && led->clk; ch++) {
			char name[16];

			snprintf(name, sizeof(name), "%s-segments", channel_names[ch]);
			of_property_read_u32(pdev->dev.of_node, name, &led->segments[ch]);
			any |= !!led->segments[ch];
		}
		for (ch = 0; ch < CHANNELS && !led->clk; ch++) {
			led->gpio[ch] = devm_gpiod_get_optional(&pdev->dev, channel_names[ch], GPIOD_OUT_LOW);
			if (IS_ERR(led->gpio[ch]))
				return dev_err_probe(&pdev->dev, PTR_ERR(led->gpio[ch]),
						     "%s GPIO\n", channel_names[ch]);
			any |= !!led->gpio[ch];
		}
		if (!any)
			return dev_err_probe(&pdev->dev, -ENODEV, "neither PWMs, GPIOs nor segments\n");
		led->has_off_color = !of_property_read_u32(pdev->dev.of_node, "off-color",
							   &led->off_color);
		led->off_is_dark = led->has_off_color &&
				   of_property_read_bool(pdev->dev.of_node, "off-is-dark");
		led->has_on_color = !of_property_read_u32(pdev->dev.of_node, "on-color",
							  &led->on_color);
	}
	for (ch = 0; ch < CHANNELS; ch++)
		led->gain[ch] = 255;
	if (!of_property_read_u32_array(pdev->dev.of_node, "color-gain", led->gain, CHANNELS))
		for (ch = 0; ch < CHANNELS; ch++)
			led->gain[ch] = min_t(u32, led->gain[ch], 255);
	for (ch = 0; ch < CHANNELS && !led->clk && !led->gpio[0] && !led->gpio[1] && !led->gpio[2]; ch++) {
		struct pwm_state state;

		led->pwm[ch] = devm_pwm_get(&pdev->dev, channel_names[ch]);
		if (IS_ERR(led->pwm[ch]))
			return dev_err_probe(&pdev->dev, PTR_ERR(led->pwm[ch]),
					     "no %s PWM\n", channel_names[ch]);
		pwm_init_state(led->pwm[ch], &state);
		state.duty_cycle = 0;
		state.enabled = true;
		ret = pwm_apply_state(led->pwm[ch], &state);
		if (ret)
			return ret;
	}

	/* Until Enigma2 sets its own: the colour given in the device tree. */
	if (of_property_read_u32(pdev->dev.of_node, "default-color", &led->value[ATTR_COLOR]))
		led->value[ATTR_COLOR] = 0x0000ff;
	led->value[ATTR_BRIGHTNESS] = 0xff;
	led->value[ATTR_BLINK] = 0x0710ff;
	led->value[ATTR_FADE] = 0;

	platform_set_drvdata(pdev, led);
	the_led = led;
	ret = create_proc(led);
	if (ret) {
		the_led = NULL;
		return ret;
	}
	mutex_lock(&led->lock);
	changed(led, ATTR_COLOR);
	mutex_unlock(&led->lock);
	dev_info(&pdev->dev, "front panel LED, colour %06X\n", led->value[ATTR_COLOR]);
	return 0;
}

/* the platform remove callback returns nothing since 6.11 */
#if LINUX_VERSION_CODE >= KERNEL_VERSION(6, 11, 0)
static void fp_led_remove(struct platform_device *pdev)
#else
static int fp_led_remove(struct platform_device *pdev)
#endif
{
	struct fp_led *led = platform_get_drvdata(pdev);
	int ch;

	remove_proc(led);
	cancel_delayed_work_sync(&led->work);
	the_led = NULL;
	for (ch = 0; ch < CHANNELS; ch++) {
		if (led->pwm[ch])
			pwm_disable(led->pwm[ch]);
		else if (led->gpio[ch])
			gpiod_set_value_cansleep(led->gpio[ch], 0);
	}
	if (led->clk)
		fd650_cmd(led, FD650_SYSTEM, 0x00);
#if LINUX_VERSION_CODE < KERNEL_VERSION(6, 11, 0)
	return 0;
#endif
}

/* Power off: keep the colour Enigma2 chose for deep standby, without blinking. */
static void fp_led_shutdown(struct platform_device *pdev)
{
	struct fp_led *led = platform_get_drvdata(pdev);
	int ch;

	cancel_delayed_work_sync(&led->work);
	mutex_lock(&led->lock);
	led->blinking = false;
	for (ch = 0; ch < CHANNELS; ch++)
		apply(led, ch, on_level(led, ch));
	fd650_write(led);
	mutex_unlock(&led->lock);
}

static const struct of_device_id fp_led_of_match[] = {
	{ .compatible = "oe-alliance,amlx3sd-rgb-led" },
	{ }
};
MODULE_DEVICE_TABLE(of, fp_led_of_match);

static struct platform_driver fp_led_driver = {
	.probe = fp_led_probe,
	.remove = fp_led_remove,
	.shutdown = fp_led_shutdown,
	.driver = {
		.name = "amlx3sd-fp-led",
		.of_match_table = fp_led_of_match,
	},
};
module_platform_driver(fp_led_driver);

MODULE_DESCRIPTION("amlx3sd front panel RGB LED (PWM, GPIO or FD650) for Enigma2 (/proc/stb/fp/led_*)");
MODULE_LICENSE("GPL");

#if LINUX_VERSION_CODE >= KERNEL_VERSION(5, 15, 0) && LINUX_VERSION_CODE < KERNEL_VERSION(5, 16, 0)
/* Amlogic's 5.15 kernel exports kern_path() in the Android GKI VFS namespace. */
MODULE_IMPORT_NS(VFS_internal_I_am_really_a_filesystem_and_am_NOT_a_driver);
#endif

// SPDX-License-Identifier: GPL-2.0-or-later
/*
 * Colour display with ST7735 controller, 160x128, for Enigma2: /dev/dbox/lcd0 and /proc/stb/lcd.
 *
 * Enigma2 writes complete pictures (16 bits per pixel, big endian, blue in the upper bits). A worker sends
 * the changed lines, so Enigma2 does not wait for the display.
 * The start sequence is the one of libhi_msp.so in the Android system of the box.
 */
#include <linux/amba/pl022.h>
#include <linux/bitmap.h>
#include <linux/delay.h>
#include <linux/fs.h>
#include <linux/gpio.h>
#include <linux/io.h>
#include <linux/miscdevice.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/seq_file.h>
#include <linux/slab.h>
#include <linux/spi/spi.h>
#include <linux/uaccess.h>
#include <linux/workqueue.h>
#include "panel.h"

#define LCD_WIDTH	160
#define LCD_HEIGHT	128
#define LCD_BYTES	(LCD_WIDTH * LCD_HEIGHT * 2)

/* pin functions of the SPI pins (GPIO 56 to 59), 1: SPI controller */
#define PIN_SHARE_SPI	0xf8a210b8
#define PIN_SHARE_COUNT	4
#define PIN_SHARE_MASK	0x3

#define ST7735_SWRESET	0x01
#define ST7735_SLPOUT	0x11
#define ST7735_NORON	0x13
#define ST7735_DISPON	0x29
#define ST7735_CASET	0x2a
#define ST7735_RASET	0x2b
#define ST7735_RAMWR	0x2c

struct lcd_command {
	u8 command;
	u8 length;
	u8 data[16];
	u8 delay_ms;
};

static const struct lcd_command lcd_start[] = {
	{ ST7735_SWRESET, 0, {}, 120 },
	{ ST7735_SLPOUT, 0, {}, 120 },
	/* 16 bits per pixel */
	{ 0x3a, 1, { 0x05 }, 10 },
	/* frame rate */
	{ 0xb1, 3, { 0x00, 0x06, 0x03 }, 10 },
	/* landscape */
	{ 0x36, 1, { 0x60 }, 0 },
	{ 0xb6, 2, { 0x15, 0x02 }, 0 },
	/* no line inversion */
	{ 0xb4, 1, { 0x00 }, 0 },
	/* gamma */
	{ 0xe0, 16, { 0x09, 0x16, 0x09, 0x20, 0x21, 0x1b, 0x13, 0x19,
		      0x17, 0x15, 0x1e, 0x2b, 0x04, 0x05, 0x02, 0x0e }, 0 },
	{ 0xe1, 16, { 0x0b, 0x14, 0x08, 0x1e, 0x22, 0x1d, 0x18, 0x1e,
		      0x1b, 0x1a, 0x24, 0x2b, 0x06, 0x06, 0x02, 0x0f }, 10 },
	{ ST7735_NORON, 0, {}, 10 },
};

static struct {
	struct spi_device *spi;
	struct work_struct work;
	/* protects frame and brightness */
	struct mutex lock;
	__be16 frame[LCD_HEIGHT][LCD_WIDTH];
	unsigned int brightness;
	/* only used by the worker */
	__be16 *shown;
	u8 *command;
	bool ready;
} lcd;

static int lcd_send(bool data, const void *buf, size_t len)
{
	gpio_set_value(HIDVB_BOARD_LCD_DC_GPIO, data);
	return spi_write(lcd.spi, buf, len);
}

static int lcd_command(u8 command, const u8 *data, size_t len)
{
	int ret;

	/* lcd.command: the SPI core needs memory from kmalloc */
	lcd.command[0] = command;
	ret = lcd_send(false, lcd.command, 1);
	if (ret || !len)
		return ret;
	memcpy(lcd.command, data, len);
	return lcd_send(true, lcd.command, len);
}

static int lcd_send_lines(unsigned int first, unsigned int count)
{
	const u8 columns[] = { 0, 0, 0, LCD_WIDTH - 1 };
	const u8 lines[] = { 0, first, 0, first + count - 1 };
	int ret;

	ret = lcd_command(ST7735_CASET, columns, sizeof(columns));
	if (!ret)
		ret = lcd_command(ST7735_RASET, lines, sizeof(lines));
	if (!ret)
		ret = lcd_command(ST7735_RAMWR, NULL, 0);
	if (!ret)
		ret = lcd_send(true, lcd.shown + first * LCD_WIDTH, count * LCD_WIDTH * 2);
	return ret;
}

static int lcd_reset(void)
{
	unsigned int i;
	int ret = 0;

	gpio_set_value_cansleep(HIDVB_BOARD_LCD_RESET_GPIO, 1);
	usleep_range(10, 20);
	gpio_set_value_cansleep(HIDVB_BOARD_LCD_RESET_GPIO, 0);
	msleep(30);
	gpio_set_value_cansleep(HIDVB_BOARD_LCD_RESET_GPIO, 1);
	msleep(120);
	for (i = 0; !ret && i < ARRAY_SIZE(lcd_start); i++) {
		ret = lcd_command(lcd_start[i].command, lcd_start[i].data, lcd_start[i].length);
		if (lcd_start[i].delay_ms)
			msleep(lcd_start[i].delay_ms);
	}
	return ret;
}

/* RGB565 of the display, dimmed. The backlight has no known control. */
static __be16 lcd_pixel(__be16 source, unsigned int brightness)
{
	unsigned int value = be16_to_cpu(source);
	unsigned int blue = value >> 11, green = (value >> 5) & 0x3f, red = value & 0x1f;

	red = (red * brightness + 127) / 255;
	green = (green * brightness + 127) / 255;
	blue = (blue * brightness + 127) / 255;
	return cpu_to_be16(red << 11 | green << 5 | blue);
}

static void lcd_update(struct work_struct *work)
{
	DECLARE_BITMAP(changed, LCD_HEIGHT);
	unsigned int x, y, end;
	bool start = !lcd.ready;
	int ret = 0;

	bitmap_zero(changed, LCD_HEIGHT);
	if (start) {
		ret = lcd_reset();
		if (ret)
			goto out;
		lcd.ready = true;
		/* the memory of the display is undefined */
		bitmap_fill(changed, LCD_HEIGHT);
	}

	mutex_lock(&lcd.lock);
	for (y = 0; y < LCD_HEIGHT; y++) {
		__be16 *line = lcd.shown + y * LCD_WIDTH;

		for (x = 0; x < LCD_WIDTH; x++) {
			__be16 pixel = lcd_pixel(lcd.frame[y][x], lcd.brightness);

			if (line[x] != pixel) {
				line[x] = pixel;
				__set_bit(y, changed);
			}
		}
	}
	mutex_unlock(&lcd.lock);

	for (y = find_first_bit(changed, LCD_HEIGHT); !ret && y < LCD_HEIGHT;
	     y = find_next_bit(changed, LCD_HEIGHT, end)) {
		end = find_next_zero_bit(changed, LCD_HEIGHT, y);
		ret = lcd_send_lines(y, end - y);
	}
	/* Never off again: without DISPON the display is white, and the backlight is always on. */
	if (!ret && start)
		ret = lcd_command(ST7735_DISPON, NULL, 0);
out:
	if (ret) {
		pr_err_ratelimited("hisi-panel: display transfer failed (%d)\n", ret);
		/* start again with the next picture */
		lcd.ready = false;
	}
}

static ssize_t lcd_write(struct file *file, const char __user *buf, size_t count, loff_t *pos)
{
	ssize_t ret = count;

	if (count != LCD_BYTES)
		return -EINVAL;
	mutex_lock(&lcd.lock);
	if (copy_from_user(lcd.frame, buf, LCD_BYTES))
		ret = -EFAULT;
	mutex_unlock(&lcd.lock);
	schedule_work(&lcd.work);
	return ret;
}

/* Enigma2 selects the binary mode, there is no other one. */
static long lcd_ioctl(struct file *file, unsigned int command, unsigned long argument)
{
	return 0;
}

static const struct file_operations lcd_fops = {
	.owner = THIS_MODULE,
	.open = nonseekable_open,
	.write = lcd_write,
	.unlocked_ioctl = lcd_ioctl,
	.llseek = no_llseek,
};

static struct miscdevice lcd_device = {
	.minor = MISC_DYNAMIC_MINOR,
	/* not lcd0, OpenATV has a udev rule for that name which makes a link at the place of the node */
	.name = "hisi-lcd",
	.nodename = "dbox/lcd0",
	.fops = &lcd_fops,
};

static int lcd_value_show(struct seq_file *file, void *unused)
{
	/* Enigma2 reads hexadecimal numbers */
	seq_printf(file, "%lx\n", (unsigned long)file->private);
	return 0;
}

static int lcd_value_open(struct inode *inode, struct file *file)
{
	return single_open(file, lcd_value_show, PDE_DATA(inode));
}

static const struct file_operations lcd_value_fops = {
	.owner = THIS_MODULE,
	.open = lcd_value_open,
	.read = seq_read,
	.llseek = seq_lseek,
	.release = single_release,
};

static int lcd_brightness_show(struct seq_file *file, void *unused)
{
	seq_printf(file, "%u\n", lcd.brightness);
	return 0;
}

static int lcd_brightness_open(struct inode *inode, struct file *file)
{
	return single_open(file, lcd_brightness_show, NULL);
}

static ssize_t lcd_brightness_write(struct file *file, const char __user *buf, size_t count,
				    loff_t *pos)
{
	unsigned int value;
	int ret = kstrtouint_from_user(buf, count, 10, &value);

	if (ret)
		return ret;
	mutex_lock(&lcd.lock);
	lcd.brightness = min(value, 255U);
	mutex_unlock(&lcd.lock);
	schedule_work(&lcd.work);
	return count;
}

static const struct file_operations lcd_brightness_fops = {
	.owner = THIS_MODULE,
	.open = lcd_brightness_open,
	.read = seq_read,
	.write = lcd_brightness_write,
	.llseek = seq_lseek,
	.release = single_release,
};

static void lcd_cs_control(u32 control)
{
	/* the controller drives the chip select */
}

static struct pl022_config_chip lcd_controller = {
	.iface = SSP_INTERFACE_MOTOROLA_SPI,
	.hierarchy = SSP_MASTER,
	.com_mode = POLLING_TRANSFER,
	.rx_lev_trig = SSP_RX_1_OR_MORE_ELEM,
	.tx_lev_trig = SSP_TX_1_OR_MORE_EMPTY_LOC,
	.ctrl_len = SSP_BITS_8,
	.wait_state = SSP_MWIRE_WAIT_ZERO,
	.duplex = SSP_MICROWIRE_CHANNEL_FULL_DUPLEX,
	.cs_control = lcd_cs_control,
};

static int lcd_select_pins(void)
{
	u32 __iomem *pins = ioremap(PIN_SHARE_SPI, PIN_SHARE_COUNT * 4);
	unsigned int i;

	if (!pins)
		return -ENOMEM;
	for (i = 0; i < PIN_SHARE_COUNT; i++)
		writel((readl(pins + i) & ~PIN_SHARE_MASK) | 1, pins + i);
	iounmap(pins);
	return 0;
}

static int lcd_proc_create(struct proc_dir_entry *root)
{
	struct proc_dir_entry *dir = proc_mkdir("lcd", root);

	if (dir && proc_create_data("xres", 0444, dir, &lcd_value_fops, (void *)LCD_WIDTH) &&
	    proc_create_data("yres", 0444, dir, &lcd_value_fops, (void *)LCD_HEIGHT) &&
	    proc_create_data("bpp", 0444, dir, &lcd_value_fops, (void *)16) &&
	    proc_create("oled_brightness", 0644, dir, &lcd_brightness_fops))
		return 0;
	if (dir)
		remove_proc_subtree("lcd", root);
	return -ENOMEM;
}

int panel_lcd_init(struct proc_dir_entry *root)
{
	struct spi_board_info info = {
		.modalias = "st7735",
		.controller_data = &lcd_controller,
		.max_speed_hz = 16000000,
		.mode = SPI_MODE_0,
	};
	struct spi_master *master;
	int ret;

	if (HIDVB_BOARD_LCD_DC_GPIO < 0)
		return -ENODEV;
	mutex_init(&lcd.lock);
	INIT_WORK(&lcd.work, lcd_update);
	lcd.brightness = 255;
	lcd.shown = kzalloc(LCD_BYTES, GFP_KERNEL);
	lcd.command = kmalloc(sizeof(lcd_start[0].data), GFP_KERNEL);
	if (!lcd.shown || !lcd.command) {
		ret = -ENOMEM;
		goto free_buffers;
	}
	ret = gpio_request_one(HIDVB_BOARD_LCD_RESET_GPIO, GPIOF_OUT_INIT_HIGH, "lcd-reset");
	if (ret)
		goto free_buffers;
	ret = gpio_request_one(HIDVB_BOARD_LCD_DC_GPIO, GPIOF_OUT_INIT_HIGH, "lcd-dc");
	if (ret)
		goto free_reset;
	ret = lcd_select_pins();
	if (ret)
		goto free_dc;
	master = spi_busnum_to_master(0);
	if (!master) {
		ret = -ENODEV;
		goto free_dc;
	}
	lcd.spi = spi_new_device(master, &info);
	spi_master_put(master);
	if (!lcd.spi) {
		ret = -ENODEV;
		goto free_dc;
	}
	ret = lcd_proc_create(root);
	if (ret)
		goto free_spi;
	ret = misc_register(&lcd_device);
	if (ret)
		goto free_proc;
	/* black until Enigma2 starts */
	schedule_work(&lcd.work);
	return 0;

free_proc:
	remove_proc_subtree("lcd", root);
free_spi:
	spi_unregister_device(lcd.spi);
free_dc:
	gpio_free(HIDVB_BOARD_LCD_DC_GPIO);
free_reset:
	gpio_free(HIDVB_BOARD_LCD_RESET_GPIO);
free_buffers:
	kfree(lcd.command);
	kfree(lcd.shown);
	return ret;
}

void panel_lcd_exit(void)
{
	misc_deregister(&lcd_device);
	remove_proc_subtree("lcd", hidvb_proc_root());
	cancel_work_sync(&lcd.work);
	/* leave a black picture */
	memset(lcd.shown, 0, LCD_BYTES);
	if (lcd.ready)
		lcd_send_lines(0, LCD_HEIGHT);
	spi_unregister_device(lcd.spi);
	gpio_free(HIDVB_BOARD_LCD_DC_GPIO);
	gpio_free(HIDVB_BOARD_LCD_RESET_GPIO);
	kfree(lcd.command);
	kfree(lcd.shown);
}

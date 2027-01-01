// SPDX-License-Identifier: GPL-2.0-or-later
/* Front panel: display, LED and power key. The parts work independently of each other. */
#include <linux/errno.h>
#include <linux/module.h>
#include "panel.h"

static bool lcd, led, key;

static int __init panel_init(void)
{
	struct proc_dir_entry *root = hidvb_proc_root();
	int ret;

	if (!root)
		return -ENODEV;
	ret = panel_lcd_init(root);
	if (ret && HIDVB_BOARD_LCD_DC_GPIO >= 0)
		pr_err("hisi-panel: display failed (%d)\n", ret);
	lcd = !ret;
	ret = panel_led_init(root);
	if (ret)
		pr_err("hisi-panel: LED failed (%d)\n", ret);
	led = !ret;
	ret = panel_key_init();
	if (ret)
		pr_err("hisi-panel: power key failed (%d)\n", ret);
	key = !ret;
	return lcd || led || key ? 0 : -ENODEV;
}

static void __exit panel_exit(void)
{
	if (key)
		panel_key_exit();
	if (led)
		panel_led_exit();
	if (lcd)
		panel_lcd_exit();
}

module_init(panel_init);
module_exit(panel_exit);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("Front panel of HiSilicon receivers");

// SPDX-License-Identifier: GPL-2.0-or-later
/*
 * Power of the built-in Wi-Fi and Bluetooth chip at the USB. The boot loader leaves it in reset. Pins and sequence are
 * the ones of the Android kernel (HI_SYSTEM_REALTEK_Reset, _WifiEnable and _BTEnable). The chip then appears as a
 * normal USB device with its own drivers.
 */
#include <linux/delay.h>
#include <linux/gpio.h>
#include <linux/kernel.h>
#include <linux/module.h>
#include "board.h"

static const struct gpio pins[] = {
	/* 0: reset */
	{ HIDVB_BOARD_WIRELESS_RESET_GPIO, GPIOF_OUT_INIT_HIGH, "wireless-reset" },
	{ HIDVB_BOARD_WIFI_GPIO, GPIOF_OUT_INIT_HIGH, "wifi-enable" },
	{ HIDVB_BOARD_BLUETOOTH_GPIO, GPIOF_OUT_INIT_HIGH, "bluetooth-enable" },
};

static int __init wireless_init(void)
{
	int ret;

	if (HIDVB_BOARD_WIRELESS_RESET_GPIO < 0)
		return -ENODEV;
	ret = gpio_request_one(pins[0].gpio, pins[0].flags, pins[0].label);
	if (ret)
		return ret;
	msleep(100);
	gpio_set_value_cansleep(pins[0].gpio, 0);
	msleep(100);
	gpio_set_value_cansleep(pins[0].gpio, 1);
	ret = gpio_request_array(pins + 1, ARRAY_SIZE(pins) - 1);
	if (ret)
		gpio_free(pins[0].gpio);
	return ret;
}

static void __exit wireless_exit(void)
{
	gpio_set_value_cansleep(pins[0].gpio, 0);
	gpio_free_array(pins, ARRAY_SIZE(pins));
}

module_init(wireless_init);
module_exit(wireless_exit);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("Power of the Wi-Fi and Bluetooth chip of HiSilicon receivers");

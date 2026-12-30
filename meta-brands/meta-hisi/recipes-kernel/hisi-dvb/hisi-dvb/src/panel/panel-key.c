// SPDX-License-Identifier: GPL-2.0-or-later
/* Power key at a GPIO (0: pressed), polled like in the Android system. */
#include <linux/gpio.h>
#include <linux/input.h>
#include <linux/jiffies.h>
#include <linux/module.h>
#include <linux/workqueue.h>
#include "panel.h"

#define KEY_POLL_MS	40

static struct input_dev *key_input;
static struct delayed_work key_work;
static bool key_last;

static void key_poll(struct work_struct *work)
{
	bool pressed = !gpio_get_value_cansleep(HIDVB_BOARD_POWER_KEY_GPIO);

	/* two equal values: no bouncing contact; the input core drops repetitions */
	if (pressed == key_last) {
		input_report_key(key_input, KEY_POWER, pressed);
		input_sync(key_input);
	}
	key_last = pressed;
	schedule_delayed_work(&key_work, msecs_to_jiffies(KEY_POLL_MS));
}

int panel_key_init(void)
{
	int ret;

	if (HIDVB_BOARD_POWER_KEY_GPIO < 0)
		return -ENODEV;
	ret = gpio_request_one(HIDVB_BOARD_POWER_KEY_GPIO, GPIOF_IN, "power-key");
	if (ret)
		return ret;
	key_input = input_allocate_device();
	if (!key_input) {
		ret = -ENOMEM;
		goto free_gpio;
	}
	key_input->name = "Hisi Front Panel Button Controls";
	key_input->phys = "hisi-panel/input0";
	key_input->id.bustype = BUS_HOST;
	input_set_capability(key_input, EV_KEY, KEY_POWER);
	ret = input_register_device(key_input);
	if (ret) {
		input_free_device(key_input);
		goto free_gpio;
	}
	INIT_DELAYED_WORK(&key_work, key_poll);
	schedule_delayed_work(&key_work, 0);
	return 0;

free_gpio:
	gpio_free(HIDVB_BOARD_POWER_KEY_GPIO);
	return ret;
}

void panel_key_exit(void)
{
	cancel_delayed_work_sync(&key_work);
	input_unregister_device(key_input);
	gpio_free(HIDVB_BOARD_POWER_KEY_GPIO);
}

// SPDX-License-Identifier: GPL-2.0-only
/*
 * amlx3sd_ir_wakeup: tells the standby firmware (BL30) of S905X3 boxes one more
 * infrared power key. BL30 wakes the box from power off with the keys built into
 * the bootloader (the original remote) and with this user key, which it keeps
 * until the power is cut. Nothing is written to the eMMC.
 *
 * BL30 takes the key from an SCPI "set user data" message for client
 * SCPI_CL_REMOTE ("pwr_key=" on its console). The frame is the 32-bit word of the
 * IR decoder, for NEC: ~command << 24 | command << 16 | ~address << 8 | address.
 *
 * The standby firmware of the S905Y5 (S7) and S905X5M (S7D) has no built-in keys and takes no user
 * key: it wakes with the list of the "set IR state" command, which Android sends
 * from the device tree node ir_wakeup_key. There the power keys of that node (the
 * original remote) and the user key go out together; each list replaces the last.
 *
 * /sys/devices/platform/bl30_manager/ir_power_key: read the last key sent, write
 * a key (hex) to send it. The module parameter power_key is sent at probe.
 */

#include <linux/device.h>
#include <linux/input.h>
#include <linux/kernel.h>
#include <linux/mailbox_client.h>
#include <linux/module.h>
#include <linux/mod_devicetable.h>
#include <linux/of.h>
#include <linux/platform_device.h>
#include <linux/amlogic/aml_mbox.h>
#include <linux/amlogic/aml_mbox_cmd.h>

#define SCPI_CL_REMOTE	5

#define IR_SET_WAKEUP_LIST	0
#define IR_WAKEUP_KEYS		16

struct ir_wakeup {
	struct mbox_chan *chan;
	struct mutex lock;	/* one message at a time */
	u32 key;
	bool list;		/* the firmware takes a list of keys */
	u32 board_key[IR_WAKEUP_KEYS - 1];
	int board_keys;
};

static uint power_key;
module_param(power_key, uint, 0444);
MODULE_PARM_DESC(power_key, "IR frame sent to BL30 at probe (0 = none)");

/* ir_wakeup_key: frame, wakeup reason (0 = normal), reported key */
static void read_board_keys(struct device *dev, struct ir_wakeup *wake)
{
	struct device_node *np = of_find_node_by_path("/ir_wakeup_key");
	u32 entry[3];
	int i, j;

	for (i = 0; np && wake->board_keys < ARRAY_SIZE(wake->board_key); i++) {
		for (j = 0; j < 3; j++)
			if (of_property_read_u32_index(np, "wakeup_key", i * 3 + j, &entry[j]))
				goto out;
		if (entry[0] && !entry[1] && entry[2] == KEY_POWER)
			wake->board_key[wake->board_keys++] = entry[0];
	}
out:
	of_node_put(np);
	dev_info(dev, "%d IR power keys from the device tree\n", wake->board_keys);
}

static int send_list(struct ir_wakeup *wake, u32 key)
{
	/* command, number of keys, wakeup reasons (one bit a key), keys */
	u32 data[IR_WAKEUP_KEYS + 3] = { IR_SET_WAKEUP_LIST };
	int n = 0;

	if (key && key != 0xffffffff)
		data[3 + n++] = key;
	memcpy(&data[3 + n], wake->board_key, wake->board_keys * sizeof(u32));
	data[1] = n + wake->board_keys;
	return aml_mbox_transfer_data(wake->chan, MBOX_CMD_SET_IR_STATE, data, sizeof(data),
				      data, sizeof(data), MBOX_SYNC);
}

static int send_key(struct device *dev, struct ir_wakeup *wake, u32 key)
{
	int ret;

	mutex_lock(&wake->lock);
	if (wake->list)
		ret = send_list(wake, key);
	else
		ret = aml_mbox_transfer_data_old(wake->chan, CMD_SET_USR_DATA, SCPI_CL_REMOTE,
						 &key, sizeof(key), NULL, 0, MBOX_SYNC);
	if (ret >= 0)
		wake->key = key;
	mutex_unlock(&wake->lock);
	if (ret < 0)
		dev_err(dev, "sending IR power key %08x failed: %d\n", key, ret);
	else
		dev_info(dev, "IR power key %08x sent to BL30\n", key);
	return ret < 0 ? ret : 0;
}

static ssize_t ir_power_key_show(struct device *dev, struct device_attribute *attr, char *buf)
{
	struct ir_wakeup *wake = dev_get_drvdata(dev);

	return sysfs_emit(buf, "%08x\n", wake->key);
}

static ssize_t ir_power_key_store(struct device *dev, struct device_attribute *attr,
				  const char *buf, size_t count)
{
	struct ir_wakeup *wake = dev_get_drvdata(dev);
	u32 key;
	int ret;

	ret = kstrtou32(buf, 16, &key);
	if (ret)
		return ret;
	ret = send_key(dev, wake, key);
	return ret ? ret : count;
}
static DEVICE_ATTR_RW(ir_power_key);

static int ir_wakeup_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	struct ir_wakeup *wake;
	int ret;

	wake = devm_kzalloc(dev, sizeof(*wake), GFP_KERNEL);
	if (!wake)
		return -ENOMEM;
	mutex_init(&wake->lock);
	wake->key = 0xffffffff;
	wake->chan = aml_mbox_request_channel_byidx(dev, 0);
	if (IS_ERR_OR_NULL(wake->chan))
		return wake->chan ? PTR_ERR(wake->chan) : -ENODEV;
	platform_set_drvdata(pdev, wake);
	ret = device_create_file(dev, &dev_attr_ir_power_key);
	if (ret) {
		mbox_free_channel(wake->chan);
		return ret;
	}
	wake->list = of_machine_is_compatible("amlogic, s7") ||
		     of_machine_is_compatible("amlogic, s7d");
	if (wake->list)
		read_board_keys(dev, wake);
	/* the original remote wakes the box without a user key, too */
	if (power_key || wake->list)
		send_key(dev, wake, power_key);
	return 0;
}

static int ir_wakeup_remove(struct platform_device *pdev)
{
	struct ir_wakeup *wake = platform_get_drvdata(pdev);

	device_remove_file(&pdev->dev, &dev_attr_ir_power_key);
	mbox_free_channel(wake->chan);
	return 0;
}

static const struct of_device_id ir_wakeup_of_match[] = {
	{ .compatible = "coreelec,bl30_manager" },
	{ }
};
MODULE_DEVICE_TABLE(of, ir_wakeup_of_match);

static struct platform_driver ir_wakeup_driver = {
	.probe = ir_wakeup_probe,
	.remove = ir_wakeup_remove,
	.driver = {
		.name = "amlx3sd-ir-wakeup",
		.of_match_table = ir_wakeup_of_match,
	},
};
module_platform_driver(ir_wakeup_driver);

MODULE_DESCRIPTION("IR power key for the BL30 standby firmware of amlx3sd boxes");
MODULE_LICENSE("GPL");

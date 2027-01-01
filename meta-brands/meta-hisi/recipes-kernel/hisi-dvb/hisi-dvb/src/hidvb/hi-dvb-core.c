#ifndef HIDVB_CORE_CONTRACT_TEST
#include <linux/i2c.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/proc_fs.h>
#include <linux/seq_file.h>

#include "dvbdev.h"
#include "dvb_frontend.h"
#endif
#include "board-profile.h"
#include "frontend-board.h"
#include "frontend-dmx.h"
#include "frontend-proc.h"
#include "frontend-vtuner.h"
#include "stb.h"
#include "decoder.h"

static const struct hidvb_slot_config slots[] = {
#include "board-tuners.inc"
};

struct hidvb_frontend {
	struct i2c_adapter *i2c;
	struct i2c_client *demod_client;
	struct i2c_client *rf_client;
	struct hidvb_board *board;
	struct dvb_frontend *fe;
	bool registered;
};

static struct hidvb_frontend frontends[HIDVB_BOARD_TUNERS];
static struct hidvb_dmx *demuxes[HIDVB_LINUX_DEMUXES];
static struct dvb_adapter adapter;
static struct device *parent;
static bool proc_registered;
static bool adapter_registered;
static bool decoder_registered;

static int nim_show(struct seq_file *file, void *unused)
{
	unsigned int i;

	/* Enigma2 reads this format. */
	for (i = 0; i < HIDVB_BOARD_TUNERS; i++) {
		seq_printf(file, "NIM Socket %u:\n", slots[i].id);
		if (!frontends[i].registered) {
			seq_puts(file, "\tempty\n");
			continue;
		}
		if (slots[i].type == HIDVB_FRONTEND_AVL6762_MXL608)
			seq_puts(file, "\tType: DVB-T2\n\tMode 0: DVB-C\n\tMode 1: DVB-T2\n");
		else
			seq_puts(file, "\tType: DVB-S2\n");
		seq_printf(file, "\tName: %s\n\tHas_Outputs: no\n\tFrontend_Device: %d\n"
			   "\tI2C_Device: %u\n", frontends[i].fe->ops.info.name,
			   frontends[i].fe->id, slots[i].bus);
	}
	hidvb_vtuner_nims(file);
	return 0;
}

static int nim_open(struct inode *inode, struct file *file)
{
	return single_open(file, nim_show, NULL);
}

static const struct file_operations nim_ops = {
	.owner = THIS_MODULE,
	.open = nim_open,
	.read = seq_read,
	.llseek = seq_lseek,
	.release = single_release,
};

/* The SDK indexes its client array by Linux adapter number. Check the DT
 * alias as well, before touching GPIOs or communicating with either chip. */
static int acquire_bus(struct hidvb_frontend *f, const struct hidvb_slot_config *cfg)
{
	struct device_node *np;

	f->i2c = i2c_get_adapter(cfg->bus);
	if (!f->i2c)
		return -ENODEV;
	np = f->i2c->dev.of_node;
	if (!np || !of_device_is_compatible(np, "hisilicon,hi-i2c") ||
	    of_alias_get_id(np, "i2c") != cfg->bus)
		return -ENODEV;
	f->demod_client = i2c_new_dummy(f->i2c, cfg->demod_addr);
	if (!f->demod_client)
		return -EBUSY;
	f->rf_client = i2c_new_dummy(f->i2c, cfg->rf_addr);
	return f->rf_client ? 0 : -EBUSY;
}

static void release_slot(struct hidvb_frontend *f)
{
	if (f->registered)
		dvb_unregister_frontend(f->fe);
	if (f->board)
		hidvb_board_detach(f->board);
	if (f->rf_client)
		i2c_unregister_device(f->rf_client);
	if (f->demod_client)
		i2c_unregister_device(f->demod_client);
	if (f->i2c)
		i2c_put_adapter(f->i2c);
	memset(f, 0, sizeof(*f));
}

/* A missing tuner must not prevent playback: without a frontend the slot stays empty. */
static bool attach_slot(struct hidvb_frontend *f, const struct hidvb_slot_config *cfg, int id)
{
	int ret = acquire_bus(f, cfg);

	if (!ret)
		ret = hidvb_board_attach(cfg, f->i2c, &f->board, &f->fe);
	if (!ret) {
		f->fe->id = id;
		ret = dvb_register_frontend(&adapter, f->fe);
	}
	if (ret) {
		pr_err("hi-dvb: tuner slot %u on bus %u failed (%d)\n", cfg->id, cfg->bus, ret);
		release_slot(f);
		return false;
	}
	f->registered = true;
	return true;
}

static void release_resources(void)
{
	int i;

	if (proc_registered) {
		hidvb_proc_remove();
		proc_registered = false;
	}
	for (i = HIDVB_LINUX_DEMUXES - 1; i >= 0; i--) {
		if (demuxes[i])
			hidvb_dmx_destroy(demuxes[i]);
		demuxes[i] = NULL;
	}
	hidvb_vtuner_destroy();
	for (i = HIDVB_BOARD_TUNERS - 1; i >= 0; i--)
		release_slot(&frontends[i]);
	if (decoder_registered) {
		hidvb_decoder_destroy();
		decoder_registered = false;
	}
	if (adapter_registered) {
		dvb_unregister_adapter(&adapter);
		adapter_registered = false;
	}
	if (parent) {
		root_device_unregister(parent);
		parent = NULL;
	}
}

static int __init hidvb_init(void)
{
	/* Linux 4.4 checks DVB_MAX_ADAPTERS entries. SF8008 E2 expects adapter0. */
	static short adapter_numbers[DVB_MAX_ADAPTERS];
	/* input n of the demuxes belongs to frontend n */
	unsigned int ports[HIDVB_BOARD_TUNERS + 1] = { 0 };
	unsigned int i, count = 0, last = HIDVB_BOARD_TUNERS;
	int ret;

	parent = root_device_register("hi-dvb");
	if (IS_ERR(parent)) {
		ret = PTR_ERR(parent);
		parent = NULL;
		return ret;
	}
	ret = dvb_register_adapter(&adapter, "HiSilicon DVB", THIS_MODULE,
				   parent, adapter_numbers);
	if (ret < 0)
		goto fail;
	adapter_registered = true;
	ret = hidvb_decoder_create(&adapter);
	if (ret < 0)
		goto fail;
	decoder_registered = true;
	for (i = 0; i < HIDVB_BOARD_TUNERS; i++) {
		if (attach_slot(&frontends[i], &slots[i], count))
			ports[count++] = slots[i].ts_port;
		else
			ports[--last] = slots[i].ts_port;
	}
	/* before the demuxes: each one needs a memory port of the SDK demux */
	ret = hidvb_vtuner_create(&adapter, count);
	if (ret < 0)
		goto fail;
	for (i = 0; i < HIDVB_LINUX_DEMUXES; i++) {
		unsigned int tsi = i < HIDVB_BOARD_TUNERS ? ports[i] : 0;
		ret = hidvb_dmx_create(&adapter, i, tsi, &demuxes[i]);
		if (ret < 0) {
			pr_err("hi-dvb: demux%u registration failed (%d)\n", i, ret);
			goto fail;
		}
	}
	ret = hidvb_proc_create(&nim_ops);
	if (ret < 0)
		goto fail;
	proc_registered = true;
	for (i = 0; i < HIDVB_BOARD_TUNERS; i++) {
		if (!frontends[i].registered)
			continue;
		ret = hidvb_board_proc(frontends[i].board, hidvb_proc_root());
		if (ret)
			goto fail;
	}
	return 0;

fail:
	release_resources();
	return ret;
}

module_init(hidvb_init);
module_exit(release_resources);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("HiSilicon DVB frontend and transport stream receiver");

// SPDX-License-Identifier: GPL-2.0-or-later
/*
 * Blind scan in /proc/stb/frontend/<n>, as the drivers of Edision have it: their tool "blindscan",
 * which the Enigma2 plugin starts, works unchanged.
 *
 * bs_ctrl	write "1 start stop min max" (MHz at the tuner, million symbols/s) to start, "0 0 0 0 0"
 *		to stop; read "running carriers progress"
 * bs_info	write the number of a carrier, then read it
 */
#include <linux/kernel.h>
#include <linux/module.h>
#include <linux/proc_fs.h>
#include <linux/seq_file.h>
#include <linux/uaccess.h>

#include "dvb_frontend.h"
#include "../tuner/si2166.h"
#include "frontend-scan.h"

static int scan_ctrl_show(struct seq_file *file, void *unused)
{
	struct hidvb_scan *scan = file->private;
	unsigned int count, progress;
	bool running;

	count = scan->ops->state(scan->fe, &running, &progress);
	seq_printf(file, "%d %u %u\n", running, count, progress);
	return 0;
}

static int scan_info_show(struct seq_file *file, void *unused)
{
	struct hidvb_scan *scan = file->private;
	unsigned int index = READ_ONCE(scan->index);
	struct si2166_carrier c;

	if (scan->ops->carrier(scan->fe, index, &c))
		return 0;
	/* scrambling code: gold 0, no T2-MI */
	seq_printf(file, "%u %u %u %d %d %d %d %d %d 1 %d 0 -1 4096\n", index, c.frequency,
		   c.symbol_rate, c.delivery_system, c.inversion, c.pilot, c.fec, c.modulation,
		   c.rolloff, c.stream_id);
	return 0;
}

static int scan_ctrl_open(struct inode *inode, struct file *file)
{
	return single_open(file, scan_ctrl_show, PDE_DATA(inode));
}

static int scan_info_open(struct inode *inode, struct file *file)
{
	return single_open(file, scan_info_show, PDE_DATA(inode));
}

static ssize_t scan_ctrl_write(struct file *file, const char __user *src, size_t len, loff_t *pos)
{
	struct hidvb_scan *scan = PDE_DATA(file_inode(file));
	struct si2166_scan_range range;
	unsigned int run, start, stop, min, max;
	char buf[64];
	int ret;

	if (len >= sizeof(buf))
		return -EINVAL;
	if (copy_from_user(buf, src, len))
		return -EFAULT;
	buf[len] = 0;
	if (sscanf(buf, "%u %u %u %u %u", &run, &start, &stop, &min, &max) != 5)
		return -EINVAL;
	if (!run) {
		scan->ops->stop(scan->fe);
		return len;
	}
	if (start > 10000 || stop > 10000 || min > 1000 || max > 1000)
		return -EINVAL;
	range.start = start * 1000;
	range.stop = stop * 1000;
	range.symbol_rate_min = min * 1000000;
	range.symbol_rate_max = max * 1000000;
	ret = scan->ops->start(scan->fe, &range);
	if (ret)
		return ret;
	WRITE_ONCE(scan->index, 0);
	return len;
}

static ssize_t scan_info_write(struct file *file, const char __user *src, size_t len, loff_t *pos)
{
	struct hidvb_scan *scan = PDE_DATA(file_inode(file));
	struct si2166_carrier carrier;
	unsigned int index;
	int ret = kstrtouint_from_user(src, len, 10, &index);

	if (!ret)
		ret = scan->ops->carrier(scan->fe, index, &carrier);
	if (ret)
		return ret;
	WRITE_ONCE(scan->index, index);
	return len;
}

static const struct file_operations scan_ctrl_ops = {
	.owner = THIS_MODULE,
	.open = scan_ctrl_open,
	.read = seq_read,
	.write = scan_ctrl_write,
	.llseek = seq_lseek,
	.release = single_release,
};

static const struct file_operations scan_info_ops = {
	.owner = THIS_MODULE,
	.open = scan_info_open,
	.read = seq_read,
	.write = scan_info_write,
	.llseek = seq_lseek,
	.release = single_release,
};

int hidvb_scan_proc_create(struct hidvb_scan *scan, struct proc_dir_entry *root)
{
	char name[32];

	snprintf(name, sizeof(name), "frontend/%d/bs_ctrl", scan->fe->id);
	if (!proc_create_data(name, 0644, root, &scan_ctrl_ops, scan))
		return -ENOMEM;
	snprintf(name, sizeof(name), "frontend/%d/bs_info", scan->fe->id);
	if (!proc_create_data(name, 0644, root, &scan_info_ops, scan))
		return -ENOMEM;
	return 0;
}

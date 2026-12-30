// SPDX-License-Identifier: GPL-2.0-or-later
/* SF8008 rc/E2 boot protocol, recovered from hi-proc-progress.c. */
#ifndef HIDVB_PROC_TEST
#include <linux/kernel.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/proc_fs.h>
#include <linux/seq_file.h>
#include <linux/uaccess.h>
#include "proc-board.h"
#endif
#include "frontend-progress.h"

extern void hi_dbox_display(const char *text);
static DEFINE_MUTEX(progress_lock);
static struct proc_dir_entry *progress_entry;
static int boot_progress;

static int progress_show(struct seq_file *seq, void *unused)
{
	mutex_lock(&progress_lock);
	seq_printf(seq, "%d\n", boot_progress);
	mutex_unlock(&progress_lock);
	return 0;
}

static int progress_open(struct inode *inode, struct file *file)
{
	return single_open(file, progress_show, NULL);
}

static ssize_t progress_write(struct file *file, const char __user *buf,
		size_t len, loff_t *pos)
{
	typeof(&hi_dbox_display) display;
	char input[32], text[24];
	int value, ret;

	if (!len || len >= sizeof(input)) return -EINVAL;
	if (copy_from_user(input, buf, len)) return -EFAULT;
	if (memchr(input, 0, len)) return -EINVAL;
	input[len] = 0;
	ret = kstrtoint(strim(input), 10, &value);
	if (ret) return ret;
	display = symbol_get(hi_dbox_display);
	if (!display) {
		/* No front panel driver: only keep the value. */
		mutex_lock(&progress_lock);
		boot_progress = value;
		mutex_unlock(&progress_lock);
		return len;
	}
	mutex_lock(&progress_lock);
	/* The four-digit renderer consumes the first four characters, just as
	 * in the OEM path (including its three-digit 100 representation). */
	snprintf(text, sizeof(text), "-%02d-\n", value);
	display(text);
	/* Apply the current on-state colour and power policy. Do not reset
	 * user brightness or force the display on when power4x7on is disabled. */
	hidvb_board_panel_active(true);
	boot_progress = value;
	mutex_unlock(&progress_lock);
	symbol_put(hi_dbox_display);
	return len;
}

static const struct file_operations progress_ops = {
	.owner = THIS_MODULE, .open = progress_open, .read = seq_read,
	.write = progress_write, .llseek = seq_lseek, .release = single_release,
};

int hidvb_progress_create(void)
{
	if (progress_entry) return -EBUSY;
	boot_progress = 0;
	progress_entry = proc_create("progress", 0644, NULL, &progress_ops);
	return progress_entry ? 0 : -ENOMEM;
}

void hidvb_progress_remove(void)
{
	proc_remove(progress_entry);
	progress_entry = NULL;
}

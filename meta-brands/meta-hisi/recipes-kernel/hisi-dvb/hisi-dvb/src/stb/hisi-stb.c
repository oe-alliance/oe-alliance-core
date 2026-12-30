// SPDX-License-Identifier: GPL-2.0-or-later
/*
 * /proc/stb and /proc/stb/fp. The DVB interface and the front panel put their files there. A module of its own,
 * because the boot menu uses the front panel before the DVB drivers are loaded.
 */
#include <linux/errno.h>
#include <linux/module.h>
#include <linux/proc_fs.h>
#include "stb.h"

static struct proc_dir_entry *root, *fp;

struct proc_dir_entry *hidvb_proc_root(void)
{
	return root;
}
EXPORT_SYMBOL_GPL(hidvb_proc_root);

struct proc_dir_entry *hidvb_proc_fp(void)
{
	return fp;
}
EXPORT_SYMBOL_GPL(hidvb_proc_fp);

static int __init stb_init(void)
{
	root = proc_mkdir("stb", NULL);
	if (!root)
		return -ENOMEM;
	fp = proc_mkdir("fp", root);
	if (!fp) {
		proc_remove(root);
		return -ENOMEM;
	}
	return 0;
}

static void __exit stb_exit(void)
{
	proc_remove(root);
}

module_init(stb_init);
module_exit(stb_exit);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("/proc/stb of HiSilicon receivers");

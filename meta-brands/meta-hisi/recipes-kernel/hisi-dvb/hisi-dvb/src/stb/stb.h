/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef HISI_STB_H
#define HISI_STB_H

struct proc_dir_entry;

/* /proc/stb */
struct proc_dir_entry *hidvb_proc_root(void);
/* /proc/stb/fp */
struct proc_dir_entry *hidvb_proc_fp(void);

#endif

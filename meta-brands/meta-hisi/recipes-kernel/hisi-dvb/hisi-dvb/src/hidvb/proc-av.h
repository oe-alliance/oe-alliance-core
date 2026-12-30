/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef HIDVB_PROC_AV_H
#define HIDVB_PROC_AV_H
struct proc_dir_entry;
int hidvb_av_proc_create(struct proc_dir_entry *root, struct proc_dir_entry *video,
	struct proc_dir_entry *vmpeg0, struct proc_dir_entry *vmpeg1);
long hidvb_av_ioctl(unsigned int command, unsigned long arg);
unsigned int hidvb_av_copy_edid(unsigned char *dest, unsigned int capacity);
#endif

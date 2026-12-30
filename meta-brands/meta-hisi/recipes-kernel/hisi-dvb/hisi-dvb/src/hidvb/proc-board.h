/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef HIDVB_PROC_BOARD_H
#define HIDVB_PROC_BOARD_H
struct proc_dir_entry;
int hidvb_board_proc_create(struct proc_dir_entry *root, struct proc_dir_entry *info);
void hidvb_board_proc_release(void);
void hidvb_board_panel_active(bool active);
long hidvb_board_reader_ioctl(unsigned int command, unsigned long argument);
#endif

/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef HIDVB_FRONTEND_PROC_H
#define HIDVB_FRONTEND_PROC_H
struct file_operations;
int hidvb_proc_create(const struct file_operations *nim_ops);
void hidvb_proc_remove(void);
void hidvb_transfer_reset(void);
#endif

/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef HISI_PANEL_H
#define HISI_PANEL_H

#include <linux/proc_fs.h>
#include "board.h"
#include "stb.h"

int panel_lcd_init(struct proc_dir_entry *root);
void panel_lcd_exit(void);
int panel_led_init(struct proc_dir_entry *root);
void panel_led_exit(void);
int panel_key_init(void);
void panel_key_exit(void);

#endif

/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * TV and front display of the boot menu and of the recovery. ui.c of OpenRecoveryManager draws on the TV, the front
 * display (160x128) shows lists and messages. Each of them may be missing.
 */
#ifndef HISI_SCREEN_H
#define HISI_SCREEN_H
#include <stdint.h>

#include "sdk_display.h"
#include "ui.h"

struct screen_tv {
	struct reader_display display;
	struct ui_context ui;
	int output;	/* the display of the SDK works */
	int loader;	/* the picture of the loader goes on, with our framebuffer */
	int screen;	/* there is a framebuffer */
};
extern struct screen_tv tv;

uint32_t milliseconds(void);
void note(const char *text);
/* mode as in /etc/videomode, for the case that there is no picture of the loader */
void tv_open(const char *mode);
void tv_poll(const char *mode);
void tv_close(void);
void lcd_open(void);
/* corner: short text at the top right, marks[i]: grey */
void lcd_list(const char *title, const char *corner, const char *const texts[], const char *marks, int count, int selected);
void lcd_message(const char *title, const char *body);
void lcd_status(const char *text);
#endif

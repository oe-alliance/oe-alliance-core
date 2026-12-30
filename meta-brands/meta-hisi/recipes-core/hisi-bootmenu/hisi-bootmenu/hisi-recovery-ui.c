/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * Screens of the recovery on the TV (OpenRecoveryManager) and on the front display at the same time, for
 * recovery.py through ctypes. Follows wetek-ui.c of meta-wetek.
 */
#include <stdio.h>

#include "hisi-screen.h"
#include "process.h"

#define API __attribute__((visibility("default")))
#define MAX_SECTIONS UI_MAX_ITEMS
#define NAME_SIZE 48

static char names[MAX_SECTIONS][NAME_SIZE];
static const char *sections[MAX_SECTIONS];
static int section_count;
static char mode[16];

/* icons: characters of the icon font. Returns 1 with a TV screen, the front display works without it, too. */
API int recovery_open(const char *tv_mode, const char *const items[], const char *const icons[], int count)
{
	section_count = count < MAX_SECTIONS ? count : MAX_SECTIONS;
	for (int i = 0; i < section_count; i++) {
		snprintf(names[i], NAME_SIZE, "%s", items[i]);
		sections[i] = names[i];
	}
	snprintf(mode, sizeof(mode), "%s", tv_mode);
	lcd_open();
	tv_open(mode);
	if (tv.screen)
		ui_sidebar(&tv.ui, sections, icons, section_count, NULL);
	return tv.screen;
}

API void recovery_close(void)
{
	tv_close();
}

/* Several times per second. */
API void recovery_tick(void)
{
	static uint32_t last;
	if (tv.screen) {
		process_idle();
		ui_clock(&tv.ui);
	}
	if (milliseconds() - last >= 1000) {
		last = milliseconds();
		tv_poll(mode);
	}
}

/* Two lines at the bottom of the front display. */
API void recovery_status(const char *text)
{
	lcd_status(text);
}

API void recovery_home(int section, const char *title, const char *body, const char *info, const char *footer)
{
	if (tv.screen) {
		ui_sidebar_select(&tv.ui, section, 1);
		ui_preview(&tv.ui, &(struct ui_card_page){.title = title, .body = body, .info = info, .footer = footer});
	}
	lcd_list(ORM_TITLE, "", sections, NULL, section_count, section);
}

API void recovery_menu(int section, const char *title, const char *body, const char *const items[], int count,
		int selected, const char *footer)
{
	if (tv.screen) {
		ui_sidebar_select(&tv.ui, section, 0);
		ui_menu(&tv.ui, title, body, items, count, selected, footer);
	}
	lcd_list(title, "", items, NULL, count, selected);
}

/* percent -1: not known */
API void recovery_progress(int section, const char *title, const char *message, int percent)
{
	char text[256];
	if (tv.screen) {
		ui_sidebar_select(&tv.ui, section, 0);
		if (percent >= 0)
			ui_progress(&tv.ui, title, message, percent, NULL, "Please wait...");
		else
			ui_screen(&tv.ui, title, message, "Please wait...");
	}
	if (percent >= 0)
		snprintf(text, sizeof(text), "%s\n\n%d %%", message, percent);
	else
		snprintf(text, sizeof(text), "%s", message);
	lcd_message(title, text);
}

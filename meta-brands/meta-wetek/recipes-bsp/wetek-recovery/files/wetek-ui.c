/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * Screen of the WeTek recovery: the user interface of OpenRecoveryManager
 * (LVGL on /dev/fb0), driven from wetek-recovery.py through ctypes.
 * Follows orm-ui.c of oe-alliance/gtx-recovery.
 */
#include "ui.h"
#include "process.h"

#define API __attribute__((visibility("default")))

static struct ui_context display;
static const char *const sections[] = {
	"Back up eMMC", "Restore backup", "Install Enigma2", "Multiboot",
	"Remote control", "System information", "Power"
};
static const char *const icons[] = {
	UI_ICON_BACKUP, UI_ICON_RESET, UI_ICON_FLASH, UI_ICON_SLOT,
	UI_ICON_PLUGINS, UI_ICON_REPORT, UI_ICON_RESTART
};
#define SECTION_COUNT ((int)(sizeof(sections) / sizeof(*sections)))
#define RECEIVER_NAME "WeTek Play2"
static const char keys[] = "UP-DOWN: Navigate   OK: Select   BACK: Return";

API int wetekOpen(void)
{
	if (!ui_open(&display))
		return 0;
	ui_sidebar(&display, sections, icons, SECTION_COUNT, NULL);
	return 1;
}

API int wetekSectionCount(void)
{
	return SECTION_COUNT;
}

API void wetekTick(void)
{
	process_idle();
	ui_clock(&display);
}

API void wetekHome(int section, const char *title, const char *description)
{
	ui_sidebar_select(&display, section, 1);
	ui_preview(&display, &(struct ui_card_page){
		.title = title, .body = description, .info = RECEIVER_NAME,
		.footer = keys
	});
}

API void wetekMenu(int section, const char *title, const char *body,
		const char *const *items, int count, int selected)
{
	ui_sidebar_select(&display, section, 0);
	ui_menu(&display, title, body, items, count, selected, keys);
}

API void wetekProgress(int section, const char *message, int percent)
{
	if (section < 0 || section >= SECTION_COUNT)
		section = 0;
	ui_sidebar_select(&display, section, 0);
	if (percent >= 0)
		ui_progress(&display, sections[section], message, percent, NULL, "Please wait");
	else
		ui_screen(&display, sections[section], message, "Please wait");
}

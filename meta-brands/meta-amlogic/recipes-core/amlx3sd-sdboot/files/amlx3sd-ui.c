/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Boot menu and recovery screens of the generic Amlogic SD images (amlx3sd, amlx4sd).
 * Thin ctypes interface on top of OpenRecoveryManager's LVGL UI, modelled on
 * gtx-recovery's orm-ui.c. Python (amlx3sd.py) drives it. */
#include "ui.h"
#include "process.h"

#define API __attribute__((visibility("default")))
/* Set per machine by the recipe (AMLSD_RECEIVER_NAME). */
#define RECEIVER_NAME "@RECEIVER@"

static struct ui_context display;
static const char *const sections[] = {
	"Start", "Back up eMMC", "Verify backup", "Multiboot",
	"Install image", "SD storage", "System information", "Power"
};
static const char *const icons[] = {
	UI_ICON_SLOT, UI_ICON_BACKUP, UI_ICON_REPORT, UI_ICON_SLOT,
	UI_ICON_FLASH, UI_ICON_BACKUP, UI_ICON_REPORT, UI_ICON_RESTART
};
#define SECTION_COUNT ((int)(sizeof(sections) / sizeof(*sections)))
static const char keys[] = "UP-DOWN: Navigate   OK: Select   LEFT/BACK: Return";
static const char homeKeys[] = "UP-DOWN: Navigate   OK/RIGHT: Open";

API int amlOpen(void)
{
	if (!ui_open(&display))
		return 0;
	ui_sidebar(&display, sections, icons, SECTION_COUNT, NULL);
	return 1;
}

API int amlSectionCount(void)
{
	return SECTION_COUNT;
}

API void amlTick(void)
{
	process_idle();
	ui_clock(&display);
}

API void amlHome(int section, const char *description)
{
	if (section < 0 || section >= SECTION_COUNT)
		return;
	ui_sidebar_select(&display, section, 1);
	ui_preview(&display, &(struct ui_card_page){
		.title = sections[section], .body = description, .info = RECEIVER_NAME,
		.footer = homeKeys
	});
}

API void amlMenu(int section, const char *title, const char *body,
		const char *const *items, int count, int selected, const char *footer)
{
	if (section < 0 || section >= SECTION_COUNT)
		section = 0;
	ui_sidebar_select(&display, section, 0);
	ui_menu(&display, title, body, items, count, selected, footer && *footer ? footer : keys);
}

API void amlProgress(int section, const char *message, int percent)
{
	if (section < 0 || section >= SECTION_COUNT)
		section = 0;
	ui_sidebar_select(&display, section, 0);
	if (percent >= 0)
		ui_progress(&display, sections[section], message, percent, NULL, "Please wait");
	else
		ui_screen(&display, sections[section], message, "Please wait");
}

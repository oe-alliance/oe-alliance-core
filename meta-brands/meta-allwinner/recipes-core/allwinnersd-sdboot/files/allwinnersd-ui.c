/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Boot menu screens of the generic Allwinner SD card (allwinnersd).
 * Thin ctypes interface on top of OpenRecoveryManager's LVGL UI, as amlx3sd-ui.c of the
 * Amlogic SD images. Python (allwinnersd.py) drives it. */
#include "ui.h"
#include "process.h"

#define API __attribute__((visibility("default")))
/* Set by the recipe (ALLWINNERSD_RECEIVER_NAME). */
#define RECEIVER_NAME "@RECEIVER@"

static struct ui_context display;
static const char *const sections[] = {
	"Start", "Multiboot", "Remote control", "System information", "Power"
};
static const char *const icons[] = {
	UI_ICON_SLOT, UI_ICON_SLOT, UI_ICON_PLUGINS, UI_ICON_REPORT, UI_ICON_RESTART
};
#define SECTION_COUNT ((int)(sizeof(sections) / sizeof(*sections)))
static const char keys[] = "UP-DOWN: Navigate   OK: Select   LEFT/BACK: Return";
static const char homeKeys[] = "UP-DOWN: Navigate   OK/RIGHT: Open";

API int awsdOpen(void)
{
	if (!ui_open(&display))
		return 0;
	ui_sidebar(&display, sections, icons, SECTION_COUNT, NULL);
	return 1;
}

API int awsdSectionCount(void)
{
	return SECTION_COUNT;
}

API void awsdTick(void)
{
	process_idle();
	ui_clock(&display);
}

API void awsdHome(int section, const char *description)
{
	if (section < 0 || section >= SECTION_COUNT)
		return;
	ui_sidebar_select(&display, section, 1);
	ui_preview(&display, &(struct ui_card_page){
		.title = sections[section], .body = description, .info = RECEIVER_NAME,
		.footer = homeKeys
	});
}

API void awsdMenu(int section, const char *title, const char *body,
		const char *const *items, int count, int selected, const char *footer)
{
	if (section < 0 || section >= SECTION_COUNT)
		section = 0;
	ui_sidebar_select(&display, section, 0);
	ui_menu(&display, title, body, items, count, selected, footer && *footer ? footer : keys);
}

API void awsdProgress(int section, const char *message, int percent)
{
	if (section < 0 || section >= SECTION_COUNT)
		section = 0;
	ui_sidebar_select(&display, section, 0);
	if (percent >= 0)
		ui_progress(&display, sections[section], message, percent, NULL, "Please wait");
	else
		ui_screen(&display, sections[section], message, "Please wait");
}

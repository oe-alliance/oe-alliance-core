/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * Enigma2 next to Android, without a serial cable and without HiTool. Runs as update-binary of update.zip in the
 * Android recovery and shows a window on the TV with the screens of OpenRecoveryManager, like the boot menu.
 *
 * The only key is the button at the receiver: short for the next entry, long to choose. It is only read. SELinux of the
 * recovery stays on, it does not let us read the remote control. Receivers without a button have AUTOMATIC packages:
 * they show what they will do and start it after START_SECONDS. Switching the receiver off until then changes nothing.
 * With BACK the package goes back to Android instead, and it has no images in it.
 *
 * Three processes: the recovery, which is stopped because it would draw over the window, the guardian, which reads
 * the button and lets the recovery go on whatever happens, and the window.
 *
 * With DRY_RUN this is the test package, it writes only its report to the USB stick. Like the setup package it takes
 * back the order for the recovery first, see order_clear().
 */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/klog.h>
#include <sys/mount.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#include "setup-board.h"
#include "setup-disk.h"
#include "ui.h"

#define GPIO_GET_DIRECTION _IOWR(0x58, 0x7, uint32_t)	/* HI_ID_GPIO, the same in SDK and Android kernel */
#define GPIO_READ_BIT _IOWR(0x58, 0xa, uint32_t)
#define LONG_MS 1000
#define RELEASED_MS 2000
#define SILENT_MS 120000	/* the window is stuck */
#define TEMPERATURE_MS 20000	/* a thread of the recovery waits so long, again and again */
#ifndef IDLE_SECONDS
#define IDLE_SECONDS 300
#endif
#ifndef START_SECONDS
#define START_SECONDS 30
#endif
#define RESULT_SECONDS 20
#define OWN_MOUNT "/tmp/" FILES "usb"
#ifdef DRY_RUN
#define REPORT FILES "test.txt"
#else
#define REPORT FILES "setup.txt"
#endif
#define KEYS "SHORT: Next   LONG: Choose\t"
#define BUTTON_HINT "Button at the receiver, long is one second"

static uint32_t milliseconds(void)
{
	struct timespec now;
	clock_gettime(CLOCK_MONOTONIC, &now);
	return (uint32_t)(now.tv_sec * 1000 + now.tv_nsec / 1000000);
}

/* The report: into the log of the recovery and later to the stick. */

static char report[128 * 1024];
static size_t reported;

void note(const char *format, ...)
{
	uint32_t now = milliseconds();
	va_list args;
	int size = snprintf(report + reported, sizeof(report) - reported, "%u.%03u ", now / 1000, now % 1000);
	if (size < 0 || (size_t)size >= sizeof(report) - reported)
		return;
	va_start(args, format);
	size += vsnprintf(report + reported + size, sizeof(report) - reported - (size_t)size, format, args);
	va_end(args);
	if ((size_t)size >= sizeof(report) - reported)
		size = (int)(sizeof(report) - reported - 1);
	(void)!write(STDOUT_FILENO, report + reported, (size_t)size);
	reported += (size_t)size;
}

/* The button */

#ifdef AUTOMATIC
static int button_down(void) { return 0; }
static void button_open(void) {}
static char button_press(void) { return 0; }
#else
static int button = -1;

/* 1 pressed, 0 released, -1 not readable */
static int button_down(void)
{
	struct { uint32_t number, value; } bit = {BUTTON_GPIO, 1};
	char text;
	int result = ioctl(button, GPIO_READ_BIT, &bit);
	if (!result)
		return !bit.value;
	/* a file in the emulation */
	if (result == -1 && errno == ENOTTY && pread(button, &text, 1, 0) == 1)
		return text == '0';
	return -1;
}

static void button_open(void)
{
	struct { uint32_t number, input; } direction = {BUTTON_GPIO, 2};
	int result, now;
	button = open("/dev/hi_gpio", O_RDWR | O_CLOEXEC);
	if (button < 0) {
		note("Button: %s\n", strerror(errno));
		return;
	}
	result = ioctl(button, GPIO_GET_DIRECTION, &direction);
	now = button_down();
	note("Button: GPIO %d, %s (%#x), %s\n", BUTTON_GPIO,
		result ? "direction unknown" : direction.input == 1 ? "input" : "output", (unsigned)result,
		now < 0 ? "not readable" : now ? "pressed" : "released");
}

/* Called every 10 ms, 's' for a short press, 'l' for a long one as soon as it is long enough, else 0. */
static char button_press(void)
{
	static int down = -1, same, ignore;
	static uint32_t since;
	int now = button_down();
	if (now < 0)
		return 0;
	if (down < 0) {	/* held since the start of the recovery */
		down = now;
		ignore = now;
		since = milliseconds();
	}
	if (now == down)
		same = 0;
	else if (++same >= 3) {
		uint32_t time = milliseconds() - since;
		same = 0;
		down = now;
		since = milliseconds();
		note("Button %s%s after %u ms\n", now ? "pressed" : "released", ignore && !now ? " (not used)" : "", time);
		if (now)
			ignore = 0;
		else if (!ignore)
			return 's';
	}
	if (down && !ignore && milliseconds() - since >= LONG_MS) {
		ignore = 1;
		return 'l';
	}
	return 0;
}
#endif

/* The loader takes a pressed button for a wish to start the recovery. Without a stick that would erase Android. */
static void button_wait_released(void)
{
	uint32_t since = milliseconds();
	while (milliseconds() - since < RELEASED_MS) {
		if (button_down() == 1)
			since = milliseconds();
		usleep(10000);
	}
}

/* The window */

static struct ui_context ui = {.fd = -1};
static int presses, alive;	/* pipes from and to the guardian */

static void show_alive(void)
{
	(void)!write(alive, ".", 1);
}

#ifndef AUTOMATIC
/* 's', 'l' or 0 after the time */
static char wait_press(int timeout_ms)
{
	struct pollfd polled = {.fd = presses, .events = POLLIN};
	char press = 0;
	show_alive();
	if (poll(&polled, 1, timeout_ms) == 1 && read(presses, &press, 1) == 1)
		return press;
	return 0;
}

static void forget_presses(void)
{
	while (wait_press(0))
		;
}

static void footer(char *text, size_t size, const char *keys, int seconds)
{
	if (seconds <= 60)
		snprintf(text, size, "%sRestarts without changes in %d s", keys, seconds);
	else
		snprintf(text, size, "%s" BUTTON_HINT, keys);
}

/* A page with the two answers. 1 long, 0 short, -1 after the time without a press */
static int ask(const char *title, const char *card_title, const char *card, int warn, const char *body, const char *keys)
{
	uint32_t since = milliseconds();
	note("Page: %s, %s\n", title, card);
	forget_presses();
	for (;;) {
		char text[160], press;
		int left = IDLE_SECONDS - (int)((milliseconds() - since) / 1000);
		if (left <= 0)
			return -1;
		footer(text, sizeof(text), keys, left);
		ui_preview(&ui, &(struct ui_card_page){.title = title, .card_title = card_title, .card = card, .warn = warn,
			.body = body, .footer = text});
		press = wait_press(200);
		if (press)
			return press == 'l';
	}
}
#endif

enum action { A_INSTALL, A_UPDATE, A_AGAIN, A_SAVE, A_ANDROID, A_RESTART };

static const struct {
	const char *name, *icon, *title, *text;
} actions[] = {
	[A_INSTALL] = {"Set up Enigma2", UI_ICON_FLASH, "Set up Enigma2",
		"The receiver then has a menu at every start: Enigma2, Android and a recovery that installs Enigma2 on an SD card "
		"or in the internal memory.\n"
		"This package changes neither Android and its data nor the SD card."},
	[A_UPDATE] = {"Update", UI_ICON_UPDATE, "Update",
		"Installs what is different. Android, its data and all slots with Enigma2 are not touched."},
	[A_AGAIN] = {"Install again", UI_ICON_RESET, "Install again",
		"Writes the kernel and the recovery of this package, even if they are up to date."},
	[A_SAVE] = {"Save start settings", UI_ICON_BACKUP, "Save start settings",
		"Copies the start settings of the loader to the USB stick."},
	[A_ANDROID] = {"Back to Android", UI_ICON_SLOT, "Back to Android",
		"The receiver then starts Android again, without the menu. The SD card is not touched.\n"
		"Enigma2 can be installed again with this package."},
	[A_RESTART] = {"Restart", UI_ICON_RESTART, "Restart", "Leaves everything as it is."},
};

/* What "Back to Android" does when there are slots with Enigma2 in the internal memory */
static const char slots_lost[] = "All slots with Enigma2 in the internal memory are lost. This cannot be undone. To keep one, "
	"cancel and save it with the recovery in the menu.\n"
	"The receiver then starts Android again, without the menu. The SD card is not touched.";

static const char *action_text(enum action action)
{
	return action == A_ANDROID && box.slots ? slots_lost : actions[action].text;
}

/* Fills the list, returns the number of entries. The first one is what most people want. */
static int offers(enum action list[6])
{
	const struct part *kernel = &box.parts[PART_KERNEL], *recovery = &box.parts[PART_RECOVERY];
	int count = 0, current = box.boot == BOOT_MENU && !box.off && (kernel->same || newer_installed(kernel)) &&
		(recovery->same || newer_installed(recovery));
#ifdef BACK
	current = box.boot == BOOT_ANDROID && !box.slots;
	list[0] = current || *box.problem ? A_RESTART : A_ANDROID;
	return 1;
#endif
	if (*box.problem) {
		list[count++] = A_RESTART;
		list[count++] = A_SAVE;
		return count;
	}
	if (current)
		list[count++] = A_RESTART;
	else
		list[count++] = box.boot == BOOT_MENU ? A_UPDATE : A_INSTALL;
	if (box.boot == BOOT_MENU)
		list[count++] = A_AGAIN;
	list[count++] = A_SAVE;
	if (box.boot != BOOT_ANDROID || box.slots)
		list[count++] = A_ANDROID;
	if (!current)
		list[count++] = A_RESTART;
	return count;
}

static void part_row(char *text, size_t size, char *mark, const char *name, const struct part *part)
{
	const char *state = "up to date";
	*mark = 0;
#ifdef BACK
	snprintf(text, size, "%s\t%s\t-\tstays, but is not used", name, *part->installed ? part->installed : "-");
	return;
#endif
	if (!part->same) {
		*mark = 1;
		if (!*part->installed)
			state = "not installed";
		else if (newer_installed(part)) {
			state = "newer than this package";
			*mark = 0;
		} else
			state = strcmp(part->installed, part->offered) ? "update" : "different, please update";
	}
	snprintf(text, size, "%s\t%s\t%s\t%s", name, *part->installed ? part->installed : "-", part->offered, state);
}

static void show_menu(const enum action *list, int count, int selected, int seconds)
{
#ifdef AUTOMATIC
	const int by_itself = 1;
#else
	const int by_itself = 0;
#endif
	static const char *const starts[] = {"unknown", "Android", "Linux, no menu", "Menu"};
	static const char *const states[] = {"not set up", "not set up", "not complete", "up to date"};
	const char *start = box.off ? "Android" : starts[box.boot], *state = box.off ? "switched off" : states[box.boot];
	const char *names[6], *icons[6], *rows[4];
	char texts[4][160], marks[4] = {0}, keys[160], body[700];
	enum action action = list[selected];
	const char *title = actions[action].title, *text = action_text(action);
	for (int i = 0; i < count; i++) {
		names[i] = actions[list[i]].name;
		icons[i] = actions[list[i]].icon;
	}
	if (*box.problem && action == A_RESTART) {
		title = "Nothing can be installed here";
		snprintf(body, sizeof(body), "%s\nNothing was changed. %s", box.problem,
			button_down() < 0 || by_itself ? "The receiver restarts by itself." : "Choose this entry to restart.");
		text = body;
	} else if (action == A_RESTART && !selected) {
		title = "Everything is up to date";
		text = by_itself ? "There is nothing to do. The receiver restarts by itself." :
			"There is nothing to do. Choose this entry to restart.";
	}
#ifdef BACK
	snprintf(texts[0], sizeof(texts[0]), "Start\t%s\tAndroid\t%s", start, box.boot == BOOT_ANDROID ? "set up" : "to be changed");
	marks[0] = box.boot != BOOT_ANDROID;
	(void)state;
#else
	snprintf(texts[0], sizeof(texts[0]), "Start\t%s\tMenu\t%s", start, state);
	marks[0] = box.boot != BOOT_MENU || box.off;
#endif
	part_row(texts[1], sizeof(texts[1]), &marks[1], "Kernel with menu", &box.parts[PART_KERNEL]);
	part_row(texts[2], sizeof(texts[2]), &marks[2], "Recovery", &box.parts[PART_RECOVERY]);
	snprintf(texts[3], sizeof(texts[3]), "Android start settings\t%s\t-\t%s", box.saved ? "saved" : "not saved",
		box.saved || box.boot != BOOT_ANDROID ? "-" : "saved with the installation");
	for (int i = 0; i < 4; i++)
		rows[i] = texts[i];
#ifdef AUTOMATIC
	snprintf(keys, sizeof(keys), action == A_RESTART ? "Restarts in %d s" :
		"Starts in %d s. To cancel, switch the receiver off now", seconds);
#else
	footer(keys, sizeof(keys), KEYS, seconds);
#endif
	ui_sidebar(&ui, names, icons, count, NULL);
	ui_sidebar_select(&ui, selected, 1);
	ui_menu_table(&ui, &(struct ui_menu){.title = title, .body = text, .header = "\tInstalled\tThis package\tState",
		.items = rows, .count = 4, .selected = -1, .marks = marks, .marked = -1, .footer = keys});
}

static const char *progress_title;

static void show_progress(const char *text, int percent)
{
	static uint32_t last;
	static int shown = -1;
	show_alive();
	if (ui.fd < 0 || percent == shown || (milliseconds() - last < 200 && percent < 100))
		return;
	last = milliseconds();
	shown = percent;
	ui_progress(&ui, progress_title, "Do not switch off the receiver.", percent, text, "Please wait...");
}

/* The USB stick */

static int file_save(const char *directory, const char *name, const void *data, size_t size, int flags)
{
	char path[256];
	int fd, result;
	snprintf(path, sizeof(path), "%s/%s", directory, name);
	fd = open(path, O_WRONLY | O_CREAT | O_CLOEXEC | flags, 0644);
	if (fd < 0)
		return -1;
	result = write(fd, data, size) == (ssize_t)size && !fsync(fd) ? 0 : -1;
	close(fd);
	return result;
}

static int is_stick(const char *directory)
{
	char path[256];
	snprintf(path, sizeof(path), "%s/update.zip", directory);
	return !access(path, F_OK);
}

/* Where the recovery mounted the stick, else mounted here. NULL if it cannot be written to. */
static const char *stick(void)
{
	static char directory[128];
	char device[128], type[32], line[1024];
	FILE *mounts = fopen("/proc/mounts", "re");
	while (mounts && fgets(line, sizeof(line), mounts)) {
		if (sscanf(line, "%127s %127s %31s", device, directory, type) != 3 || strncmp(device, "/dev/block/sd", 13) ||
				!is_stick(directory))
			continue;
		if (file_save(directory, REPORT, report, reported, O_TRUNC)) {
			mount(device, directory, type, MS_REMOUNT | MS_NOATIME, "");
			if (file_save(directory, REPORT, report, reported, O_TRUNC))
				continue;
		}
		fclose(mounts);
		return directory;
	}
	if (mounts)
		fclose(mounts);
	mkdir(OWN_MOUNT, 0755);
	snprintf(directory, sizeof(directory), OWN_MOUNT);
	for (int part = 0; part <= 4; part++) {
		snprintf(device, sizeof(device), part ? "/dev/block/sda%d" : "/dev/block/sda", part);
		if (access(device, F_OK) || mount(device, OWN_MOUNT, "vfat", MS_NOATIME, ""))
			continue;
		if (is_stick(OWN_MOUNT) && !file_save(directory, REPORT, report, reported, O_TRUNC))
			return directory;
		umount(OWN_MOUNT);
	}
	return NULL;
}

/* The partition bootargs, as HiTool takes it. A file is never overwritten. */
static int save_settings(char *name, size_t size)
{
	static uint8_t data[1 << 20], old[1 << 20];
	const char *directory = stick();
	if (!directory)
		return snprintf(box_error, sizeof(box_error), "The USB stick cannot be written.");
	if (box_environment(data, sizeof(data)))
		return 1;
	for (int i = 1; i < 100; i++) {
		char path[256];
		int fd;
		ssize_t got;
		snprintf(name, size, i == 1 ? FILES "start.img" : FILES "start-%d.img", i);
		snprintf(path, sizeof(path), "%s/%s", directory, name);
		fd = open(path, O_RDONLY | O_CLOEXEC);
		if (fd < 0) {
			if (!file_save(directory, name, data, sizeof(data), O_EXCL)) {
				note("Saved on the stick: %s\n", name);
				return 0;
			}
			unlink(path);
			break;
		}
		got = read(fd, old, sizeof(old));
		close(fd);
		if (got == (ssize_t)sizeof(old) && !memcmp(old, data, sizeof(old))) {
			note("On the stick already: %s\n", name);
			return 0;
		}
	}
	return snprintf(box_error, sizeof(box_error), "The USB stick cannot be written.");
}

static void save_copy(const char *directory, const char *name, const char *path)
{
	static char data[512 * 1024];
	size_t size = 0;
	ssize_t part;
	int fd = open(path, O_RDONLY | O_CLOEXEC);
	if (fd < 0)
		return;
	while (size < sizeof(data) && (part = read(fd, data + size, sizeof(data) - size)) > 0)
		size += (size_t)part;
	close(fd);
	file_save(directory, name, data, size, O_TRUNC);
}

static void save_report(void)
{
	static char kernel[512 * 1024];
	const char *directory = stick();	/* writes the report */
	int size;
	if (!directory) {
		note("No stick for the report\n");
		return;
	}
	size = klogctl(3, kernel, sizeof(kernel));	/* read all, keeps the buffer */
	if (size > 0)
		file_save(directory, FILES "kernel.log", kernel, (size_t)size, O_TRUNC);
	save_copy(directory, FILES "recovery.log", "/tmp/recovery.log");
	sync();
}

#ifdef AUTOMATIC
/* A page for some seconds */
static void result_page(const char *title, int failed, const char *card, const char *body)
{
	note("Page: %s, %s\n", title, card);
	for (int left = RESULT_SECONDS; left > 0; left--) {
		char text[64];
		snprintf(text, sizeof(text), "Restarts in %d s", left);
		if (ui.fd >= 0)
			ui_preview(&ui, &(struct ui_card_page){.title = title, .card_title = failed ? "ERROR" : "DONE", .card = card,
				.warn = failed, .body = body, .footer = text});
		show_alive();
		sleep(1);
	}
}

static void run_window(const char *package)
{
	enum action list[6], action;
	const char *title;
	char name[64];
	int failed = 0, slots;
	if (!ui_open(&ui)) {
		note("Screen: %s\n", strerror(errno));
		ui.fd = -1;	/* goes on without it, the package was started on purpose */
	} else {
		note("Screen: %s, %ux%u, %u bits, page at %u, %u bytes per line, %u bytes\n", ui.device, ui.var.xres,
			ui.var.yres, ui.var.bits_per_pixel, ui.var.yoffset, ui.fix.line_length, ui.fix.smem_len);
		ui_screen(&ui, "Enigma2 setup", "Checking the package and the receiver ...", "Please wait...");
	}
#ifndef BACK
	failed = package_open(package);
#else
	(void)package;
#endif
	box_read();
	if (failed && !*box.problem)
		snprintf(box.problem, sizeof(box.problem), "%s", box_error);
	offers(list);
	action = list[0];
	title = actions[action].title;
	note("Menu: %s\n", actions[action].name);
	stick();
	for (int left = action == A_RESTART ? RESULT_SECONDS : START_SECONDS; left > 0; left--) {
		if (ui.fd >= 0)
			show_menu(list, 1, 0, left);
		show_alive();
		sleep(1);
	}
	if (action != A_RESTART) {
		slots = box.slots;
		progress_title = title;
		note("Action: %s\n", title);
		show_progress("", 0);
		if (box.boot == BOOT_ANDROID)
			save_settings(name, sizeof(name));	/* the copy in the eMMC is the important one */
		failed = action == A_ANDROID ? box_android() : box_install(0, show_progress);
		note("Action: %s\n", failed ? "failed" : "done");
		stick();
#ifdef DRY_RUN
		(void)slots;
		result_page(title, failed, failed ? box_error : "Nothing was written.", failed ? "" : "Window and package work.");
#else
		if (failed)
			result_page(title, 1, box_error, "The receiver still starts Android or the system of before. Start the package again.");
		else if (action == A_ANDROID)
			result_page(title, 0, "Android starts again.", slots ? "Android has 1 GB for its data. To get all of the room "
				"back, reset Android to its factory settings in its own settings." : "");
		else
			result_page(title, 0, "The receiver is ready for Enigma2.",
				"Without Enigma2 the recovery starts. It sets up an SD card or the internal memory and installs an image.");
#endif
	}
	save_report();
	if (ui.fd < 0)
		return;
	ui_screen(&ui, "Restart", "The receiver restarts now.", "Please wait...");
	usleep(1500000);
	ui_close(&ui);
}
#else
/* 1 to restart */
static int run_action(enum action action)
{
	const char *title = actions[action].title;
	char text[512], name[64];
	int failed, answer, slots;
	if (action == A_RESTART)
		return 1;
	if (action == A_SAVE) {
		ui_screen(&ui, title, "Saving ...", "Please wait...");
		failed = save_settings(name, sizeof(name));
		snprintf(text, sizeof(text), "Saved as %s on the USB stick.", name);
		answer = ask(title, failed ? "ERROR" : "DONE", failed ? box_error : text, failed,
			"The entry \"Back to Android\" does not need this file. It is for HiTool, if nothing else helps.",
			"SHORT: Back   LONG: Restart\t");
		return answer != 0;
	}
	if (action == A_ANDROID)
		snprintf(text, sizeof(text), box.slots ? "This deletes Enigma2 in the internal memory!" :
			"The receiver will start Android without the menu.");
	else
		snprintf(text, sizeof(text), "Takes less than a minute. Do not switch off the receiver.");
	answer = ask(title, action == A_ANDROID && box.slots ? "ENIGMA2 IS DELETED" : "PLEASE CONFIRM", text, 1, action_text(action), "SHORT: Cancel   LONG: Start\t");
	if (answer < 1)
		return answer < 0;
	slots = box.slots;
	progress_title = title;
	note("Action: %s\n", title);
	show_progress("", 0);
	if (box.boot == BOOT_ANDROID)
		save_settings(name, sizeof(name));	/* the copy in the eMMC is the important one */
	failed = action == A_ANDROID ? box_android() : box_install(action == A_AGAIN, show_progress);
	note("Action: %s\n", failed ? "failed" : "done");
	stick();	/* the report, for the case that nobody chooses to restart */
	if (failed) {
		snprintf(text, sizeof(text), "%s", box_error);
		box_read();
		answer = ask(title, "ERROR", text, 1, box.boot == BOOT_MENU ? "Please try again now. After a restart Android may start." :
			"The receiver still starts as before. You can try again.", "SHORT: Back   LONG: Restart\t");
		return answer != 0;
	}
#ifdef DRY_RUN
	(void)slots;
	answer = ask(title, "TEST PASSED", "Nothing was written.", 0,
		"Window, button and package work.\nTo end the test, hold the button for one second.",
		"SHORT: Back   LONG: Restart\t");
#else
	answer = ask(title, "DONE", action == A_ANDROID ? "Android starts again." : "The receiver is ready for Enigma2.", 0,
		action == A_ANDROID ? slots ? "Android has 1 GB for its data. To get all of the room back, reset Android to its "
		"factory settings in its own settings." : "" :
		"If you have an SD card with Enigma2, put it in before you restart.\n"
		"Without Enigma2 the recovery starts. It sets up an SD card or the internal memory and installs an image.",
		"SHORT: Back   LONG: Restart\t");
#endif
	return answer != 0;
}

static void run_window(const char *package)
{
	enum action list[6];
	int selected = 0, count, shown = -1, failed;
	uint32_t since;
	failed = !ui_open(&ui);
	if (failed)
		note("Screen: %s\n", strerror(errno));
	else {
		note("Screen: %s, %ux%u, %u bits, page at %u, %u bytes per line, %u bytes\n", ui.device, ui.var.xres,
			ui.var.yres, ui.var.bits_per_pixel, ui.var.yoffset, ui.fix.line_length, ui.fix.smem_len);
		ui_screen(&ui, "Enigma2 setup", "Checking the package and the receiver ...", "Please wait...");
	}
	failed |= package_open(package);
	box_read();
	if (*box_error && !*box.problem)
		snprintf(box.problem, sizeof(box.problem), "%s", box_error);
	if (ui.fd < 0) {
		save_report();
		return;	/* nobody sees what happens, so nothing happens */
	}
	if (button_down() < 0 && !*box.problem)
		snprintf(box.problem, sizeof(box.problem), "The button at the receiver cannot be read.");
	since = milliseconds();
	for (;;) {
		int seconds = (button_down() < 0 ? 25 : IDLE_SECONDS) - (int)((milliseconds() - since) / 1000);
		char press;
		count = offers(list);
		if (selected >= count)
			selected = 0;
		if (seconds <= 0) {
			note("No key was pressed\n");
			break;
		}
		if (shown != selected)
			note("Menu: %s\n", actions[list[selected]].name);
		shown = selected;
		show_menu(list, count, selected, seconds);
		press = wait_press(200);
		if (!press)
			continue;
		since = milliseconds();
		if (press == 's')
			selected = (selected + 1) % count;
		else {
			if (run_action(list[selected]))
				break;
			selected = 0;
			shown = -1;
			since = milliseconds();
			forget_presses();
		}
	}
	save_report();
	ui_screen(&ui, "Restart", "The receiver restarts now.\n\nRelease the button and do not press it until the receiver has "
		"started.", "Please wait...");
	usleep(1500000);
	ui_close(&ui);
}
#endif

/* The recovery */

static int recovery_is(pid_t recovery, char state)
{
	char path[32], text[128] = "", *end;
	int fd;
	snprintf(path, sizeof(path), "/proc/%d/stat", (int)recovery);
	fd = open(path, O_RDONLY | O_CLOEXEC);
	if (fd < 0)
		return 0;
	(void)!read(fd, text, sizeof(text) - 1);
	close(fd);
	end = strrchr(text, ')');
	return strstr(text, "(recovery)") && end && (!state || end[2] == state);
}

/*
 * Lets the recovery go on, and returns when it is safe to exit. During an update a thread of it logs the temperature
 * every 20 s. If our exit comes just between two of its waits, it misses that the update is over, and the recovery
 * waits for this thread for ever: no restart, and the order for the recovery stays in misc. After a stop of more than
 * 20 s the wait is over with SIGCONT, so an exit right behind it often hits that moment.
 */
static void recovery_go_on(pid_t recovery, uint32_t started)
{
	uint32_t now = milliseconds(), phase;
	if (now - started >= TEMPERATURE_MS)
		started = now;
	kill(recovery, SIGCONT);
	button_wait_released();	/* two seconds at least */
	phase = (milliseconds() - started) % TEMPERATURE_MS;
	if (phase < 1000 || phase > TEMPERATURE_MS - 1000)
		usleep(2000000);
}

int main(int argc, char **argv)
{
	int to_window[2], from_window[2], status = 0;
	pid_t recovery = getppid(), window;
	uint32_t heard, started = milliseconds();
	if (argc < 4) {
		fprintf(stderr, "only for the recovery\n");
		return 1;
	}
	signal(SIGPIPE, SIG_IGN);
	note(ORM_TITLE " " VERSION ", interface %s, package %s\n", argv[1], argv[3]);
	button_open();
	if (pipe2(to_window, O_CLOEXEC | O_NONBLOCK) || pipe2(from_window, O_CLOEXEC | O_NONBLOCK)) {
		note("pipe: %s\n", strerror(errno));
		return 1;
	}
	if (recovery_is(recovery, 0)) {
		int stopped = !kill(recovery, SIGSTOP);
		for (int i = 0; stopped && i < 50 && !recovery_is(recovery, 'T'); i++)
			usleep(10000);
		usleep(100000);	/* the last picture of its other threads */
		note("Recovery: %s\n", stopped && recovery_is(recovery, 'T') ? "stopped" : "not stopped");
	}
	order_clear();	/* without it everything works as well, but the power must not go away */
	*box_error = 0;
	window = fork();
	if (!window) {
		presses = to_window[0];
		alive = from_window[1];
		run_window(argv[3]);
		_exit(0);
	}
	heard = milliseconds();
	while (window > 0 && !waitpid(window, &status, WNOHANG)) {
		char bytes[64], press = button_press();
		if (press)
			(void)!write(to_window[1], &press, 1);
		if (read(from_window[0], bytes, sizeof(bytes)) > 0)
			heard = milliseconds();
		if (milliseconds() - heard > SILENT_MS) {
			note("The window does not respond\n");
			kill(window, SIGKILL);
			heard = milliseconds();
		}
		usleep(10000);
	}
	if (window < 0 || !WIFEXITED(status) || WEXITSTATUS(status))
		note("The window ended with %#x\n", status);
	button_wait_released();
	note("End\n");
	if (recovery_is(recovery, 0))
		recovery_go_on(recovery, started);
	return 0;	/* the recovery restarts the receiver */
}

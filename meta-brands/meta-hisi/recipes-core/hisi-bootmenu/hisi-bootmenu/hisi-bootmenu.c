/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * Boot menu of the HiSilicon receivers, runs in the initramfs: on the TV with the screens of OpenRecoveryManager
 * and at the same time on the front display. Each output may be missing, the menu then works with the others.
 *
 * hisi-bootmenu menu [-d NUMBER] [-t SECONDS] [-m MODE] ENTRIES RESULT
 *	ENTRIES has a line per entry: number, name, title, text and s (slot), t (tool), a (Android) or e (empty, not
 *	selectable), separated by tabs. The number is one digit, 0 is the tenth entry. Whatever follows is not used
 *	here. The chosen number is written to RESULT. -t 0: no countdown.
 * hisi-bootmenu message [-m MODE] TITLE FILE
 *	Shows the text of FILE, which may change, until the program is stopped.
 * hisi-bootmenu same DIRECTORY MODULE...
 *	0 if the loaded modules are the files of the directory.
 */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <linux/input.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

#include "hisi-screen.h"

#define MAX_ENTRIES 10
#define MAX_INPUTS 16
#define ALIVE_FILE "/run/bootmenu.alive"
#define SHOWN_FILE "/run/bootmenu.shown"	/* the drivers work, init needs to know */
#define FRONT_KEY_DEVICE "Hisi Front Panel Button Controls"
#define KEY_FRONT (KEY_MAX + 1)	/* the only key at the box */
#define FRONT_KEY_SECONDS 5
#define RELEASED_MS 2000

struct entry {
	char number[2];
	char name[64];
	char title[96];
	char text[256];
	char kind;	/* s, t, a, e */
};

static volatile sig_atomic_t stopped;

static void stop(int number)
{
	(void)number;
	stopped = 1;
}

/* init starts the last slot when this time stands still. */
static void alive(void)
{
	FILE *file = fopen(ALIVE_FILE ".new", "w");
	if (!file)
		return;
	fprintf(file, "%u\n", (unsigned)(milliseconds() / 1000));
	if (!fclose(file))
		rename(ALIVE_FILE ".new", ALIVE_FILE);
}

/* The keys */

static struct {
	int fd;
	int front;
} inputs[MAX_INPUTS];

static void inputs_open(void)
{
	for (int i = 0; i < MAX_INPUTS; i++) {
		char path[32], name[64] = "";
		if (inputs[i].fd > 0)
			continue;
		snprintf(path, sizeof(path), "/dev/input/event%d", i);
		inputs[i].fd = open(path, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
		if (inputs[i].fd < 0)
			continue;
		ioctl(inputs[i].fd, EVIOCGNAME(sizeof(name) - 1), name);
		inputs[i].front = !strcmp(name, FRONT_KEY_DEVICE);
		fprintf(stderr, "bootmenu keys of %s\n", name);
	}
}

/* The next key within the time, 0 without one. */
static int input_key(int timeout_ms)
{
	struct pollfd polled[MAX_INPUTS];
	struct input_event event;
	for (int i = 0; i < MAX_INPUTS; i++)
		polled[i] = (struct pollfd){.fd = inputs[i].fd > 0 ? inputs[i].fd : -1, .events = POLLIN};
	if (poll(polled, MAX_INPUTS, timeout_ms) <= 0)
		return 0;
	for (int i = 0; i < MAX_INPUTS; i++) {
		ssize_t size;
		if (!polled[i].revents)
			continue;
		while ((size = read(inputs[i].fd, &event, sizeof(event))) == (ssize_t)sizeof(event)) {
			if (event.type != EV_KEY || !event.value)
				continue;
			if (!inputs[i].front)
				return event.code;
			if (event.code == KEY_POWER && event.value == 1)
				return KEY_FRONT;
		}
		if (size < 0 && errno != EAGAIN && errno != EINTR) {	/* unplugged */
			close(inputs[i].fd);
			inputs[i].fd = 0;
		}
	}
	return 0;
}

static int key_down(void)
{
	for (int i = 0; i < MAX_INPUTS; i++) {
		uint8_t keys[KEY_MAX / 8 + 1] = {0};
		if (inputs[i].fd <= 0 || ioctl(inputs[i].fd, EVIOCGKEY(sizeof(keys)), keys) < 0)
			continue;
		for (size_t k = 0; k < sizeof(keys); k++)
			if (keys[k])
				return 1;
	}
	return 0;
}

/* The menu */

static int read_entries(const char *path, struct entry *entries)
{
	char line[512];
	int count = 0;
	FILE *file = fopen(path, "r");
	if (!file) {
		perror(path);
		return 0;
	}
	while (count < MAX_ENTRIES && fgets(line, sizeof(line), file)) {
		struct entry *entry = &entries[count];
		char *rest = line, *fields[5];
		int n = 0;
		line[strcspn(line, "\r\n")] = 0;
		while (n < 5 && rest)
			fields[n++] = strsep(&rest, "\t");
		if (n < 5 || strlen(fields[0]) != 1 || !strchr("stae", fields[4][0]))
			continue;
		snprintf(entry->number, sizeof(entry->number), "%s", fields[0]);
		snprintf(entry->name, sizeof(entry->name), "%s", fields[1]);
		snprintf(entry->title, sizeof(entry->title), "%s", fields[2]);
		snprintf(entry->text, sizeof(entry->text), "%s", fields[3]);
		entry->kind = fields[4][0];
		count++;
	}
	fclose(file);
	return count;
}

static void tv_menu(const struct entry *entries, int count, int selected, int seconds)
{
	const char *names[MAX_ENTRIES], *icons[MAX_ENTRIES];
	char marks[MAX_ENTRIES], card[64], digits[8], footer[160];
	if (!tv.screen)
		return;
	for (int i = 0; i < count; i++) {
		names[i] = entries[i].name;
		icons[i] = entries[i].kind == 't' || entries[i].kind == 'a' ? UI_ICON_PLUGINS : UI_ICON_SLOT;
		marks[i] = entries[i].kind == 'e' ? 2 : 0;
	}
	ui_sidebar(&tv.ui, names, icons, count, marks);
	ui_sidebar_select(&tv.ui, selected, 1);
	snprintf(card, sizeof(card), seconds == 1 ? "Starts in 1 second" : "Starts in %d seconds", seconds);
	snprintf(digits, sizeof(digits), "%s-%s", count > 9 ? "0" : entries[0].number, count > 9 ? "9" : entries[count - 1].number);
	ui_keys(footer, sizeof(footer), &(struct ui_key_names){.arrows = "Select", .digit_keys = digits,
		.digits = "Start directly", .ok = "Start"});
	ui_preview(&tv.ui, &(struct ui_card_page){.title = entries[selected].title, .card = seconds >= 0 ? card : NULL,
		.body = entries[selected].text, .footer = footer});
}

static void lcd_menu(const struct entry *entries, int count, int selected, int seconds)
{
	char texts[MAX_ENTRIES][72], marks[MAX_ENTRIES], corner[16] = "";
	const char *rows[MAX_ENTRIES];
	for (int i = 0; i < count; i++) {
		snprintf(texts[i], sizeof(texts[i]), "%s %s", entries[i].number, entries[i].name);
		rows[i] = texts[i];
		marks[i] = entries[i].kind == 'e';
	}
	if (seconds >= 0)
		snprintf(corner, sizeof(corner), "%d s", seconds);
	lcd_list(ORM_TITLE, corner, rows, marks, count, selected);
}

/* Android needs a restart, and there the loader looks for OK, Home and the key at the box for some seconds. With one
 * of them it starts the recovery of Android, which resets Android to its factory settings without a question. */
static void android_message(const struct entry *entry)
{
	uint32_t released = milliseconds(), tick = 0;
	if (tv.screen)
		ui_screen(&tv.ui, entry->title, "Starting ...\n\nDo not press any key until Android is on the screen.",
			"Please wait...");
	lcd_message(ORM_TITLE, "Android is starting.\n\nDo not press any key.");
	while (!stopped && milliseconds() - released < RELEASED_MS) {
		if (input_key(100) || key_down())
			released = milliseconds();
		if (milliseconds() - tick >= 1000) {
			tick = milliseconds();
			alive();
		}
	}
	note("keys released");
}

static int step(const struct entry *entries, int count, int selected, int direction)
{
	for (int i = 0; i < count; i++) {
		selected = (selected + direction + count) % count;
		if (entries[selected].kind != 'e')
			break;
	}
	return selected;
}

static int write_result(const char *path, const char *number)
{
	char temporary[128];
	FILE *file;
	snprintf(temporary, sizeof(temporary), "%s.new", path);
	file = fopen(temporary, "w");
	if (!file || fprintf(file, "%s\n", number) < 0 || fclose(file) || rename(temporary, path)) {
		perror(path);
		return 1;
	}
	return 0;
}

static int run_menu(const char *mode, const char *first, int timeout, const char *path, const char *result)
{
	struct entry entries[MAX_ENTRIES];
	uint32_t since, tick = 0;
	int count = read_entries(path, entries), selected = -1, chosen = 0, first_picture = 1;
	char message[128];
	for (int i = 0; i < count; i++)
		if (entries[i].kind != 'e' && (selected < 0 || (first && !strcmp(entries[i].number, first))))
			selected = i;
	if (selected < 0) {
		fprintf(stderr, "bootmenu: nothing to choose\n");
		return 1;
	}
	alive();
	inputs_open();
	lcd_open();
	lcd_menu(entries, count, selected, timeout > 0 ? timeout : -1);	/* before the TV, which takes longer */
	tv_open(mode);
	since = milliseconds();
	while (!stopped && !chosen) {
		int seconds = -1, key;
		if (timeout > 0) {
			int left = timeout * 1000 - (int)(milliseconds() - since);
			if (left <= 0)
				break;
			seconds = (left + 999) / 1000;
		}
		tv_menu(entries, count, selected, seconds);
		lcd_menu(entries, count, selected, seconds);
		if (first_picture) {
			int file = open(SHOWN_FILE, O_WRONLY | O_CREAT | O_CLOEXEC, 0644);
			if (file >= 0)
				close(file);
			note("menu shown");
		}
		first_picture = 0;
		key = input_key(timeout > 0 ? 200 : 500);
		if (milliseconds() - tick >= 1000) {
			tick = milliseconds();
			alive();
			inputs_open();
			tv_poll(mode);
		}
		if (!key)
			continue;
		fprintf(stderr, "bootmenu key %d\n", key);
		switch (key) {
		case KEY_FRONT:	/* goes on to the next entry, the countdown starts it */
			selected = step(entries, count, selected, 1);
			timeout = FRONT_KEY_SECONDS;
			since = milliseconds();
			break;
		case KEY_UP:
		case KEY_LEFT:
		case KEY_CHANNELUP:
			selected = step(entries, count, selected, -1);
			timeout = 0;
			break;
		case KEY_DOWN:
		case KEY_RIGHT:
		case KEY_CHANNELDOWN:
			selected = step(entries, count, selected, 1);
			timeout = 0;
			break;
		case KEY_OK:
		case KEY_ENTER:
		case KEY_SELECT:
		case KEY_GREEN:
			chosen = 1;
			break;
		case KEY_1: case KEY_2: case KEY_3: case KEY_4: case KEY_5:
		case KEY_6: case KEY_7: case KEY_8: case KEY_9: case KEY_0:
			for (int i = 0; i < count; i++)
				if (entries[i].number[0] == (key == KEY_0 ? '0' : '1' + key - KEY_1) && entries[i].kind != 'e') {
					selected = i;
					chosen = 1;
				}
			timeout = 0;
			break;
		default:	/* any other key only stops the countdown */
			timeout = 0;
			break;
		}
	}
	if (stopped)
		return 1;
	note("entry chosen");
	if (tv.screen)
		ui_sidebar_select(&tv.ui, selected, 1);
	if (entries[selected].kind == 'a') {
		android_message(&entries[selected]);
		return stopped ? 1 : write_result(result, entries[selected].number);
	}
	snprintf(message, sizeof(message), "%s is starting", entries[selected].title);
	if (tv.screen)
		ui_screen(&tv.ui, entries[selected].title, "Starting ...", "Please wait...");
	lcd_message(ORM_TITLE, message);
	return write_result(result, entries[selected].number);
}

static int run_message(const char *mode, const char *title, const char *path)
{
	lcd_open();
	tv_open(mode);
	while (!stopped) {
		char text[1024] = "";
		FILE *file = fopen(path, "r");
		if (file) {
			text[fread(text, 1, sizeof(text) - 1, file)] = 0;
			fclose(file);
		}
		if (tv.screen)
			ui_preview(&tv.ui, &(struct ui_card_page){.title = title, .body = text});
		lcd_message(ORM_TITLE, text);
		sleep(1);
		tv_poll(mode);
	}
	return 0;
}

/* The loaded modules */

static size_t read_file(const char *path, char **data)
{
	size_t used = 0, size = 0;
	FILE *file = fopen(path, "r");
	*data = NULL;
	if (!file)
		return 0;
	for (;;) {
		size_t got;
		if (used == size) {
			char *larger = realloc(*data, size = size ? size * 2 : 65536);
			if (!larger) {
				used = 0;
				break;
			}
			*data = larger;
		}
		got = fread(*data + used, 1, size - used, file);
		if (!got)
			break;
		used += got;
	}
	fclose(file);
	return used;
}

/* Every build of a module has another build ID, a note which the kernel keeps. */
static int same_modules(const char *directory, char *const modules[], int count)
{
	int differ = 0;
	for (int i = 0; i < count; i++) {
		char path[320], *note_loaded, *file;
		size_t note_size, file_size;
		snprintf(path, sizeof(path) - 32, "/sys/module/%s", modules[i]);
		for (char *c = path + 12; *c; c++)
			if (*c == '-')
				*c = '_';	/* hisi-ir.ko is the module hisi_ir */
		if (access(path, F_OK))
			continue;	/* not loaded */
		strcat(path, "/notes/.note.gnu.build-id");
		note_size = read_file(path, &note_loaded);
		snprintf(path, sizeof(path), "%s/%s.ko", directory, modules[i]);
		file_size = read_file(path, &file);
		if (!note_size || !file_size || !memmem(file, file_size, note_loaded, note_size)) {
			fprintf(stderr, "bootmenu: %s of the slot is another one\n", modules[i]);
			differ = 1;
		}
		free(note_loaded);
		free(file);
	}
	return differ;
}

int main(int argc, char *argv[])
{
	const char *mode = NULL, *first = NULL;
	int timeout = 5, option, result = 2;
	const char *command = argc > 1 ? argv[1] : "";
	struct sigaction action = {.sa_handler = stop};

	if (!strcmp(command, "same") && argc > 3)
		return same_modules(argv[2], argv + 3, argc - 3);
	sigaction(SIGTERM, &action, NULL);
	sigaction(SIGINT, &action, NULL);
	optind = 2;
	while (argc > 1 && (option = getopt(argc, argv, "d:m:t:")) != -1) {
		switch (option) {
		case 'd': first = optarg; break;
		case 'm': mode = optarg; break;
		case 't': timeout = atoi(optarg); break;
		default: return 2;
		}
	}
	if (!strcmp(command, "menu") && argc == optind + 2)
		result = run_menu(mode, first, timeout, argv[optind], argv[optind + 1]);
	else if (!strcmp(command, "message") && argc == optind + 2)
		result = run_message(mode, argv[optind], argv[optind + 1]);
	else
		fprintf(stderr, "usage: hisi-bootmenu menu|message|same ..., see the source\n");
	tv_close();
	note("closed");
	return result;
}

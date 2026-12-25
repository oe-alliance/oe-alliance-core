// SPDX-License-Identifier: GPL-2.0-only
/*
 * remoteload - key tables for the IR receiver of the first WeTek Play
 *
 *   remoteload table.conf [table2.conf ...]
 *
 * The driver (am_remote.c) takes the keys of several remotes at the same
 * time, each known by its custom code. The files have the form of Amlogic's
 * remotecfg:
 *
 *   factory_code = 0xff000001	custom code << 16 | 1
 *   key_begin
 *     0x59 116			scan code, Linux key code
 *   key_end
 *
 * The other settings (repeat_enable, release_delay, reg_control, ...) are
 * those of the receiver: the first file counts.
 */
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <linux/ioctl.h>
#include <sys/ioctl.h>

#define DEVICE		"/dev/amremote"
#define MAX_TABLES	4

/* am_remote.h: _IOW_BAD('I', nr, sizeof(short)), the size of that size */
#define REMOTE_IOW(nr)	_IOC(_IOC_WRITE, 'I', nr, sizeof(size_t))
#define RESET_KEYS	REMOTE_IOW(3)
#define SET_KEY		REMOTE_IOW(4)
#define SET_CODE	REMOTE_IOW(100)
#define SET_TABLE_CODE	REMOTE_IOW(140)

/* in this order: the repeat times count when the repeat is switched on */
static const struct {
	const char *name;
	unsigned long request;
} settings[] = {
	{ "repeat_delay", REMOTE_IOW(6) },
	{ "repeat_peroid", REMOTE_IOW(7) },
	{ "repeat_enable", REMOTE_IOW(8) },
	{ "debug_enable", REMOTE_IOW(9) },
	{ "work_mode", REMOTE_IOW(10) },
	{ "release_delay", REMOTE_IOW(99) },
	{ "reg_control", REMOTE_IOW(102) },
};
#define SETTINGS (sizeof(settings) / sizeof(settings[0]))

static int set(int fd, unsigned long request, unsigned int value)
{
	unsigned long arg = value;

	if (ioctl(fd, request, &arg) < 0) {
		fprintf(stderr, "%s: request %lu: %s\n", DEVICE,
			request & 0xff, strerror(errno));
		return -1;
	}
	return 0;
}

static int load(int fd, const char *path, unsigned int table)
{
	unsigned int value[SETTINGS], code = 0, keys = 0, i;
	int have[SETTINGS] = { 0 }, have_code = 0, in_keys = 0;
	char line[256], name[64], text[64], *end;
	FILE *file = fopen(path, "r");

	if (!file) {
		fprintf(stderr, "%s: %s\n", path, strerror(errno));
		return -1;
	}
	while (fgets(line, sizeof(line), file)) {
		unsigned long scan, key;

		line[strcspn(line, "#;\r\n")] = '\0';
		if (sscanf(line, " %63[^ \t=]", name) != 1)
			continue;
		if (!strcmp(name, "key_begin")) {
			in_keys = 1;
		} else if (!strcmp(name, "key_end")) {
			in_keys = 0;
		} else if (in_keys) {
			scan = strtoul(name, &end, 0);
			if (*end || scan > 0xff ||
			    sscanf(line, " %*s %lu", &key) != 1 ||
			    !key || key > 0x2ff) {
				fprintf(stderr, "%s: no key: %s\n", path, line);
				continue;
			}
			if (set(fd, SET_KEY, (table << 8 | scan) << 16 | key))
				goto fail;
			keys++;
		} else if (sscanf(line, " %*[^=]= %63s", text) == 1) {
			unsigned long number = strtoul(text, &end, 0);

			if (*end)
				continue;
			if (!strcmp(name, "factory_code")) {
				code = number >> 16;
				have_code = 1;
			}
			for (i = 0; i < SETTINGS; i++)
				if (!strcmp(name, settings[i].name)) {
					value[i] = number;
					have[i] = 1;
				}
		}
	}
	fclose(file);
	if (!have_code || !keys) {
		fprintf(stderr, "%s: no factory_code or no keys\n", path);
		return -1;
	}
	if (table)
		return set(fd, SET_TABLE_CODE, table << 16 | code);
	for (i = 0; i < SETTINGS; i++)
		if (have[i] && set(fd, settings[i].request, value[i]))
			return -1;
	return set(fd, SET_CODE, code);
fail:
	fclose(file);
	return -1;
}

int main(int argc, char *argv[])
{
	int fd, i, ret = 0;

	if (argc < 2 || argc > MAX_TABLES + 1) {
		fprintf(stderr, "Usage: %s table.conf [up to %d tables]\n",
			argv[0], MAX_TABLES);
		return 2;
	}
	fd = open(DEVICE, O_RDWR);
	if (fd < 0) {
		fprintf(stderr, "%s: %s\n", DEVICE, strerror(errno));
		return 1;
	}
	ioctl(fd, RESET_KEYS, 0);
	for (i = 1; i < argc; i++)
		if (load(fd, argv[i], i - 1))
			ret = 1;
	close(fd);
	return ret;
}

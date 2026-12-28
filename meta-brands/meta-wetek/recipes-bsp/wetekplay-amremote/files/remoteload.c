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
 * A file can have more than one factory_code, each with its keys after it: the
 * power key of the remote of the Play has one of its own. What several files
 * say of a key or of a setting of the receiver (repeat_enable, release_delay,
 * reg_control, ...) counts in the first one, so a taught remote goes first.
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
#define MAX_TABLES	8	/* REMOTE_TABLES of the driver */

/* am_remote.h: _IOW_BAD('I', nr, sizeof(short)), the size of that size */
#define REMOTE_IOW(nr)	_IOC(_IOC_WRITE, 'I', nr, sizeof(size_t))
#define RESET_KEYS	REMOTE_IOW(3)
#define SET_KEY		REMOTE_IOW(4)
#define SET_CODE	REMOTE_IOW(100)
#define SET_TABLE_CODE	REMOTE_IOW(140)

/* in this order: the repeat times count when the repeat is switched on */
static struct {
	const char *name;
	unsigned long request;
	unsigned int value;
	int have;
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

static struct table {
	unsigned int code;
	unsigned short keys[256];
} tables[MAX_TABLES];
static unsigned int count;

static struct table *find_table(unsigned int code)
{
	unsigned int i;

	for (i = 0; i < count; i++)
		if (tables[i].code == code)
			return &tables[i];
	if (count == MAX_TABLES)
		return NULL;
	tables[count].code = code;
	return &tables[count++];
}

static int load(const char *path)
{
	char line[256], name[64], text[64], *end;
	struct table *table = NULL;
	int in_keys = 0, keys = 0;
	unsigned int i;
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
			if (table && !table->keys[scan])
				table->keys[scan] = key;
			keys++;
		} else if (sscanf(line, " %*[^=]= %63s", text) == 1) {
			unsigned long number = strtoul(text, &end, 0);

			if (*end)
				continue;
			if (!strcmp(name, "factory_code")) {
				table = find_table(number >> 16);
				if (!table)
					fprintf(stderr, "%s: too many remotes\n",
						path);
			}
			for (i = 0; i < SETTINGS; i++)
				if (!strcmp(name, settings[i].name) &&
				    !settings[i].have) {
					settings[i].value = number;
					settings[i].have = 1;
				}
		}
	}
	fclose(file);
	if (!table || !keys) {
		fprintf(stderr, "%s: no factory_code or no keys\n", path);
		return -1;
	}
	return 0;
}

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

int main(int argc, char *argv[])
{
	unsigned int i, scan;
	int fd, n, ret = 0;

	if (argc < 2) {
		fprintf(stderr, "Usage: %s table.conf ...\n", argv[0]);
		return 2;
	}
	for (n = 1; n < argc; n++)
		if (load(argv[n]))
			ret = 1;
	if (!count)
		return 1;
	fd = open(DEVICE, O_RDWR);
	if (fd < 0) {
		fprintf(stderr, "%s: %s\n", DEVICE, strerror(errno));
		return 1;
	}
	ioctl(fd, RESET_KEYS, 0);
	for (i = 0; i < count; i++)
		for (scan = 0; scan < 256; scan++)
			if (tables[i].keys[scan] &&
			    set(fd, SET_KEY, (i << 8 | scan) << 16 |
				tables[i].keys[scan]))
				ret = 1;
	for (i = 0; i < SETTINGS; i++)
		if (settings[i].have &&
		    set(fd, settings[i].request, settings[i].value))
			ret = 1;
	for (i = 0; i < count; i++)
		if (i ? set(fd, SET_TABLE_CODE, i << 16 | tables[i].code) :
			set(fd, SET_CODE, tables[i].code))
			ret = 1;
	close(fd);
	return ret;
}

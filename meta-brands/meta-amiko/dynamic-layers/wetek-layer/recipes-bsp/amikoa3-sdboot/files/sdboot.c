/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * Start of the Amiko A3 from the SD card after every power on, or no longer
 *
 *   sdboot <environment> status          on, off or unknown
 *   sdboot <environment> on <copy>       <copy> gets the environment as it was
 *   sdboot <environment> off
 *
 * <environment> is that of the U-Boot 2011.03, an MTD device or, for tests, a
 * file. The start command of the vendor is kept in a variable of its own and
 * runs when there is no card of openATV. Only sectors that change are written,
 * and all is read back. When it does not come back as written, the old
 * contents are restored.
 */
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

#include <mtd/mtd-user.h>

#define SIZE	0x8000		/* with the checksum in front */
#define SECTOR	0x1000
#define TRIES	3

#define SCRIPT	"openatv_sdboot"
#define SAVED	"openatv_bootcmd"
#define COMMAND	"if mmcinfo; then if fatload mmc 0 ${loadaddr} openatv.scr; " \
		"then autoscr ${loadaddr}; fi; fi"

static unsigned char old[SIZE], new[SIZE], check[SIZE];

static uint32_t crc32(const unsigned char *p, size_t n)
{
	uint32_t crc = ~0u;
	int i;

	while (n--) {
		crc ^= *p++;
		for (i = 0; i < 8; i++)
			crc = crc >> 1 ^ (crc & 1 ? 0xedb88320 : 0);
	}
	return ~crc;
}

static uint32_t get32(const unsigned char *p)
{
	return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24;
}

static int read_all(int fd, unsigned char *buf)
{
	size_t done = 0;

	while (done < SIZE) {
		ssize_t n = pread(fd, buf + done, SIZE - done, done);

		if (n <= 0)
			return -1;
		done += n;
	}
	return 0;
}

static int valid(const unsigned char *env)
{
	return get32(env) == crc32(env + 4, SIZE - 4) && env[4] &&
	       env[SIZE - 1] == 0;
}

/* the value of a variable, NULL without it */
static const char *value(const unsigned char *env, const char *name)
{
	const char *p = (const char *)env + 4, *end = (const char *)env + SIZE;
	size_t n = strlen(name);

	while (p < end && *p) {
		if (!strncmp(p, name, n) && p[n] == '=')
			return p + n + 1;
		p += strlen(p) + 1;
	}
	return NULL;
}

static int add(size_t *at, const char *name, const char *text)
{
	size_t n = strlen(name) + 1 + strlen(text) + 1;

	/* and the empty one at the end */
	if (*at + n + 1 > SIZE)
		return -1;
	*at += sprintf((char *)new + *at, "%s=%s", name, text) + 1;
	return 0;
}

static int build(int on)
{
	const char *p = (const char *)old + 4, *end = (const char *)old + SIZE;
	const char *before = value(old, on ? "bootcmd" : SAVED);
	char command[2048];
	size_t at = 4;
	uint32_t crc;

	if (!before || strlen(before) > sizeof(command) - 64)
		return -1;
	snprintf(command, sizeof(command), "%s%s",
		 on ? "run " SCRIPT "; " : "", before);

	while (p < end && *p) {
		const char *equal = strchr(p, '=');
		size_t n = strlen(p) + 1;

		if (!equal)
			return -1;
		if (!strncmp(p, "bootcmd=", 8)) {
			if (add(&at, "bootcmd", command))
				return -1;
		} else if (strncmp(p, SCRIPT "=", sizeof(SCRIPT)) &&
			   strncmp(p, SAVED "=", sizeof(SAVED))) {
			if (at + n + 1 > SIZE)
				return -1;
			memcpy(new + at, p, n);
			at += n;
		}
		p += n;
	}
	if (on && (add(&at, SAVED, before) || add(&at, SCRIPT, COMMAND)))
		return -1;
	crc = crc32(new + 4, SIZE - 4);
	new[0] = crc;
	new[1] = crc >> 8;
	new[2] = crc >> 16;
	new[3] = crc >> 24;
	return valid(new) ? 0 : -1;
}

/* the sectors that are not yet as in want */
static int write_all(int fd, int mtd, const unsigned char *want)
{
	int try, at;

	for (try = 0; try < TRIES; try++) {
		if (read_all(fd, check))
			return -1;
		if (!memcmp(check, want, SIZE))
			return 0;
		for (at = 0; at < SIZE; at += SECTOR) {
			struct erase_info_user erase = {
				.start = at, .length = SECTOR,
			};

			if (!memcmp(check + at, want + at, SECTOR))
				continue;
			if (mtd && ioctl(fd, MEMERASE, &erase))
				fprintf(stderr, "erase %x: %s\n", at,
					strerror(errno));
			if (pwrite(fd, want + at, SECTOR, at) != SECTOR)
				fprintf(stderr, "write %x: %s\n", at,
					strerror(errno));
		}
		fsync(fd);
	}
	return read_all(fd, check) || memcmp(check, want, SIZE) ? -1 : 0;
}

static int save(const char *name)
{
	int fd = open(name, O_RDWR | O_CREAT | O_EXCL, 0644), ret = -1;

	/* the first copy is the one of the vendor */
	if (fd < 0)
		return errno == EEXIST ? 0 : -1;
	if (write(fd, old, SIZE) == SIZE && !fsync(fd) && !read_all(fd, check) &&
	    !memcmp(check, old, SIZE))
		ret = 0;
	if (close(fd))
		ret = -1;
	if (ret)
		unlink(name);
	return ret;
}

int main(int argc, char **argv)
{
	struct mtd_info_user info;
	int fd, mtd, on, is_on;

	if (argc < 3) {
		fprintf(stderr, "sdboot <environment> status|on <copy>|off\n");
		return 2;
	}
	fd = open(argv[1], strcmp(argv[2], "status") ? O_RDWR : O_RDONLY);
	if (fd < 0 || read_all(fd, old)) {
		perror(argv[1]);
		return 1;
	}
	mtd = !ioctl(fd, MEMGETINFO, &info);
	if (!valid(old) || !value(old, "bootcmd") || !value(old, "loadaddr") ||
	    (mtd && (info.size != SIZE || info.erasesize != SECTOR))) {
		puts("unknown");
		return !strcmp(argv[2], "status") ? 0 : 1;
	}
	is_on = value(old, SCRIPT) && value(old, SAVED);
	if (!strcmp(argv[2], "status")) {
		puts(is_on ? "on" : "off");
		return 0;
	}
	on = !strcmp(argv[2], "on");
	if (on == is_on)
		return 0;
	if (on && (argc < 4 || save(argv[3]))) {
		fprintf(stderr, "no copy of the environment, nothing written\n");
		return 1;
	}
	if (build(on)) {
		fprintf(stderr, "cannot build the environment, nothing written\n");
		return 1;
	}
	if (!write_all(fd, mtd, new))
		return 0;
	fprintf(stderr, "not as written, back to the old environment\n");
	if (write_all(fd, mtd, old))
		fprintf(stderr, "the old environment is damaged\n");
	return 1;
}

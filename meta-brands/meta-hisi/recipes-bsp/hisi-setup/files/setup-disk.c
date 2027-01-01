/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * See setup-disk.h. Every write goes through disk_put(), which knows the few places that belong to us, and to the
 * device of one partition, so that the kernel keeps it away from all others. With DRY_RUN there is no such function
 * and the eMMC is only opened for reading.
 *
 * Whatever happens, a receiver that loses its power has to start afterwards:
 *  - The environment of the loader changes in single sectors and is valid before and after each of them, see
 *    bootenv.py. The loader needs it even to find the recovery of Android.
 *  - The first sector of the kernel is written last. Before that, bootcmd starts Android.
 *  - The order for the recovery in the partition misc is gone before the window opens, see order_clear().
 */
#define _GNU_SOURCE
#define _FILE_OFFSET_BITS 64	/* exrootfs is behind the first 4 GiB */
#include <errno.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <unistd.h>

#include "setup-board.h"
#include "setup-disk.h"

#ifndef DISK_ONLY
#define DISK "/dev/block/mmcblk0"
#define DISK_PATH(partition) (partition)->path
#define DISK_OFFSET(partition, place) ((place) - (partition)->at)
#else	/* the test on the PC has one file for all of it */
#define DISK ""
#undef O_DIRECT
#define O_DIRECT 0
#define fsync(file) 0
extern const char *disk_file;
#define DISK_PATH(partition) disk_file
#define DISK_OFFSET(partition, place) (place)
#endif
#define ORDER_PATH "/dev/block/platform/soc/f9830000.himciv200.MMC/by-name/misc"
#define ORDER "boot-recovery"
#define ORDER_SIZE 2048		/* struct bootloader_message */
#define SECTOR 512
#define BLOCK (1 << 20)
#define BLKGETSIZE64_ _IOR(0x12, 114, size_t)

#define ENV_AT (1ll << 20)			/* partition bootargs */
#define ENV_SIZE 0x10000
#define SWITCH_AT (0x3C000ll * SECTOR)		/* partition exkernel */
#define COPY_AT (SWITCH_AT + SECTOR)		/* with OWN_COPY */
#define SAVED_AT (SWITCH_AT + (1 << 20))
#define KERNEL_AT (0x807000ll * SECTOR)		/* partition exrootfs */
#define KERNEL_LIMIT (0xC800 * SECTOR)		/* what bootcmd reads */
#define RECOVERY_AT (KERNEL_AT + (64 << 20))
#define RECOVERY_LIMIT (136 << 20)
#define UIMAGE 0x6000
#define MAGIC "Hisilicon_ADVCA"
#define INCOMPLETE SWITCH_MARK "not complete"

#define TABLE "blkdevparts=mmcblk0:1M(fastboot),1M(bootargs),20M(recovery),2M(deviceinfo),8M(baseparam)," \
	"8M(pqparam),20M(logo),20M(exlogo),40M(fastplay),8M(exkernel),32M(exloader),40M(kernel),20M(misc)," \
	"40M(trustedcore),1400M(system),1400M(cache),50M(private),1000M(vendor),200M(exrootfs),8M(securestore)," \
	"82M(eonuser),"
/* The rest of it. The second one is that of our recovery with slots in the eMMC, see its emmctable.py: the text is
 * longer, what it needs comes from a variable that nothing uses. The sector and the CRC stay as they are. */
#define TABLE_FACTORY "-(userdata)"
#define TABLE_SLOTS "1024M(userdata),-(enigma2)"
#define SPARE_FACTORY "bootargs_512M=mem=512M mmz=ddr,0,0,32M vmalloc=500M"
#define SPARE_SLOTS "spare="
#define TEE "mmc read 0 0x7D400000 0x6E000 0x4000;bootm 0x7D400000;"

/* By enum boot. That of the menu is explained in bootenv.py. */
static const char *const commands[] = {
	[BOOT_ANDROID] = TEE "mmc read 0 0x1FFBFC0 0x50000 0xC800; bootm 0x1FFBFC0",
	[BOOT_SIMPLE] = TEE "mmc read 0 0x1FFBFC0 0x807000 0xC800;bootm 0x1FFBFC0",
	[BOOT_MENU] = TEE "mmc read 0 0x1FFBFC0 0x807000 0xC800;" COPY_COMMAND ";mmc read 0 1FFBFC0 3C000 1;"
		"mmc write 0 0x38F0000 0x3C000 1;bootm 0x1FFBFC0;mmc read 0 0x1FFBFC0 0x50000 0xC800;bootm 0x1FFBFC0",
};
/* The variables in front of bootcmd. The menu needs the place of the second group, copies of them go to the end. */
static const char *const kept[] = {"bootdelay", "verify", "baudrate", NULL};
static const char *const moved[] = {"ipaddr", "serverip", "netmask", "bootfile", "phy_intf", "use_mdio", "phy_addr",
	"gmac_debug", NULL};

_Static_assert(sizeof(off_t) == 8, "the eMMC is larger than 4 GiB");

struct box box;
char box_error[200];
/* The partitions with their place on the eMMC, which the loader uses. Nothing else is ever opened for writing. */
static struct partition {
	const char *path;
	long long at, bytes;
	int fd;
} partitions[] = {
	{DISK "p2", ENV_AT, 1 << 20, -1}, {DISK "p10", SWITCH_AT, 8 << 20, -1}, {DISK "p19", KERNEL_AT, 200 << 20, -1},
};
#define PARTITIONS ((int)(sizeof(partitions) / sizeof(*partitions)))
static uint8_t *bounce;		/* one block, aligned for O_DIRECT */
static uint8_t env[ENV_SIZE + 1];	/* of the loader, as it is on the eMMC */

static int fail(const char *format, ...)
{
	va_list args;
	va_start(args, format);
	vsnprintf(box_error, sizeof(box_error), format, args);
	va_end(args);
	note("Error: %s\n", box_error);
	return 1;
}

static uint32_t get(const uint8_t *data, int bytes)
{
	uint32_t value = 0;
	while (bytes--)
		value = value << 8 | data[bytes];
	return value;
}

/* CRC-32, the state without the final inversion */

static uint32_t table[256];

static uint32_t crc_add(uint32_t state, const uint8_t *data, size_t size)
{
	if (!table[1])
		for (int i = 0; i < 256; i++) {
			uint32_t c = (uint32_t)i;
			for (int bit = 0; bit < 8; bit++)
				c = c >> 1 ^ (c & 1 ? 0xedb88320u : 0);
			table[i] = c;
		}
	while (size--)
		state = table[(state ^ *data++) & 0xff] ^ state >> 8;
	return state;
}

static uint32_t crc32(const uint8_t *data, size_t size)
{
	return ~crc_add(~0u, data, size);
}

/* The state before the data, for the one after it. */
static uint32_t crc_back(uint32_t state, const uint8_t *data, size_t size)
{
	while (size--) {
		int i = 0;
		while (table[i] >> 24 != state >> 24)
			i++;
		state = (state ^ table[i]) << 8 | (uint32_t)(i ^ data[size]);
	}
	return state;
}

/* Four bytes that lead from one state to the other. */
static void crc_bridge(uint8_t bytes[4], uint32_t from, uint32_t to)
{
	static const uint8_t zero[4];
	to = crc_back(to, zero, 4) ^ from;
	for (int i = 0; i < 4; i++)
		bytes[i] = (uint8_t)(to >> 8 * i);
}

/* The eMMC */

static int disk_open(void)
{
#ifdef DRY_RUN
	int flags = O_RDONLY | O_DIRECT | O_CLOEXEC;
#else
	int flags = O_RDWR | O_DIRECT | O_CLOEXEC;
#endif
	if (!bounce && posix_memalign((void **)&bounce, 4096, BLOCK))
		return fail("no memory");
	for (int i = 0; i < PARTITIONS; i++) {
		struct partition *p = &partitions[i];
		if (p->fd < 0)
			p->fd = open(DISK_PATH(p), flags);
		if (p->fd < 0)
			return fail("%s: %s", p->path, strerror(errno));
	}
	return 0;
}

/* Past the page cache, through the bounce buffer and inside of one partition. */
static int transfer(int write, long long at, size_t size)
{
	for (int i = 0; i < PARTITIONS; i++) {
		const struct partition *p = &partitions[i];
		off_t offset = DISK_OFFSET(p, at);
		if (at < p->at || at + (long long)size > p->at + p->bytes)
			continue;
		if (at % SECTOR || size % SECTOR || size > BLOCK)
			break;
		return (write ? pwrite(p->fd, bounce, size, offset) : pread(p->fd, bounce, size, offset)) != (ssize_t)size ||
			(write && fsync(p->fd));
	}
	return 1;
}

/*
 * The recovery orders itself for the next start as soon as it runs, and takes that back at its end. If the power goes
 * away in between and the stick is not there at the next start, it erases the data of Android without a question.
 * So this takes the order back at once, in the same way: it is only for an update that has to go on, ours does not.
 * Also in the test package. Nothing is written if there is something else.
 */
int order_clear(void)
{
	static uint8_t order[ORDER_SIZE] __attribute__((aligned(4096)));
	int fd = open(ORDER_PATH, O_RDWR | O_DIRECT | O_CLOEXEC), bad;
	if (fd < 0)
		return fail("order for the recovery: %s", strerror(errno));
	bad = pread(fd, order, sizeof(order), 0) != (ssize_t)sizeof(order);
	if (!bad && memcmp(order, ORDER, sizeof(ORDER))) {
		note("Order for the recovery: %s\n", *order ? "something else, not changed" : "none");
		close(fd);
		return 0;
	}
	if (!bad) {
		memset(order, 0, sizeof(order));
		bad = pwrite(fd, order, sizeof(order), 0) != (ssize_t)sizeof(order) || fsync(fd) ||
			pread(fd, order, sizeof(order), 0) != (ssize_t)sizeof(order) || *order;
	}
	close(fd);
	if (bad)
		return fail("order for the recovery: %s", strerror(errno));
	note("Order for the recovery: cleared\n");
	return 0;
}

static size_t whole_sectors(size_t size)
{
	return (size + SECTOR - 1) / SECTOR * SECTOR;
}

static int disk_get(long long at, void *data, size_t size)
{
	uint8_t *to = data;
	while (size) {
		size_t part = size < BLOCK ? size : BLOCK;
		if (transfer(0, at, whole_sectors(part)))
			return fail("eMMC: read error at %lld MB", at >> 20);
		memcpy(to, bounce, part);
		to += part;
		at += part;
		size -= part;
	}
	return 0;
}

/* 1 if the eMMC has something else there. */
static int disk_differs(long long at, const uint8_t *data, size_t size, void (*progress)(const char *, int),
		const char *text, int from, int to)
{
	for (size_t done = 0; done < size; done += BLOCK) {
		size_t part = size - done < BLOCK ? size - done : BLOCK;
		if (transfer(0, at + (long long)done, whole_sectors(part)) || memcmp(bounce, data + done, part))
			return 1;
		if (progress)
			progress(text, from + (int)((to - from) * (long long)(done + part) / (long long)size));
	}
	return 0;
}

#ifndef DRY_RUN
#ifdef TEST_CUT
int cut_after = -1;	/* the test takes the power away after so many sectors */
#endif

static int disk_put(long long at, const uint8_t *data, size_t size)
{
	static const struct { long long from, to; } ours[] = {
		{ENV_AT, ENV_AT + 4 * SECTOR}, {SWITCH_AT, SWITCH_AT + (1 + OWN_COPY) * SECTOR}, {SAVED_AT, SAVED_AT + ENV_SIZE},
		{KERNEL_AT, KERNEL_AT + KERNEL_LIMIT}, {RECOVERY_AT, RECOVERY_AT + RECOVERY_LIMIT},
	};
	int allowed = 0;
	for (size_t i = 0; i < sizeof(ours) / sizeof(*ours); i++)
		allowed |= at >= ours[i].from && at + (long long)size <= ours[i].to;
	if (!allowed || at % SECTOR || (at < ENV_AT + ENV_SIZE && size != SECTOR))
		return fail("refused to write at %#llx", at);
	while (size) {
		size_t part = size < BLOCK ? size : BLOCK, whole = whole_sectors(part);
		memset(bounce + whole - SECTOR, 0, SECTOR);
		memcpy(bounce, data, part);
#ifdef TEST_CUT
		if (cut_after >= 0 && whole / SECTOR >= (size_t)cut_after) {
			if (cut_after)
				transfer(1, at, (size_t)cut_after * SECTOR);
			_exit(9);
		}
		cut_after -= cut_after >= 0 ? (int)(whole / SECTOR) : 0;
#endif
		if (transfer(1, at, whole))
			return fail("eMMC: write error at %lld MB: %s", at >> 20, strerror(errno));
		data += part;
		at += part;
		size -= part;
	}
	return 0;
}

/* Written and read back. Nothing is written if it is there already. */
static int disk_set(long long at, const uint8_t *data, size_t size)
{
	for (int attempt = 0; attempt < 3; attempt++) {
		if (!disk_differs(at, data, size, NULL, NULL, 0, 0))
			return 0;
		if (attempt)
			note("Written again at %#llx\n", at);
		disk_put(at, data, size);
	}
	return disk_differs(at, data, size, NULL, NULL, 0, 0) ? fail("eMMC: read back something else at %#llx", at) : 0;
}

static int sector_set(long long at, const char *text)
{
	uint8_t sector[SECTOR] = {0};
	memcpy(sector, text, strlen(text));
	return disk_set(at, sector, SECTOR);
}
#endif

/* The environment of the loader */

static size_t env_end(const uint8_t *data)
{
	size_t at = 4;
	while (at < ENV_SIZE && data[at])
		at += strlen((const char *)data + at) + 1;
	return at;
}

/* The first variable of this name, as the loader does it. */
static const char *env_value(const uint8_t *data, const char *name)
{
	size_t length = strlen(name);
	for (size_t at = 4; at < ENV_SIZE && data[at]; at += strlen((const char *)data + at) + 1)
		if (!strncmp((const char *)data + at, name, length) && data[at + length] == '=')
			return (const char *)data + at + length + 1;
	return NULL;
}

static size_t env_add(char *to, size_t used, const uint8_t *data, const char *const names[])
{
	for (; *names && used < SECTOR; names++) {
		const char *value = env_value(data, *names);
		if (!value)
			return SECTOR;
		used += snprintf(to + used, SECTOR - used, "%s=%s", *names, value) + 1;
	}
	return used;
}

/* The first sector for a boot command. Fails if it does not fill the place in front of bootargs exactly. */
static int env_first(uint8_t first[SECTOR], const uint8_t *data, enum boot boot)
{
	const char *bootargs = env_value(data, "bootargs");
	size_t at = bootargs ? (const uint8_t *)bootargs - data - strlen("bootargs=") : SECTOR, used;
	char text[SECTOR + 1] = "";
	uint32_t crc;
	if (at >= SECTOR)
		return 1;
	used = env_add(text, 0, data, kept);
	if (boot != BOOT_MENU)
		used = env_add(text, used, data, moved);
	if (used >= SECTOR)
		return 1;
	used += snprintf(text + used, SECTOR - used, "bootcmd=%s", commands[boot]) + 1;
	if (used != at - 4)
		return 1;
	memcpy(first, data, SECTOR);
	memcpy(first + 4, text, used);
	crc = ~crc_add(crc_add(~0u, first + 4, SECTOR - 4), data + SECTOR, ENV_SIZE - SECTOR);
	for (int i = 0; i < 4; i++)
		first[i] = (uint8_t)(crc >> 8 * i);
	return 0;
}

static int env_valid(const uint8_t *data)
{
	const char *bootargs;
	if (get(data, 4) != crc32(data + 4, ENV_SIZE - 4) || env_end(data) >= ENV_SIZE)
		return 0;
	bootargs = env_value(data, "bootargs");
	return bootargs && (strstr(bootargs, TABLE TABLE_FACTORY) || strstr(bootargs, TABLE TABLE_SLOTS));
}

static int env_slots(const uint8_t *data)
{
	return strstr(env_value(data, "bootargs"), TABLE TABLE_SLOTS) != NULL;
}

/* The partitions of the factory again, every byte as it was. Changes one sector, the CRC is the same. */
static int env_factory_table(uint8_t *data)
{
	const size_t more = strlen(TABLE_SLOTS) - strlen(TABLE_FACTORY);
	char *place = (char *)strstr(env_value(data, "bootargs"), TABLE TABLE_SLOTS);
	char *spare = (char *)env_value(data, "spare"), *rest;
	size_t first;
	if (!place || !spare)
		return 1;
	place += strlen(TABLE);
	spare -= strlen(SPARE_SLOTS);
	rest = place + strlen(TABLE_SLOTS);
	first = (size_t)((uint8_t *)place - data) / SECTOR;
	if (spare < rest || strlen(spare) + more != strlen(SPARE_FACTORY) ||
			first != (size_t)((uint8_t *)spare + strlen(spare) - data) / SECTOR)
		return 1;
	memcpy(place, TABLE_FACTORY, strlen(TABLE_FACTORY));
	memmove(rest - more, rest, (size_t)(spare - rest));
	memcpy(spare - more, SPARE_FACTORY, strlen(SPARE_FACTORY));
	return !env_valid(data) || env_slots(data) ? 1 : -(int)first;
}

/* Known only if every byte in front of bootargs is what we would write for it. */
static enum boot env_boot(const uint8_t *data)
{
	uint8_t first[SECTOR];
	for (enum boot boot = BOOT_ANDROID; boot <= BOOT_MENU; boot++)
		if (!env_first(first, data, boot) && !memcmp(first, data, SECTOR)) {
			for (int i = 0; moved[i]; i++)
				if (!env_value(data, moved[i]))
					return BOOT_UNKNOWN;
			return boot;
		}
	return BOOT_UNKNOWN;
}

/*
 * Copies of the moved variables behind the last one, without any change of the CRC, in at most two steps of one
 * sector. The environment of the factory ends shortly before a new sector, then they start there: the first step
 * writes them where the loader does not look yet, the second one connects them with the variable "fill".
 * Sets the sectors to write, returns their number or -1.
 */
static int env_prepare(uint8_t *data, int sectors[2])
{
	size_t end = env_end(data), start = end, next = (end / SECTOR + 1) * SECTOR, used;
	uint32_t whole = ~get(data, 4);
	const char *first;
	char text[SECTOR + 1];
	used = env_add(text, 0, data, moved);
	if (used + 5 > SECTOR)
		return -1;
	first = env_value(data, moved[0]);
	if (memmem(first, (const char *)data + end - first, "\0ipaddr=", 8))
		return 0;	/* there already */
	if (end + used + 5 > next)
		start = next;
	if (start + used + 5 > ENV_SIZE)
		return -1;
	/* empty, or left there by a first step without the second one */
	if (memcmp(data + start, text, used) || data[start + used])
		for (size_t i = start; i < start + used + 5; i++)
			if (data[i])
				return -1;
	for (size_t i = end; i < start; i++)
		if (data[i])
			return -1;
	if (start != end && (next - end < 16 || next >= 4 * SECTOR))
		return -1;
	memcpy(data + start, text, used);
	/* one byte 0 ends the variables */
	crc_bridge(data + start + used + 1, crc_add(~0u, data + 4, start + used + 1 - 4),
		crc_back(whole, data + start + used + 5, ENV_SIZE - (start + used + 5)));
	sectors[0] = (int)(start / SECTOR);
	if (start == end)
		return 1;
	/* fill=<number><four bytes>, all of them printable */
	{
		size_t size = next - end, bridge = size - 5;
		uint32_t before = crc_add(~0u, data + 4, end - 4);
		uint32_t after = crc_back(whole, data + next - 1, ENV_SIZE - (next - 1));
		uint8_t fill[SECTOR];
		memset(fill, '-', size);
		memcpy(fill, "fill=", 5);
		fill[size - 1] = 0;
		for (unsigned number = 0; number < 100000; number++) {
			int good = 1;
			for (unsigned i = 0, rest = number; i < 5; i++, rest /= 10)
				fill[5 + i] = (uint8_t)('0' + rest % 10);
			crc_bridge(fill + bridge, crc_add(before, fill, bridge), after);
			for (int i = 0; i < 4; i++)
				good &= fill[bridge + i] > ' ' && fill[bridge + i] < 127;
			if (good) {
				memcpy(data + end, fill, size);
				sectors[1] = (int)(end / SECTOR);
				return 2;
			}
		}
	}
	return -1;
}

#ifndef DRY_RUN
/* One sector of the environment. The rest of it is already there, so the result is known before. */
static int env_write(const uint8_t *wanted, int sector)
{
	static uint8_t check[ENV_SIZE + 1];
	memcpy(check, env, ENV_SIZE);
	memcpy(check + sector * SECTOR, wanted + sector * SECTOR, SECTOR);
	if (!env_valid(check))
		return fail("start settings: would not be valid, not written");
	if (disk_set(ENV_AT + sector * SECTOR, check + sector * SECTOR, SECTOR))
		return 1;
	memcpy(env, check, ENV_SIZE);
	note("Start settings: sector %d written\n", sector);
	return 0;
}

static int env_switch(enum boot boot)
{
	static uint8_t wanted[ENV_SIZE + 1];
	int sectors[2], count;
	if (boot == BOOT_MENU) {
		memcpy(wanted, env, ENV_SIZE);
		count = env_prepare(wanted, sectors);
		if (count < 0)
			return fail("start settings: no place for the menu");
		for (int i = 0; i < count; i++)
			if (env_write(wanted, sectors[i]))
				return 1;
	}
	memcpy(wanted, env, ENV_SIZE);
	if (env_first(wanted, env, boot))
		return fail("start settings: the new boot command does not fit");
	if (env_write(wanted, 0))
		return 1;
	box.boot = env_boot(env);
	return box.boot != boot ? fail("start settings: not as expected") : 0;
}

/* The start settings of Android, once and never overwritten. The first sector goes last, so it is there only with the
 * rest of them. */
static int env_save(void)
{
	if (box.saved || box.boot != BOOT_ANDROID)
		return 0;
	if (disk_set(SAVED_AT + SECTOR, env + SECTOR, ENV_SIZE - SECTOR) || disk_set(SAVED_AT, env, SECTOR))
		return 1;
	note("Start settings saved in the eMMC\n");
	box.saved = 1;
	return 0;
}
#endif

/* The package */

/* A copy of the file in the package, checked with the CRC of the ZIP file. The stick may be removed then. */
static uint8_t *package_file(const uint8_t *zip, size_t size, const char *file, uint32_t *bytes)
{
	size_t end, at;
	uint8_t *copy;
	if (size < 22)
		return NULL;
	for (end = size - 22; end && get(zip + end, 4) != 0x06054b50; end--)
		;
	at = get(zip + end + 16, 4);
	for (unsigned left = get(zip + end + 10, 2); left && at + 46 <= end; left--) {
		const uint8_t *entry = zip + at;
		unsigned name = get(entry + 28, 2);
		if (get(entry, 4) != 0x02014b50 || at + 46 + name > end)
			return NULL;
		if (name == strlen(file) && !memcmp(entry + 46, file, name)) {
			size_t local = get(entry + 42, 4), start;
			*bytes = get(entry + 24, 4);
			if (get(entry + 10, 2) || local + 30 > at)	/* 0: stored */
				return NULL;
			start = local + 30 + get(zip + local + 26, 2) + get(zip + local + 28, 2);
			if (start > at || *bytes > at - start)
				return NULL;
			copy = malloc(*bytes);
			if (!copy)
				return NULL;
			memcpy(copy, zip + start, *bytes);
			if (crc32(copy, *bytes) == get(entry + 16, 4))
				return copy;
			free(copy);
			return NULL;
		}
		at += 46 + name + get(entry + 30, 2) + get(entry + 32, 2);
	}
	return NULL;
}

static void copy_version(char version[24], const char *text)
{
	int i = 0;
	while (i < 23 && (unsigned char)text[i] > ' ' && (unsigned char)text[i] < 127) {
		version[i] = text[i];
		i++;
	}
	version[i] = 0;
}

/* From the first 32 KiB. "" if there is none, "old" for the ones before the menu. */
static void kernel_version(char version[24], const uint8_t *data)
{
	const char *name = (const char *)data + UIMAGE + 32;
	*version = 0;
	if (memcmp(data, MAGIC, strlen(MAGIC)) || memcmp(data + 0x2000, "ANDROID!", 8) || get(data + UIMAGE, 4) != 0x56190527)
		return;
	if (strncmp(name, KERNEL_NAME, strlen(KERNEL_NAME)))
		strcpy(version, "old");
	else
		copy_version(version, name + strlen(KERNEL_NAME));
}

/* From the first sector, see hisi-recovery-image.bb. The size is that of the header and the file system. */
static uint32_t recovery_version(char version[24], const uint8_t *data)
{
	char text[SECTOR + 1], found[128];
	unsigned size;
	*version = 0;
	memcpy(text, data, SECTOR);
	text[SECTOR] = 0;
	if (sscanf(text, "HISIRECOVERY 1 %u %*64[0-9a-f] %127s", &size, found) != 2 || size > RECOVERY_LIMIT - 4096)
		return 0;
	copy_version(version, found);
	return size + 4096;
}

int package_open(const char *path)
{
	struct part *kernel = &box.parts[PART_KERNEL], *recovery = &box.parts[PART_RECOVERY];
	struct stat status;
	uint8_t *zip = NULL;
	int fd = open(path, O_RDONLY | O_CLOEXEC);
	size_t done = 0;
	if (fd >= 0 && !fstat(fd, &status))
		zip = malloc((size_t)status.st_size);
	while (zip && done < (size_t)status.st_size) {
		ssize_t part = read(fd, zip + done, (size_t)status.st_size - done);
		if (part <= 0)
			break;
		done += (size_t)part;
	}
	if (fd >= 0)
		close(fd);
	if (!zip || done != (size_t)status.st_size) {
		free(zip);
		return fail("The package cannot be read: %s", strerror(errno));
	}
	kernel->image = package_file(zip, done, FILES "kernel.img", &kernel->size);
	recovery->image = package_file(zip, done, FILES "recovery.img", &recovery->size);
	free(zip);
	if (!kernel->image || !recovery->image)
		return fail("The package is damaged.");
	if (kernel->size > UIMAGE + 64 && kernel->size <= KERNEL_LIMIT)
		kernel_version(kernel->offered, kernel->image);
	if (recovery->size > 4096 && recovery_version(recovery->offered, recovery->image) != recovery->size)
		*recovery->offered = 0;
	if (!*kernel->offered || !*recovery->offered)
		return fail("The package has no valid kernel or recovery.");
	note("Package: kernel %s (%u bytes), recovery %s (%u bytes)\n", kernel->offered, kernel->size, recovery->offered,
		recovery->size);
	return 0;
}

/* The state of the receiver */

static void problem(const char *format, ...)
{
	va_list args;
	if (*box.problem)
		return;
	va_start(args, format);
	vsnprintf(box.problem, sizeof(box.problem), format, args);
	va_end(args);
	note("Problem: %s\n", box.problem);
}

#ifndef DISK_ONLY
static int file_has(const char *path, const char *text)
{
	static char data[16384];
	int fd = open(path, O_RDONLY | O_CLOEXEC);
	ssize_t size = fd < 0 ? -1 : read(fd, data, sizeof(data) - 1);
	if (fd >= 0)
		close(fd);
	if (size < 0) {
		note("%s: %s\n", path, strerror(errno));
		return 0;
	}
	data[size] = 0;
	return strstr(data, text) != NULL;
}

/* The kernel took the partitions from the same table that we expect in the environment, and they are where the loader
 * looks for them. */
static void check_receiver(void)
{
	static uint8_t one[4096] __attribute__((aligned(4096)));
	int whole = open(DISK, O_RDONLY | O_DIRECT | O_CLOEXEC);
	if (!file_has("/default.prop", MODEL "\n"))
		problem("This package is only for " MODEL_TEXT ". This is another receiver.");
	if (!file_has("/proc/cmdline", TABLE TABLE_FACTORY) && !file_has("/proc/cmdline", TABLE TABLE_SLOTS))
		problem("The internal memory has other partitions than expected.");
	for (int i = 0; i < PARTITIONS; i++) {
		const struct partition *p = &partitions[i];
		uint64_t bytes = 0;
		if (ioctl(p->fd, BLKGETSIZE64_, &bytes) || bytes != (uint64_t)p->bytes ||
				pread(whole, one, sizeof(one), p->at) != sizeof(one) ||
				disk_differs(p->at, one, sizeof(one), NULL, NULL, 0, 0)) {
			note("%s: unexpected, %llu bytes\n", p->path, (unsigned long long)bytes);
			problem("The internal memory has other partitions than expected.");
		}
	}
	if (whole >= 0)
		close(whole);
}
#else
static void check_receiver(void) {}
#endif

/* An empty sector */
static int unused(const uint8_t *data)
{
	return (!data[0] || data[0] == 0xff) && !memcmp(data, data + 1, SECTOR - 1);
}

void box_read(void)
{
	static const char *const names[] = {"unknown", "Android", "Linux without the menu", "menu"};
	static uint8_t data[ENV_SIZE + 1];
	struct part *kernel = &box.parts[PART_KERNEL], *recovery = &box.parts[PART_RECOVERY];
	*box.problem = 0;
	box.boot = BOOT_UNKNOWN;
	box.saved = box.slots = box.off = 0;
	if (disk_open() || disk_get(ENV_AT, env, ENV_SIZE)) {
		problem("The internal memory cannot be read.");
		return;
	}
	check_receiver();
	if (!env_valid(env))
		problem("The start settings of this receiver are damaged or unknown.");
	else {
		box.boot = env_boot(env);
		box.slots = env_slots(env);
		if (box.boot == BOOT_UNKNOWN)
			problem("This receiver has other start settings than expected.");
	}
	/* the place for the switch and the saved settings: empty, or ours */
	for (int i = 0; i <= OWN_COPY; i++)
		if (!disk_get(SWITCH_AT + i * SECTOR, data, SECTOR) && !unused(data) && memcmp(data, MAGIC, strlen(MAGIC)) &&
				memcmp(data, SWITCH_MARK, strlen(SWITCH_MARK)))
			problem("The partition exkernel is used by something else.");
	if (!disk_get(SAVED_AT, data, ENV_SIZE)) {
		box.saved = env_valid(data) && env_boot(data) == BOOT_ANDROID;
		if (!box.saved && !unused(data))
			problem("The partition exkernel is used by something else.");
	}
	*kernel->installed = *recovery->installed = 0;
	if (!disk_get(RECOVERY_AT, data, SECTOR))
		recovery_version(recovery->installed, data);
	if (!disk_get(KERNEL_AT, data, 32768))
		kernel_version(kernel->installed, data);
	/* the loader sets it by itself on the other receivers */
	box.off = OWN_COPY && box.boot == BOOT_MENU && disk_differs(SWITCH_AT, data, SECTOR, NULL, NULL, 0, 0);
	kernel->same = kernel->image && !disk_differs(KERNEL_AT, kernel->image, kernel->size, NULL, NULL, 0, 0);
	recovery->same = recovery->image && !disk_differs(RECOVERY_AT, recovery->image, recovery->size, NULL, NULL, 0, 0);
	note("Receiver: starts %s%s%s, Android settings %s, kernel \"%s\"%s, recovery \"%s\"%s\n", names[box.boot],
		box.off ? " (switched off)" : "", box.slots ? ", slots in the eMMC" : "", box.saved ? "saved" : "not saved", kernel->installed, kernel->same ? " (same)" : "", recovery->installed,
		recovery->same ? " (same)" : "");
}

/* The start settings as they are, for a file on the stick. */
int box_environment(void *data, size_t size)
{
	return disk_open() || disk_get(ENV_AT, data, size);
}

/* Numbers separated by dots, like strcmp(). */
int version_compare(const char *a, const char *b)
{
	while (*a || *b) {
		char *end_a, *end_b;
		long one = strtol(a, &end_a, 10), two = strtol(b, &end_b, 10);
		if (one != two || end_a == a || end_b == b)
			return one != two ? (one > two) - (one < two) : strcmp(a, b);
		a = end_a + (*end_a == '.');
		b = end_b + (*end_b == '.');
	}
	return 0;
}

int newer_installed(const struct part *part)
{
	return *part->installed >= '0' && *part->installed <= '9' && version_compare(part->installed, part->offered) > 0;
}

/* The actions */

static int part_wanted(const struct part *part, int again)
{
	return again || (!part->same && !newer_installed(part));
}

#ifdef DRY_RUN
/* The same time and texts, nothing else. */
static int write_part(long long at, const struct part *part, const char *text, int from, int to,
		void (*progress)(const char *, int))
{
	note("Test: would write %u bytes at %#llx\n", part->size, at);
	for (int i = 0; i <= 20; i++) {
		progress(text, from + (to - from) * i / 20);
		usleep(150000);
	}
	return 0;
}

int box_install(int again, void (*progress)(const char *text, int percent))
{
	static uint8_t wanted[ENV_SIZE + 1];
	int sectors[2] = {0, 0}, count = 0;
	const struct part *kernel = &box.parts[PART_KERNEL], *recovery = &box.parts[PART_RECOVERY];
	if (*box.problem)
		return fail("%s", box.problem);
	if (part_wanted(kernel, again))
		write_part(KERNEL_AT, kernel, "Kernel with menu", 0, 48, progress);
	if (part_wanted(recovery, again))
		write_part(RECOVERY_AT, recovery, "Recovery", 48, 97, progress);
	memcpy(wanted, env, ENV_SIZE);
	if (box.boot != BOOT_MENU)
		count = env_prepare(wanted, sectors);
	if (count < 0 || !env_valid(wanted) || env_first(wanted, wanted, BOOT_MENU) || env_boot(wanted) != BOOT_MENU)
		return fail("start settings: no place for the menu");
	note("Test: start settings would change in %d sectors (%d, %d)\n", count + (box.boot != BOOT_MENU), sectors[0], sectors[1]);
	progress("Start settings", 100);
	return 0;
}

int box_android(void)
{
	static uint8_t wanted[ENV_SIZE + 1];
	memcpy(wanted, env, ENV_SIZE);
	if (box.slots && !*box.problem && env_factory_table(wanted) >= 0)
		return fail("start settings: the partitions of Android do not fit");
	if (*box.problem || env_first(wanted, wanted, BOOT_ANDROID) || env_boot(wanted) != BOOT_ANDROID)
		return fail("start settings: Android does not fit");
	note("Test: Android would start again\n");
	return 0;
}
#else
/* The first sector says that the part is not complete until all the others are read back. */
static int write_part(long long at, const struct part *part, const char *text, int from, int to,
		void (*progress)(const char *, int))
{
	int middle = from + (to - from) * 7 / 10;
	if (sector_set(at, INCOMPLETE))
		return 1;
	for (int attempt = 0; attempt < 3; attempt++) {
		int bad = 0;
		for (size_t done = SECTOR; !bad && done < part->size;) {
			size_t size = BLOCK - done % BLOCK;
			if (size > part->size - done)
				size = part->size - done;
			bad = disk_put(at + (long long)done, part->image + done, size);
			done += size;
			progress(text, from + (int)((middle - from) * (long long)done / part->size));
		}
		if (!bad && !disk_differs(at + SECTOR, part->image + SECTOR, part->size - SECTOR, progress, text, middle, to))
			return disk_set(at, part->image, SECTOR);
		note("%s: attempt %d failed\n", text, attempt + 1);
	}
	return fail("%s: the internal memory does not keep what is written", text);
}

int box_install(int again, void (*progress)(const char *text, int percent))
{
	static uint8_t first[SECTOR];
	const struct part *kernel = &box.parts[PART_KERNEL], *recovery = &box.parts[PART_RECOVERY];
	if (*box.problem)
		return fail("%s", box.problem);
	/* this command has no way out when its kernel is not complete */
	if (box.boot == BOOT_SIMPLE && part_wanted(kernel, again) && env_switch(BOOT_ANDROID))
		return 1;
	if (env_save())
		return 1;
	if (part_wanted(kernel, again)) {
		/* The loader puts the switch over the first sector, so it has to go first. The own copy stays off until the
		 * init of the new kernel has run once. */
		if ((OWN_COPY || box.boot == BOOT_MENU) && sector_set(SWITCH_AT, SWITCH_OFF))
			return 1;
		if (OWN_COPY && sector_set(COPY_AT, SWITCH_OFF))
			return 1;
		if (write_part(KERNEL_AT, kernel, "Kernel with menu", 0, 48, progress))
			return 1;
		note("Kernel %s written\n", kernel->offered);
	}
	if (part_wanted(recovery, again)) {
		if (write_part(RECOVERY_AT, recovery, "Recovery", 48, 97, progress))
			return 1;
		note("Recovery %s written\n", recovery->offered);
	}
	progress("Start settings", 98);
	if (disk_get(KERNEL_AT, first, SECTOR) || disk_set(SWITCH_AT, first, SECTOR))
		return 1;
	if (box.boot != BOOT_MENU && env_switch(BOOT_MENU))
		return 1;
	box_read();
	if (*box.problem || box.boot != BOOT_MENU || box.off || part_wanted(kernel, 0) || part_wanted(recovery, 0))
		return fail("The check after the installation failed.");
	progress("Start settings", 100);
	return 0;
}

int box_android(void)
{
	static uint8_t wanted[ENV_SIZE + 1];
	int sector;
	if (*box.problem)
		return fail("%s", box.problem);
	/* First, so that Android never starts without a menu and with less room than it can have. */
	if (box.slots) {
		memcpy(wanted, env, ENV_SIZE);
		sector = -env_factory_table(wanted);
		if (sector <= 0)
			return fail("start settings: the partitions of Android do not fit");
		if (env_write(wanted, sector))
			return 1;
		box.slots = 0;
	}
	if (box.boot != BOOT_ANDROID && env_switch(BOOT_ANDROID))
		return 1;
	box_read();
	return *box.problem || box.boot != BOOT_ANDROID || box.slots ? fail("The check after the change failed.") : 0;
}
#endif

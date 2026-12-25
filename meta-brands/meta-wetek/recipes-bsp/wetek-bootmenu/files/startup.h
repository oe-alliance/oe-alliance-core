/* SPDX-License-Identifier: GPL-3.0-only */
/*
 * Boot targets of the WeTek boot menu: the STARTUP_N records of the eMMC
 * and the SD card, the recovery and Android. Taken from
 * oe-alliance/gtx-bootmenu (startup.h), the slots are those of meta-wetek
 * (docs/RECOVERY.md).
 */
enum {
	MAX_SLOTS = 32, RECOVERY = 33, ANDROID = 34,
	/* 32 slots of the SD card, 32 of the eMMC, recovery, Android */
	MAX_ENTRIES = 2 * MAX_SLOTS + 2, FILE_LIMIT = 4096, NAMES_LIMIT = 16384,
	TAUGHT_KEYS = 6
};
/* U-Boot mmc devices */
enum { MEDIUM_SD = 0, MEDIUM_EMMC = 1 };
struct slot {
	int id, medium;
	char title[128], root[64];
};
struct inventory {
	struct slot slots[MAX_ENTRIES];
	unsigned int count, active_size, matches, preferred;
	unsigned long fb;
	unsigned int width, height, bpp;
	/* NEC frames of a taught remote: up, down, left, right, OK, exit; 0 = none */
	unsigned int keys[TAUGHT_KEYS];
};

static int equal(const char *a, const char *b)
{
	while (*a && *a == *b) { a++; b++; }
	return *a == *b;
}

static char *append(char *dest, const char *text)
{
	while (*text) *dest++ = *text++;
	*dest = 0;
	return dest;
}

static unsigned int number(const char *s, unsigned int base)
{
	unsigned int n = 0;
	/* U-Boot hands ${filesize} over without, a script value may have 0x */
	if (base == 16 && s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) s += 2;
	if (!*s) return 0;
	for (; *s; s++) {
		unsigned int d;
		if (*s >= '0' && *s <= '9') d = *s - '0';
		else if (*s >= 'a' && *s <= 'f') d = *s - 'a' + 10;
		else if (*s >= 'A' && *s <= 'F') d = *s - 'A' + 10;
		else return 0;
		if (d >= base || n > (NAMES_LIMIT + 1 - d) / base) return 0;
		n = n * base + d;
	}
	return n;
}

/* A memory address as U-Boot prints it, with or without 0x */
static unsigned long address(const char *s)
{
	unsigned long n = 0;
	if (s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) s += 2;
	if (!*s) return 0;
	for (int i = 0; *s; s++, i++) {
		unsigned int d;
		if (*s >= '0' && *s <= '9') d = *s - '0';
		else if (*s >= 'a' && *s <= 'f') d = *s - 'a' + 10;
		else if (*s >= 'A' && *s <= 'F') d = *s - 'A' + 10;
		else return 0;
		if (i >= 10) return 0;
		n = n * 16 + d;
	}
	return n;
}

static int same_file(const char *a, const char *b, unsigned int n)
{
	for (unsigned int i = 0; i < n; i++)
		if (a[i] != b[i]) return 0;
	return 1;
}

/* text starts with prefix, ASCII letters compared without case */
static int same_name_prefix(const char *text, const char *prefix)
{
	for (; *prefix; text++, prefix++) {
		char a = *text, b = *prefix;
		if (a >= 'a' && a <= 'z') a = (char)(a - 'a' + 'A');
		if (b >= 'a' && b <= 'z') b = (char)(b - 'a' + 'A');
		if (!a || a != b) return 0;
	}
	return 1;
}

static int separator(char c)
{
	return c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '\'' || c == '"';
}

static int blank(char c)
{
	return c == ' ' || c == '\t' || c == '\r' || c == '\n';
}

static int same_record(const char *a, unsigned int na, const char *b, unsigned int nb)
{
	unsigned int i = 0, j = 0;
	while (i < na && blank(a[i])) i++;
	while (j < nb && blank(b[j])) j++;
	if (i == na || j == nb) return 0;
	for (;;) {
		while (i < na && j < nb && !blank(a[i]) && !blank(b[j])) {
			if (!a[i] || a[i++] != b[j++]) return 0;
		}
		if ((i < na && !blank(a[i])) || (j < nb && !blank(b[j]))) return 0;
		while (i < na && blank(a[i])) i++;
		while (j < nb && blank(b[j])) j++;
		if (i == na || j == nb) return i == na && j == nb;
	}
}

/* Bound the values copied out of a STARTUP file. Never run its contents. */
static int field(const char *data, unsigned int size, const char *name, char *out, unsigned int capacity)
{
	int found = 0;
	for (unsigned int i = 0; i < size;) {
		while (i < size && separator(data[i])) i++;
		unsigned int first = i, key = 0;
		while (i < size && !separator(data[i])) {
			if (!data[i]) return 0;
			i++;
		}
		while (name[key] && first + key < i && name[key] == data[first + key]) key++;
		if (name[key]) continue;
		unsigned int length = i - first - key;
		if (found || !length || length >= capacity) return 0;
		for (unsigned int j = 0; j < length; j++) out[j] = data[first + key + j];
		out[length] = 0;
		found = 1;
	}
	return found;
}

/* root= of a slot: the data partition by UUID or as p3 of the SD card or the eMMC */
static int valid_root(const char *root)
{
	if (same_file(root, "/dev/mmcblk", 11))
		return (root[11] == '0' || root[11] == '1') && root[12] == 'p' && root[13] == '3' && !root[14];
	if (!same_file(root, "UUID=", 5)) return 0;
	const char *uuid = root + 5;
	unsigned int i;
	for (i = 0; uuid[i]; i++)
		if (!((uuid[i] >= '0' && uuid[i] <= '9') || (uuid[i] >= 'a' && uuid[i] <= 'f') ||
		      (uuid[i] >= 'A' && uuid[i] <= 'F') || uuid[i] == '-')) return 0;
	return i == 36;
}

static const char *medium_name(int medium)
{
	return medium == MEDIUM_EMMC ? " (eMMC)" : " (SD card)";
}

static int add_slot(struct inventory *inv, const char *id, const char *active, const char *data,
		    unsigned int size, int medium)
{
	int n = equal(id, "R") ? RECOVERY : equal(id, "A") ? ANDROID : (int)number(id, 10);
	if (!n || (n > MAX_SLOTS && n != RECOVERY && n != ANDROID)) return 0;
	if (medium != MEDIUM_SD && medium != MEDIUM_EMMC) return 0;
	if (inv->count >= MAX_ENTRIES || size > FILE_LIMIT) return 0;
	struct slot *slot = &inv->slots[inv->count];
	if (n <= MAX_SLOTS) {
		char dir[24], expected[24];
		append(append(expected, "linuxrootfs"), id);
		if (!field(data, size, "root=", slot->root, sizeof(slot->root)) || !valid_root(slot->root)) return 0;
		if (!field(data, size, "rootsubdir=", dir, sizeof(dir)) || !equal(dir, expected)) return 0;
		append(append(append(slot->title, "Enigma2 - Slot "), id), medium_name(medium));
	} else {
		append(append(slot->title, n == RECOVERY ? "Recovery" : "Android"), medium_name(medium));
		slot->root[0] = 0;
	}
	slot->id = n;
	slot->medium = medium;
	if (size && inv->active_size && inv->active_size <= FILE_LIMIT &&
	    same_record(data, size, active, inv->active_size)) {
		inv->matches++;
		inv->preferred = inv->count;
	}
	inv->count++;
	return 1;
}

/* bootconfig.txt as on the Dreambox and the GT: section headings are the
 * display names, cmd= names the root and the subdirectory of the slot.
 * Written by wetek-multiboot and the recovery. Never execute text from it. */
static int set_names(struct inventory *inv, const char *data, unsigned int size)
{
	char title[100];
	unsigned int length = 0;
	if (!size || size > NAMES_LIMIT) return 0;
	for (unsigned int offset = 0; offset < size;) {
		unsigned int end = offset;
		while (end < size && data[end] != '\n') end++;
		unsigned int count = end - offset;
		const char *line = data + offset;
		if (count && line[count - 1] == '\r') count--;
		if (count >= 2 && line[0] == '[' && line[count - 1] == ']') {
			length = count - 2;
			if (!length || length >= sizeof(title)) length = 0;
			for (unsigned int i = 0; i < length; i++) {
				if ((unsigned char)line[i + 1] < 32 || line[i + 1] == '[' || line[i + 1] == ']') { length = 0; break; }
				title[i] = line[i + 1];
			}
			title[length] = 0;
		} else if (length && count > 4 && same_file(line, "cmd=", 4)) {
			char root[64], dir[24];
			if (field(line + 4, count - 4, "root=", root, sizeof(root)) &&
			    field(line + 4, count - 4, "rootsubdir=", dir, sizeof(dir))) {
				for (unsigned int i = 0; i < inv->count; i++) {
					struct slot *slot = &inv->slots[i];
					if (slot->id <= MAX_SLOTS && equal(root, slot->root) &&
					    same_file(dir, "linuxrootfs", 11) && number(dir + 11, 10) == (unsigned int)slot->id) {
						char id[3];
						id[0] = (char)('0' + slot->id / 10); id[1] = (char)('0' + slot->id % 10); id[2] = 0;
						append(append(append(append(slot->title, title), " - Slot "), id + (slot->id < 10)),
						       medium_name(slot->medium));
					}
				}
			}
			length = 0;
		}
		offset = end + 1;
	}
	return 1;
}

enum { COUNTDOWN_SECONDS = 5, IDLE_SECONDS = 3 };
struct countdown { u64 second, resume, deadline; int enabled; };

static void start_timer(struct countdown *t, u64 now, u64 second, int enabled)
{
	t->second = second;
	t->enabled = enabled;
	t->resume = now;
	t->deadline = now + COUNTDOWN_SECONDS * second;
}

static void navigate_timer(struct countdown *t, u64 now)
{
	t->resume = now + IDLE_SECONDS * t->second;
	t->deadline = t->resume + COUNTDOWN_SECONDS * t->second;
}

/* -1 shows OK while waiting for input. Zero hands off the highlighted target. */
static int seconds_left(const struct countdown *t, u64 now)
{
	if (!t->enabled || now < t->resume) return -1;
	if (now >= t->deadline) return 0;
	return 1 + (int)((t->deadline - now - 1) / t->second);
}

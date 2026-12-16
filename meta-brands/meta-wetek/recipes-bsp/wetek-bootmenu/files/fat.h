/* SPDX-License-Identifier: GPL-3.0-only */
/*
 * FAT12/FAT16 reader for p1 (WETEKBOOT) of an Enigma2 eMMC installation.
 * The GXBB boot ROM checks the whole of sector 0 of the eMMC, so the eMMC
 * has no partition table and U-Boot cannot find p1. The boot script reads
 * all of p1 raw into memory ("mmc read") and "go ... --fat" looks up the
 * boot files there, so the menu always sees what Enigma2 wrote to p1.
 *
 * Read only. Every value taken from the image is bounds checked: a damaged
 * or foreign file system gives no boot data, never a read outside the image.
 * Only the root directory is searched, long file names in ASCII.
 *
 * The files are copied, NUL padded, into the boot data block the boot
 * scripts read (docs/RECOVERY.md):
 *   0x0000 "WETEKBD1"
 *   0x0400 STARTUP         0x0800 STARTUP_ONCE      (up to 0x3e8 bytes)
 *   0x1000 settings.txt (up to 0xfa0)   0x2000 bootconfig.txt (up to 0x1f00)
 *   0x4000 + 0x400 * (N - 1) STARTUP_N, N = 1..MAX_SLOTS (up to 0x3e8)
 * A file larger than its place is left out.
 */
enum {
	BD_SIZE = 0x4000 + 0x400 * MAX_SLOTS,
	FAT_IMAGE_LIMIT = 32 << 20,
	LFN_LIMIT = 4 * 13
};

struct fat {
	const u8 *image;
	unsigned int cluster_bytes, clusters, fat12;
	unsigned long fat_offset, root_offset, root_bytes, data_offset;
};

static unsigned int fat_le16(const u8 *p)
{
	return p[0] | (unsigned int)p[1] << 8;
}

static unsigned int fat_le32(const u8 *p)
{
	return fat_le16(p) | (unsigned int)fat_le16(p + 2) << 16;
}

static int fat_open(struct fat *f, const u8 *image, unsigned long size)
{
	const u8 *b = image;
	if (size < 512 || size > FAT_IMAGE_LIMIT || b[510] != 0x55 || b[511] != 0xaa)
		return 0;
	unsigned int per_cluster = b[13], reserved = fat_le16(b + 14), fats = b[16];
	unsigned int entries = fat_le16(b + 17), fat_sectors = fat_le16(b + 22);
	unsigned long total = fat_le16(b + 19) ? fat_le16(b + 19) : fat_le32(b + 32);
	if (fat_le16(b + 11) != 512 || !per_cluster || (per_cluster & (per_cluster - 1)) || !reserved ||
	    (fats != 1 && fats != 2) || !entries || (entries & 15) || !fat_sectors || total > size / 512)
		return 0;
	/* mkfs.vfat -n WETEKBOOT in the recovery: the extended boot record label */
	if (b[38] != 0x29 || !same_file((const char *)b + 43, "WETEKBOOT  ", 11))
		return 0;
	unsigned long root = reserved + (unsigned long)fats * fat_sectors;
	unsigned long data = root + entries / 16;
	if (data >= total)
		return 0;
	unsigned long clusters = (total - data) / per_cluster;
	if (!clusters || clusters > 65524)
		return 0;
	f->fat12 = clusters < 4085;
	/* the table has to hold an entry for every cluster */
	if ((unsigned long)fat_sectors * 512 < (f->fat12 ? (clusters + 2) * 3 / 2 + 2 : (clusters + 2) * 2))
		return 0;
	f->image = image;
	f->cluster_bytes = per_cluster * 512;
	f->clusters = (unsigned int)clusters;
	f->fat_offset = (unsigned long)reserved * 512;
	f->root_offset = root * 512;
	f->root_bytes = (unsigned long)entries * 32;
	f->data_offset = data * 512;
	return 1;
}

static unsigned int fat_next(const struct fat *f, unsigned int cluster)
{
	const u8 *table = f->image + f->fat_offset;
	if (f->fat12) {
		unsigned int value = fat_le16(table + cluster + cluster / 2);
		return (cluster & 1) ? value >> 4 : value & 0xfff;
	}
	return fat_le16(table + 2 * cluster);
}

/* The cluster chain of a file, at most as many steps as there are clusters */
static int fat_read(const struct fat *f, unsigned int cluster, unsigned int size, u8 *out)
{
	unsigned int done = 0, steps = 0;
	while (done < size) {
		if (cluster < 2 || cluster >= f->clusters + 2 || ++steps > f->clusters)
			return 0;
		const u8 *p = f->image + f->data_offset + (unsigned long)(cluster - 2) * f->cluster_bytes;
		unsigned int n = size - done < f->cluster_bytes ? size - done : f->cluster_bytes;
		for (unsigned int i = 0; i < n; i++)
			out[done + i] = p[i];
		done += n;
		if (done < size)
			cluster = fat_next(f, cluster);
	}
	return 1;
}

static char lower(char c)
{
	return c >= 'A' && c <= 'Z' ? (char)(c - 'A' + 'a') : c;
}

/* FAT names compare without case, as U-Boot's fatload does */
static int same_name(const char *a, const char *b)
{
	while (*a && lower(*a) == lower(*b)) { a++; b++; }
	return lower(*a) == lower(*b);
}

/* Place of a boot file in the boot data block; the bit marks it as found */
static int boot_file(const char *name, unsigned int *offset, unsigned int *limit, unsigned int *bit)
{
	static const char *const fixed[] = { "STARTUP", "STARTUP_ONCE", "settings.txt", "bootconfig.txt" };
	static const unsigned int offsets[] = { 0x400, 0x800, 0x1000, 0x2000 };
	static const unsigned int limits[] = { 0x3e8, 0x3e8, 0xfa0, 0x1f00 };
	for (unsigned int i = 0; i < 4; i++) {
		if (same_name(name, fixed[i])) {
			*offset = offsets[i];
			*limit = limits[i];
			*bit = i;
			return 1;
		}
	}
	if (!same_name_prefix(name, "STARTUP_") || name[8] < '1' || name[8] > '9')
		return 0;
	unsigned int n = number(name + 8, 10);
	if (!n || n > MAX_SLOTS)
		return 0;
	*offset = 0x4000 + 0x400 * (n - 1);
	*limit = 0x3e8;
	*bit = 3 + n;
	return 1;
}

static u8 short_checksum(const u8 *entry)
{
	u8 sum = 0;
	for (int i = 0; i < 11; i++)
		sum = (u8)(((sum & 1) << 7) + (sum >> 1) + entry[i]);
	return sum;
}

static void short_name(const u8 *entry, char *out)
{
	int n = 0;
	for (int i = 0; i < 8 && entry[i] != ' '; i++)
		out[n++] = (char)(i == 0 && entry[0] == 0x05 ? 0xe5 : entry[i]);
	if (entry[8] != ' ') {
		out[n++] = '.';
		for (int i = 8; i < 11 && entry[i] != ' '; i++)
			out[n++] = (char)entry[i];
	}
	out[n] = 0;
}

/* Fills the boot data block from the image of p1; 0 without a usable WETEKBOOT */
static int fat_boot_data(const u8 *image, unsigned long size, u8 *block, unsigned int *found)
{
	static const u8 lfn_offsets[13] = { 1, 3, 5, 7, 9, 14, 16, 18, 20, 22, 24, 28, 30 };
	struct fat f;
	char lfn[LFN_LIMIT + 1], name[LFN_LIMIT + 1];
	unsigned int lfn_next = 0, lfn_sum = 0, lfn_ok = 0;
	u64 seen = 0;
	for (unsigned int i = 0; i < BD_SIZE; i++)
		block[i] = 0;
	*found = 0;
	if (!fat_open(&f, image, size))
		return 0;
	for (unsigned long e = 0; e < f.root_bytes; e += 32) {
		const u8 *d = image + f.root_offset + e;
		if (d[0] == 0)
			break;
		if (d[0] == 0xe5) {
			lfn_ok = 0;
			continue;
		}
		if ((d[11] & 0x3f) == 0x0f) {
			/* long name pieces come last first, 13 UCS-2 characters each */
			unsigned int ord = d[0] & 0x3f;
			if (d[0] & 0x40) {
				lfn_ok = ord && ord * 13 <= LFN_LIMIT;
				lfn_next = ord;
				lfn_sum = d[13];
				for (unsigned int i = 0; i <= LFN_LIMIT; i++)
					lfn[i] = 0;
			}
			if (!lfn_ok || ord != lfn_next || d[13] != lfn_sum) {
				lfn_ok = 0;
				continue;
			}
			for (unsigned int k = 0; k < 13; k++) {
				unsigned int c = fat_le16(d + lfn_offsets[k]);
				if (c == 0 || c == 0xffff)
					c = 0;
				else if (c >= 0x80)
					lfn_ok = 0;
				lfn[(ord - 1) * 13 + k] = (char)c;
			}
			lfn_next--;
			continue;
		}
		if (lfn_ok && !lfn_next && short_checksum(d) == lfn_sum) {
			for (unsigned int i = 0; i <= LFN_LIMIT; i++)
				name[i] = lfn[i];
		} else {
			short_name(d, name);
		}
		lfn_ok = 0;
		/* no volume label, no directory */
		if (d[11] & 0x18)
			continue;
		unsigned int offset, limit, bit, length = fat_le32(d + 28);
		if (!boot_file(name, &offset, &limit, &bit) || (seen >> bit & 1))
			continue;
		seen |= (u64)1 << bit;
		if (length > limit)
			continue;
		if (!fat_read(&f, fat_le16(d + 26), length, block + offset)) {
			for (unsigned int i = 0; i < length; i++)
				block[offset + i] = 0;
			continue;
		}
		(*found)++;
	}
	append((char *)block, "WETEKBD1");
	return 1;
}

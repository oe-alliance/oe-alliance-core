/* SPDX-License-Identifier: GPL-3.0-or-later */
/* What the setup package reads from and writes to the eMMC of the receiver. */
#ifndef SETUP_DISK_H
#define SETUP_DISK_H
#include <stddef.h>
#include <stdint.h>

enum boot { BOOT_UNKNOWN, BOOT_ANDROID, BOOT_SIMPLE, BOOT_MENU };	/* what bootcmd starts, SIMPLE: only our kernel */
enum { PART_KERNEL, PART_RECOVERY, PARTS };

struct part {
	uint8_t *image;		/* of the package */
	uint32_t size;
	char offered[24];
	char installed[24];	/* "" for none */
	int same;		/* installed and offered are the same, every byte */
};

struct box {
	char problem[256];	/* why nothing may be written, else "" */
	enum boot boot;
	int off;		/* the menu is there, but the switch for it is not set: Android starts */
	int saved;		/* the start settings of Android are in the eMMC */
	int slots;		/* the recovery made room for Enigma2 in the eMMC, Android has less for its data */
	struct part parts[PARTS];
};
extern struct box box;
extern char box_error[200];	/* of the last call that failed */

/* All return 0 if it worked. */
int order_clear(void);
int package_open(const char *path);
void box_read(void);
int box_environment(void *data, size_t size);
int box_install(int again, void (*progress)(const char *text, int percent));
int box_android(void);
int version_compare(const char *a, const char *b);
int newer_installed(const struct part *part);

void note(const char *format, ...) __attribute__((format(printf, 1, 2)));
#endif

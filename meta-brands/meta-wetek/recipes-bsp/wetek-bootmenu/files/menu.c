/* SPDX-License-Identifier: GPL-3.0-only */
/*
 * Boot menu of the WeTek Play2 and Hub (GXBB): a standalone application for "go" of
 * the WeTek U-Boot 2015.01. The infrared remote selects an Enigma2 slot, the
 * recovery or the other medium, with a countdown on the default slot.
 * Taken from oe-alliance/gtx-bootmenu (GT Combo), the drawing and the font
 * are those of oe-alliance/dreambox-bootmenu. Called by the boot script
 * (boot.cmd.in):
 *
 *   go 3000000 --init <STARTUP size> <fb_addr> <fb_width> <fb_height> <display_bpp>
 *   go 3000000 --keys <frame,frame,...>                 remote taught in the recovery
 *   go 3000000 --add <N|R|A> <file size> <mmc device>   record at 0x3202000
 *   go 3000000 --names <file size>                      bootconfig.txt at 0x3202000
 *   go 3000000 --menu
 *   go 3000000 --fat <p1 address> <p1 sectors>         eMMC p1 read raw (fat.h)
 *
 * As on the GT, the slots of both media are listed: the eMMC (mmc 1) and the
 * SD card (mmc 0). The choice is left as "wetekselected=<N|R|A>" and
 * "wetekmedium=<0|1>" at 0x3101000 for "env import -t". Any failure returns
 * 1 and the script boots the default.
 */
typedef unsigned char u8;
typedef unsigned short u16;
typedef short s16;
typedef unsigned int u32;
typedef unsigned long long u64;

struct screen {
	volatile u16 *fb;
	int width, height, stride;
};

static u64 ticks(void)
{
	u64 value;
	asm volatile("isb; mrs %0, cntpct_el0" : "=r"(value));
	return value;
}

static u64 tick_rate(void)
{
	u64 value;
	asm volatile("mrs %0, cntfrq_el0" : "=r"(value));
	return value;
}

/* OE-Alliance dreambox-bootmenu graphics, RGB565 cache handling and Roboto glyphs. */
#include "gfx.h"
#include "startup.h"
#include "fat.h"
#include "wheel.h"

#define MMIO32(address) (*(volatile u32 *)(unsigned long)(address))
/* GXBB always-on bus: IR decoder, pin mux of the AO bank, AO UART */
#define IR_REG(offset) MMIO32(0xc8100580UL + (offset))
#define AO_PINMUX MMIO32(0xc8100014UL)
#define UART_REG(offset) MMIO32(0xc81004c0UL + (offset))
#define RESULT MMIO32(0x03100000UL)
#define BOOT_ENV ((char *)0x03101000UL)
#define INVENTORY ((struct inventory *)0x03110000UL)
#define ACTIVE_FILE ((const char *)0x03200000UL)
#define SLOT_FILE ((const char *)0x03202000UL)
/* boot data of the eMMC, read by the boot scripts (fat.h) */
#define BOOT_DATA ((u8 *)0x22000000UL)

static void serial(const char *s)
{
	while (*s) {
		while (UART_REG(0x0c) & (1u << 21))
			;
		UART_REG(0) = (u8)*s++;
	}
}

static void serial_hex(u32 value)
{
	char text[11] = "0x";
	for (int i = 0; i < 8; i++)
		text[2 + i] = "0123456789abcdef"[(value >> (28 - 4 * i)) & 15];
	text[10] = 0;
	serial(text);
}

static void enable_ir(void)
{
	/* GPIOAO_7 as remote_input_ao (AO pin mux bit 0), the NEC windows of
	 * the GT, both decoders run from the 24 MHz crystal. */
	AO_PINMUX |= 1u;
	IR_REG(0x1c) = 0;
	IR_REG(0x00) = (500u << 16) | 400;
	IR_REG(0x04) = (300u << 16) | 202;
	IR_REG(0x08) = (150u << 16) | 80;
	IR_REG(0x0c) = (72u << 16) | 40;
	IR_REG(0x10) = (7u << 28) | (0xfa0u << 12) | 0x13;
	IR_REG(0x18) = (134u << 20) | (90u << 10);
	IR_REG(0x20) = 0;
	IR_REG(0x1c) = 0x9f00;
	(void)IR_REG(0x14);
}

/*
 * The U-Boot logo canvas holds two 1080p pictures (canvas 3840 bytes x 2160
 * lines). "bmp scale" scales the logo into the lower one and shows that, so
 * the drawn lines are copied there as well: the menu shows on whichever
 * picture the OSD scans.
 */
static void show(struct screen *s, int y, int h)
{
	struct screen lower = *s;
	if (y < 0) { h += y; y = 0; }
	if (y + h > s->height) h = s->height - y;
	if (h <= 0) return;
	lower.fb = s->fb + (long)s->height * s->stride;
	volatile u64 *d = (volatile u64 *)(lower.fb + (long)y * s->stride);
	const volatile u64 *p = (const volatile u64 *)(s->fb + (long)y * s->stride);
	long n = (long)h * s->stride / 4;
	for (long i = 0; i < n; i++)
		d[i] = p[i];
	flush(s, y, h);
	flush(&lower, y, h);
}

enum key { NONE, PREVIOUS, NEXT, CONFIRM, BACK };

/* WeTek Play2 remote (rc-wetek-play2): NEC with the address bytes 5e 5f,
 * WeTek Hub remote (rc-wetek-hub): NEC with the address 77 */
static enum key decode(u32 frame)
{
	static const u8 taught[TAUGHT_KEYS] = { PREVIOUS, NEXT, PREVIOUS, NEXT, CONFIRM, BACK };
	unsigned int cmd = (frame >> 16) & 255;
	for (int i = 0; frame && i < TAUGHT_KEYS; i++)
		if (INVENTORY->keys[i] == frame)
			return (enum key)taught[i];
	if ((cmd ^ (frame >> 24)) != 255)
		return NONE;
	if ((frame & 0xffff) == 0x8877) {
		switch (cmd) {
		case 0xf4: case 0xf6: return PREVIOUS;	/* up, left */
		case 0xf5: case 0xf7: return NEXT;	/* down, right */
		case 0xf8: return CONFIRM;		/* OK */
		case 0xf9: return BACK;			/* back */
		default: return NONE;
		}
	}
	if ((frame & 0xffff) != 0x5f5e && (frame & 0xffff) != 0x5e5f)
		return NONE;
	switch (cmd) {
	case 0x50: case 0x4c: return PREVIOUS;	/* up, left */
	case 0x4b: case 0x4d: return NEXT;	/* down, right */
	case 0x47: return CONFIRM;		/* OK */
	case 0x71: case 0x61: return BACK;	/* back, exit */
	default: return NONE;
	}
}

/* Records read raw from the eMMC boot area are padded with NUL bytes: the
 * text ends at the first NUL or at the given size */
static unsigned int text_size(const char *data, unsigned int size)
{
	unsigned int length = 0;
	while (length < size && data[length]) length++;
	return length;
}

int menu_main(int argc, const char *const argv[]) __attribute__((section(".text.entry")));
int menu_main(int argc, const char *const argv[])
{
	struct inventory *inv = INVENTORY;
	if (argc == 4 && equal(argv[1], "--fat")) {
		/* p1 of the eMMC in memory: above the secure carve-outs
		 * (0x5000000..0x7300000) and the kernel, below the boot data */
		unsigned long image = address(argv[2]), size = address(argv[3]) * 512;
		unsigned int found;
		if (image < 0x0a000000UL || size > FAT_IMAGE_LIMIT || image + size > (unsigned long)BOOT_DATA ||
		    !fat_boot_data((const u8 *)image, size, BOOT_DATA, &found)) {
			serial("WETEK_FAT_NONE\r\n");
			return 1;
		}
		serial("WETEK_FAT_FILES ");
		serial_hex(found);
		serial("\r\n");
		return 0;
	}
	if (argc == 3 && equal(argv[1], "--names"))
		return !set_names(inv, SLOT_FILE, text_size(SLOT_FILE, number(argv[2], 16)));
	if (argc == 7 && equal(argv[1], "--init")) {
		inv->count = inv->matches = inv->preferred = 0;
		inv->active_size = text_size(ACTIVE_FILE, number(argv[2], 16));
		inv->fb = address(argv[3]);
		inv->width = number(argv[4], 10);
		inv->height = number(argv[5], 10);
		inv->bpp = number(argv[6], 10);
		for (int i = 0; i < TAUGHT_KEYS; i++) inv->keys[i] = 0;
		return 0;
	}
	/* "eb14fa05,0,...": rckeys of settings.txt, hexadecimal */
	if (argc == 3 && equal(argv[1], "--keys")) {
		const char *s = argv[2];
		for (int i = 0; i < TAUGHT_KEYS && *s; i++) {
			char text[9];
			int n = 0;
			for (; *s && *s != ','; s++)
				if (n < 8) text[n++] = *s;
			text[n] = 0;
			inv->keys[i] = (unsigned int)address(text);
			if (*s) s++;
		}
		return 0;
	}
	if (argc == 5 && equal(argv[1], "--add"))
		return !add_slot(inv, argv[2], ACTIVE_FILE, SLOT_FILE, text_size(SLOT_FILE, number(argv[3], 16)), (int)number(argv[4], 10));
	if (!(argc == 2 && equal(argv[1], "--menu")))
		return 1;
	const char *labels[MAX_ENTRIES];
	int count = (int)inv->count;
	int timed = inv->matches == 1;
	int selected = timed ? (int)inv->preferred : 0;
	enum key held = NONE;
	u64 last = 0, repeat_at = 0, frequency = tick_rate(), ms = frequency / 1000;
	struct countdown timer;
	struct screen s = { (volatile u16 *)inv->fb, 1920, 1080, 1920 };
	RESULT = 0;
	if (count < 1 || count > MAX_ENTRIES || !ms)
		return 1;
	for (int i = 0; i < count; i++) labels[i] = inv->slots[i].title;
	/* The wheel is laid out for the 1080p RGB565 picture of the boot logo */
	if (!inv->fb || inv->width != 1920 || inv->height != 1080 || inv->bpp != 16) {
		serial("WETEK_MENU_NO_SCREEN\r\n");
		return 1;
	}
	enable_ir();
	draw_wheel(&s, selected, count, labels, 1);
	int shown = timed ? COUNTDOWN_SECONDS : -1;
	draw_timer(&s, shown);
	show(&s, 0, s.height);
	start_timer(&timer, ticks(), frequency, timed);
	serial("WETEK_MENU_READY\r\n");
	serial("WETEK_DEFAULT "); serial(labels[selected]); serial(timed ? " (timer)\r\n" : " (manual)\r\n");
	for (;;) {
		if (!(UART_REG(0x0c) & (1u << 20)) && (UART_REG(4) & 255) == 3)
			return 1;
		u64 now = ticks();
		u32 status = IR_REG(0x18);
		if (!(status & 8)) {
			int left = seconds_left(&timer, now);
			if (left == 0) { serial("WETEK_TIMEOUT "); break; }
			if (left != shown) {
				draw_timer(&s, left);
				show(&s, 835, 88);
				shown = left;
			}
			continue;
		}
		u32 frame = IR_REG(0x14);
		enum key key;
		/* GXBB status: bit 3 frame ready, bit 1 new key, bit 0 repeat, bit 2
		 * error (measured 09.12.2026; the GT treats bit 1 as an error too) */
		if (status & 4)
			continue;
		if (status & 1) {
			if ((held != PREVIOUS && held != NEXT) || now - last > 240 * ms)
				continue;
			last = now;
			navigate_timer(&timer, now);
			if (now < repeat_at)
				continue;
			key = held;
			repeat_at = now + 120 * ms;
		} else {
			key = decode(frame);
			held = key;
			last = now;
			repeat_at = now + 450 * ms;
			if (key == NONE) {
				serial("WETEK_IR_FRAME ");
				serial_hex(frame);
				serial("\r\n");
			}
		}
		switch (key) {
		case PREVIOUS: selected = (selected + count - 1) % count; break;
		case NEXT: selected = (selected + 1) % count; break;
		case BACK: serial("WETEK_IR_EXIT\r\n"); return 1;
		case CONFIRM: serial("WETEK_IR_OK "); goto start;
		default: continue;
		}
		navigate_timer(&timer, now);
		draw_wheel(&s, selected, count, labels, 0);
		if (shown != -1) { draw_timer(&s, -1); show(&s, 835, 88); shown = -1; }
		show(&s, 328, 494);
		serial("WETEK_IR_SELECT ");
		serial(labels[selected]);
		serial("\r\n");
	}
start:
	serial(labels[selected]); serial("\r\n");
	RESULT = selected + 1;
	{
		const struct slot *slot = &inv->slots[selected];
		for (int i = 0; i < 128; i++) BOOT_ENV[i] = 0;
		char *p = append(BOOT_ENV, "wetekselected=");
		if (slot->id <= MAX_SLOTS)
			p = slot_number(p, slot->id);
		else
			p = append(p, slot->id == RECOVERY ? "R" : "A");
		append(append(p, slot->medium == MEDIUM_EMMC ? "\nwetekmedium=1" : "\nwetekmedium=0"), "\n");
	}
	return 0;
}

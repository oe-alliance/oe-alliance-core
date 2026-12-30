/* SPDX-License-Identifier: GPL-3.0-or-later */
/* See hisi-screen.h. */
#define _GNU_SOURCE
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "hisi-screen.h"
#include "lvgl.h"

#define LCD_DEVICE "/dev/dbox/lcd0"
#define LCD_WIDTH 160
#define LCD_HEIGHT 128

/* As much of OpenRecoveryManager as the front display needs. */
extern const unsigned char orm_font_ttf[];
extern const size_t orm_font_ttf_size;

uint32_t milliseconds(void)
{
	struct timespec now;
	clock_gettime(CLOCK_MONOTONIC, &now);
	return (uint32_t)(now.tv_sec * 1000 + now.tv_nsec / 1000000);
}

/* What happens when, for the start time of the menu. */
void note(const char *text)
{
	uint32_t now = milliseconds();
	fprintf(stderr, "bootmenu %u.%03u %s\n", (unsigned)(now / 1000), (unsigned)(now % 1000), text);
}

/* The TV */

struct screen_tv tv = {.display.fb = -1, .ui.fd = -1};

static unsigned tv_mode(const char *name)
{
	/* Enigma2 calls the 60 Hz modes "720p", "1080i", etc. */
	static const char *const short_names[][2] = {
		{"576i", "576i50"}, {"576p", "576p50"}, {"720p", "720p60"}, {"1080i", "1080i60"},
		{"1080p", "1080p60"}, {"2160p", "2160p60"},
	};
	unsigned mode;
	for (size_t i = 0; name && i < sizeof(short_names) / sizeof(*short_names); i++)
		if (!strcmp(name, short_names[i][0]))
			name = short_names[i][1];
	mode = name && *name ? reader_display_parse_mode(name) : HIDVB_MODE_UNSET;
	return mode != HIDVB_MODE_UNSET ? mode : reader_display_parse_mode("720p50");
}

/* Only the kernel driver answers this. The loader showed its logo with 1080p60 and the drivers took that over. */
static int tv_loader(void)
{
	char text[4096];
	FILE *file = fopen("/proc/msp/hdmi0", "r");
	if (!file)
		return 0;
	text[fread(text, 1, sizeof(text) - 1, file)] = 0;
	fclose(file);
	return strstr(text, "RunStatus      : OPEN START") && strstr(text, "HotPlug        : YES") &&
		strstr(text, "PhyOutputEnable: YES");
}

static void tv_output(const char *mode)
{
	int result;
	if (access("/dev/hi_hdmi", F_OK))
		return;
	result = reader_display_init(&tv.display, tv_mode(mode));
	tv.output = !result;
	if (result) {
		reader_display_close(&tv.display);
		tv.display.fb = -1;
	}
	note(tv.output ? "display on" : "display failed");
}

/* Every second. The driver does not start again by itself after the TV was off or on another input. */
void tv_poll(const char *mode)
{
	if (tv.loader && !tv_loader()) {
		tv.loader = 0;
		tv_output(mode);
		if (tv.output)
			reader_display_osd(&tv.display);
	}
	if (tv.output)
		reader_display_poll(&tv.display);
}

void tv_open(const char *mode)
{
	/* A new mode takes the TV some seconds, the countdown would be over then. */
	tv.loader = tv_loader();
	if (tv.loader)
		note("display of the loader");
	else
		tv_output(mode);
	/* ui.c draws on the default display, the first one after this */
	if (lv_is_initialized())
		lv_display_set_default(NULL);
	tv.screen = ui_open(&tv.ui);
	if (tv.output)
		reader_display_osd(&tv.display);
	note(tv.screen ? "screen open" : "no screen");
}

void tv_close(void)
{
	if (tv.screen)
		ui_close(&tv.ui);
	if (tv.output)
		reader_display_close(&tv.display);
}

/* The front display */

static struct {
	int fd;
	lv_display_t *display;
	lv_font_t *font;
	uint8_t *buffer;
	lv_obj_t *title, *time, *rows, *status;
	int rows_height;
} lcd = {.fd = -1};

/* 16 bits per pixel, big endian, blue in the upper bits */
static void lcd_flush(lv_display_t *display, const lv_area_t *area, uint8_t *pixels)
{
	static uint8_t frame[LCD_WIDTH * LCD_HEIGHT * 2];
	(void)area;
	for (size_t i = 0; i < LCD_WIDTH * LCD_HEIGHT; i++) {
		const uint8_t *pixel = pixels + i * 4;	/* blue, green, red */
		unsigned value = (pixel[0] >> 3) << 11 | (pixel[1] >> 2) << 5 | pixel[2] >> 3;
		frame[i * 2] = (uint8_t)(value >> 8);
		frame[i * 2 + 1] = (uint8_t)value;
	}
	(void)lseek(lcd.fd, 0, SEEK_SET);	/* a file in the test */
	if (write(lcd.fd, frame, sizeof(frame)) != (ssize_t)sizeof(frame))
		perror(LCD_DEVICE);
	lv_display_flush_ready(display);
}

static lv_obj_t *lcd_label(lv_obj_t *parent, int x, int y, int width, const char *text, uint32_t color)
{
	lv_obj_t *object = lv_label_create(parent);
	lv_obj_remove_style_all(object);
	lv_obj_set_style_text_font(object, lcd.font ? lcd.font : LV_FONT_DEFAULT, 0);
	lv_obj_set_style_text_color(object, lv_color_hex(color), 0);
	lv_label_set_long_mode(object, LV_LABEL_LONG_CLIP);
	lv_obj_set_pos(object, x, y);
	lv_obj_set_size(object, width, lcd.font ? lcd.font->line_height : 16);
	lv_label_set_text(object, text);
	return object;
}

static lv_obj_t *lcd_box(lv_obj_t *parent, int x, int y, int width, int height, uint32_t color, int visible)
{
	lv_obj_t *object = lv_obj_create(parent);
	lv_obj_remove_style_all(object);
	lv_obj_set_pos(object, x, y);
	lv_obj_set_size(object, width, height);
	lv_obj_set_style_bg_color(object, lv_color_hex(color), 0);
	lv_obj_set_style_bg_opa(object, visible ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
	return object;
}

void lcd_open(void)
{
	lv_obj_t *screen;
	lcd.fd = open(LCD_DEVICE, O_WRONLY | O_CLOEXEC);
	if (lcd.fd < 0) {
		perror(LCD_DEVICE);
		return;
	}
	if (!lv_is_initialized()) {	/* no screen for the TV */
		lv_init();
		lv_tick_set_cb(milliseconds);
	}
	lcd.buffer = malloc(LCD_WIDTH * LCD_HEIGHT * 4);
	lcd.display = lcd.buffer ? lv_display_create(LCD_WIDTH, LCD_HEIGHT) : NULL;
	if (!lcd.display) {
		close(lcd.fd);
		lcd.fd = -1;
		return;
	}
	lv_display_set_color_format(lcd.display, LV_COLOR_FORMAT_XRGB8888);
	lv_display_set_buffers(lcd.display, lcd.buffer, NULL, LCD_WIDTH * LCD_HEIGHT * 4, LV_DISPLAY_RENDER_MODE_FULL);
	lv_display_set_flush_cb(lcd.display, lcd_flush);
	lcd.font = lv_tiny_ttf_create_data_ex(orm_font_ttf, orm_font_ttf_size, 14, LV_FONT_KERNING_NORMAL, 64);
	screen = lv_display_get_screen_active(lcd.display);
	lv_obj_remove_style_all(screen);
	lv_obj_set_style_bg_color(screen, lv_color_hex(0x000000), 0);
	lv_obj_set_style_bg_opa(screen, LV_OPA_COVER, 0);
	lcd.title = lcd_label(screen, 4, 2, 120, "", 0xf2cc3d);
	lcd.time = lcd_label(screen, 124, 2, 32, "", 0xffffff);
	lv_obj_set_style_text_align(lcd.time, LV_TEXT_ALIGN_RIGHT, 0);
	lcd.rows = lcd_box(screen, 0, 21, LCD_WIDTH, LCD_HEIGHT - 21, 0, 0);
	lcd.rows_height = LCD_HEIGHT - 21;
	lcd.status = lcd_label(screen, 4, LCD_HEIGHT - 32, LCD_WIDTH - 8, "", 0x9fc5e8);
	lv_obj_set_height(lcd.status, 32);
	note("front display open");
}

static void lcd_header(const char *title, const char *corner)
{
	lv_label_set_text(lcd.title, title);
	lv_obj_set_width(lcd.title, *corner ? 120 : LCD_WIDTH - 8);
	lv_label_set_text(lcd.time, corner);
	lv_obj_clean(lcd.rows);
}

/* Two lines that stay below everything else, an empty text gives the place back. */
void lcd_status(const char *text)
{
	if (lcd.fd < 0)
		return;
	lcd.rows_height = LCD_HEIGHT - 21 - (*text ? 33 : 0);
	lv_obj_set_height(lcd.rows, lcd.rows_height);
	lv_label_set_text(lcd.status, text);
}

void lcd_list(const char *title, const char *corner, const char *const texts[], const char *marks, int count, int selected)
{
	int height, visible, first;
	if (lcd.fd < 0)
		return;
	lcd_header(title, corner);
	/* the text needs 17 pixels, a longer list moves */
	height = lcd.rows_height / (count > 5 ? count : 5);
	if (height < 17)
		height = 17;
	visible = lcd.rows_height / height;
	first = count > visible && selected >= visible / 2 ? selected - visible / 2 : 0;
	if (count > visible && first > count - visible)
		first = count - visible;
	for (int i = first; i < count && i < first + visible; i++) {
		lv_obj_t *row = lcd_box(lcd.rows, 0, (i - first) * height, LCD_WIDTH, height, 0x2b7fd9, i == selected);
		lcd_label(row, 4, height > 18, LCD_WIDTH - 6, texts[i], marks && marks[i] ? 0x808080 : 0xffffff);
	}
	lv_refr_now(lcd.display);
}

void lcd_message(const char *title, const char *body)
{
	lv_obj_t *text;
	if (lcd.fd < 0)
		return;
	lcd_header(title, "");
	text = lcd_label(lcd.rows, 4, 6, LCD_WIDTH - 8, body, 0xffffff);
	lv_label_set_long_mode(text, LV_LABEL_LONG_WRAP);
	lv_obj_set_height(text, lcd.rows_height - 7);
	lv_refr_now(lcd.display);
}

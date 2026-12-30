// SPDX-License-Identifier: GPL-2.0-or-later
/* Front panel, board, TS routing selectors and encoder settings. */
#ifndef HIDVB_BOARD_TEST
#include <linux/capability.h>
#include <linux/gpio.h>
#include <linux/kernel.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/proc_fs.h>
#include <linux/reboot.h>
#include <linux/seq_file.h>
#include <linux/timekeeping.h>
#include <linux/uaccess.h>
#endif
#include "board.h"
#include "board-abi.h"
#include "proc-board.h"
#include "stb.h"

enum control {
	COLOR_ON, COLOR_STANDBY, COLOR_SUSPEND, BRIGHTNESS, POWER_ON, POWER_STANDBY,
	POWER_SUSPEND, RTC, FP_VERSION, WAKEUP, WAS_WAKEUP, ANTENNA, INERT, T2MI,
	DVR_OFFSET, SERIAL, DRIVER_VERSION, LAST_LOG, OUTPUT_12V, WOL, CI_INPUT,
	ACODEC, ACODEC_CHOICES, APPLY, ASPECT, BITRATE, DECODER, FRAMERATE, HEIGHT,
	INTERLACED, VCODEC, VCODEC_CHOICES, WIDTH
};
struct control_file { const char *name; enum control id; };
static const struct control_file fp_files[] = {
#if HIDVB_BOARD_FD650
	{"ledpowercolor", COLOR_ON}, {"ledstandbycolor", COLOR_STANDBY},
	{"ledsuspendledcolor", COLOR_SUSPEND}, {"oled_brightness", BRIGHTNESS},
	{"power4x7on", POWER_ON}, {"power4x7standby", POWER_STANDBY},
	{"power4x7suspend", POWER_SUSPEND},
#endif
	{"rtc", RTC}, {"version", FP_VERSION},
	{"wakeup_time", WAKEUP}, {"was_timer_wakeup", WAS_WAKEUP}
};
static const struct control_file enc_files[] = {
	{"acodec", ACODEC}, {"acodec_choices", ACODEC_CHOICES}, {"apply", APPLY},
	{"aspectratio", ASPECT}, {"bitrate", BITRATE}, {"decoder", DECODER},
	{"framerate", FRAMERATE}, {"height", HEIGHT}, {"interlaced", INTERLACED},
	{"vcodec", VCODEC}, {"vcodec_choices", VCODEC_CHOICES}, {"width", WIDTH}
};
static DEFINE_MUTEX(board_lock);
static int colors[] = {1,3,2};
static bool panel_power[] = {true,true,false};
static unsigned int brightness = 127;
static bool antenna[2], antenna_claimed, ci_b[2], output_12v, wol, timer_wakeup;
static unsigned long wakeup;
static bool wakeup_notifier_registered, wakeup_synced;
static struct hidvb_board_serial serial;
static struct encoder {
	struct hidvb_encoder_config pending, applied;
} enc[2];

extern void keyled_fd650_display_redled(int enabled);
extern void keyled_fd650_display_greenled(int enabled);
extern void keyled_fd650_enable_ledc(void);
extern void keyled_fd650_disable_ledc(void);
extern void keyled_display_setLevel(int level);
/* Optional SDK provider. These functions serialize against the PMOC ioctl and
 * use its SoC/TEE-specific accessors; hi-dvb must not map MCU registers itself. */
extern int HI_DRV_PMOC_ReadWakeupReason(unsigned int *reason);
extern int HI_DRV_PMOC_ClearTimerWakeup(void);

static int board_reboot(struct notifier_block *nb, unsigned long event, void *data)
{
	typeof(&HI_DRV_PMOC_ClearTimerWakeup) clear;
	int ret;
	if (event != SYS_RESTART)
		return NOTIFY_DONE;
	clear = symbol_get(HI_DRV_PMOC_ClearTimerWakeup);
	if (clear) {
		ret = clear();
		symbol_put(HI_DRV_PMOC_ClearTimerWakeup);
		if (ret)
			pr_warn("hi-dvb: cannot clear timer wakeup for restart (%d)\n", ret);
	}
	return NOTIFY_DONE;
}
static struct notifier_block board_reboot_notifier = { .notifier_call = board_reboot };

/* Called before proc publication, or under board_lock by the first reader.
 * The OEM load script loads hi_pmoc after hi-dvb. Missing provider therefore
 * leaves the boot latch pending; a successful userspace write always settles
 * it, so a late provider can never undo E2's acknowledgement. */
static void board_wakeup_sync(void)
{
	typeof(&HI_DRV_PMOC_ReadWakeupReason) read;
	unsigned int reason = ~0U;
	int ret;
	if (wakeup_synced)
		return;
	read = symbol_get(HI_DRV_PMOC_ReadWakeupReason);
	if (read) {
		ret = read(&reason);
		symbol_put(HI_DRV_PMOC_ReadWakeupReason);
		/* SDK C51_PMOC_WAKEUP_TIME is 2. Invalid/cold-boot values must not
		 * become true. Subsequent proc reads never repopulate a user clear. */
		timer_wakeup = !ret && reason == 2;
		wakeup_synced = true;
		pr_info("hi-dvb: boot wakeup reason=%u ret=%d timer=%u\n",
			reason, ret, timer_wakeup);
	}
}

static int board_wakeup_init(void)
{
	int ret = register_reboot_notifier(&board_reboot_notifier);
	if (ret)
		return ret;
	wakeup_notifier_registered = true;
	timer_wakeup = false;
	wakeup_synced = false;
	board_wakeup_sync();
	return 0;
}

/* Resolve keyled optionally. Front-panel module availability must not prevent
 * the tuner and demux loading. Drop the provider reference after each call. */
#define PANEL_CALL(name, ...) ({ \
	typeof(&name) op = symbol_get(name); \
	if (op) { op(__VA_ARGS__); symbol_put(name); } \
	op ? 0 : -ENODEV; })
static int panel_color(int value)
{
	int ret = PANEL_CALL(keyled_fd650_display_redled, !!(value & 2));
	return ret ? ret : PANEL_CALL(keyled_fd650_display_greenled, !!(value & 1));
}
static int panel_switch(bool enabled)
{
	if (enabled)
		return PANEL_CALL(keyled_fd650_enable_ledc);
	return PANEL_CALL(keyled_fd650_disable_ledc);
}
void hidvb_board_panel_active(bool active)
{
	unsigned int i = active ? 0 : 1;
	mutex_lock(&board_lock);
	panel_color(colors[i]);
	panel_switch(panel_power[i]);
	mutex_unlock(&board_lock);
}

static int antenna_set(unsigned int index, bool enabled)
{
	int ret;
	if (HIDVB_BOARD_ANTENNA_GPIO < 0)
		return -ENODEV;
	if (!antenna_claimed) {
		ret = gpio_request(HIDVB_BOARD_ANTENNA_GPIO, "antenna-power");
		if (ret)
			return ret;
		antenna_claimed = true;
	}
	/* Both frontend switches feed one GPIO. */
	ret = gpio_direction_output(HIDVB_BOARD_ANTENNA_GPIO, enabled || antenna[index ^ 1]);
	if (!ret)
		antenna[index] = enabled;
	return ret;
}

static u32 *encoder_field(struct hidvb_encoder_config *c, enum control id)
{
	switch (id) {
	case ASPECT: return &c->aspect;
	case BITRATE: return &c->bitrate;
	case FRAMERATE: return &c->framerate;
	case HEIGHT: return &c->height;
	case INTERLACED: return &c->interlaced;
	case WIDTH: return &c->width;
	default: return NULL;
	}
}
static int board_show(struct seq_file *f, void *unused)
{
	unsigned long key = (unsigned long)f->private;
	unsigned int index = key >> 8;
	enum control id = key & 255;
	struct hidvb_encoder_config *c = &enc[index].pending;
	u32 *number = encoder_field(c, id);
	mutex_lock(&board_lock);
	if (number)
		seq_printf(f, "%u\n", *number);
	else switch (id) {
	case COLOR_ON: case COLOR_STANDBY: case COLOR_SUSPEND:
		seq_printf(f, "%d\n", colors[id - COLOR_ON]); break;
	case BRIGHTNESS: seq_printf(f, "%u\n", brightness); break;
	case POWER_ON: case POWER_STANDBY: case POWER_SUSPEND:
		seq_printf(f, "%u\n", panel_power[id - POWER_ON]); break;
	case RTC: seq_printf(f, "%lld\n", (long long)ktime_get_real_seconds()); break;
	case FP_VERSION: seq_puts(f, "0\n"); break;
	case WAKEUP: seq_printf(f, "%lu\n", wakeup); break;
	case WAS_WAKEUP:
		board_wakeup_sync();
		seq_printf(f, "%u\n", timer_wakeup); break;
	case ANTENNA: seq_printf(f, "%s\n", antenna[index] ? "on" : "off"); break;
	case T2MI: seq_puts(f, "on\n"); break;
	case DVR_OFFSET: seq_puts(f, "16\n"); break;
	case SERIAL: {
		unsigned int i;
		for (i = 0; i < ARRAY_SIZE(serial.bytes); i++)
			seq_printf(f, "%02X", serial.bytes[i]);
		seq_putc(f, '\n');
		break;
	}
	case DRIVER_VERSION: seq_puts(f, "1.2V-20240104103144\n"); break;
	case OUTPUT_12V: seq_printf(f, "%s\n", output_12v ? "on" : "off"); break;
	case WOL: seq_printf(f, "%s\n", wol ? "enable" : "disable"); break;
	case CI_INPUT: seq_printf(f, "%c\n", ci_b[index] ? 'B' : 'A'); break;
	case ACODEC: case ACODEC_CHOICES: seq_puts(f, "aac\n"); break;
	case VCODEC: seq_printf(f, "%s\n", c->hevc ? "h265" : "h264"); break;
	/* VENC 1.0 of the CV200 has no H.265, that came with version 2 (MV200) */
	case VCODEC_CHOICES: seq_puts(f, "h264\n"); break;
	case DECODER: seq_printf(f, "%u\n", index + 2); break;
	default: break; /* OEM empty readers and write-only commands. */
	}
	mutex_unlock(&board_lock);
	return 0;
}

static int board_set(enum control id, unsigned int index, const char *s)
{
	struct hidvb_encoder_config *c = &enc[index].pending;
	u32 *field = encoder_field(c, id);
	unsigned int n;
	bool enabled = !strcmp(s, "on") || !strcmp(s, "1");
	struct timespec64 now = {};
	int ret;
	if (field) {
		if (kstrtouint(s, 10, &n))
			return -EINVAL;
		*field = n;
		return 0;
	}
	switch (id) {
	case RTC:
		if (!capable(CAP_SYS_TIME)) return -EPERM;
		if (kstrtoll(s, 10, &now.tv_sec)) return -EINVAL;
		return do_settimeofday64(&now);
	case COLOR_ON: case COLOR_STANDBY: case COLOR_SUSPEND:
		if (kstrtouint(s, 10, &n) || n > 3) return -EINVAL;
		if (id == COLOR_ON && (ret = panel_color(n))) return ret;
		colors[id - COLOR_ON] = n;
		break;
	case BRIGHTNESS:
		if (kstrtouint(s, 10, &n) || n > 255) return -EINVAL;
		if (n) {
			ret = PANEL_CALL(keyled_display_setLevel, DIV_ROUND_UP(n * 8, 255));
			if (ret) return ret;
		}
		ret = panel_switch(n != 0);
		if (ret) return ret;
		brightness = n;
		break;
	case POWER_ON: case POWER_STANDBY: case POWER_SUSPEND:
		if (id == POWER_ON && (ret = panel_switch(enabled))) return ret;
		panel_power[id - POWER_ON] = enabled; break;
	case WAKEUP: return kstrtoul(s, 10, &wakeup);
	case WAS_WAKEUP:
		ret = kstrtobool(s, &enabled);
		if (!ret) {
			timer_wakeup = enabled;
			wakeup_synced = true;
		}
		return ret;
	case ANTENNA: return antenna_set(index, enabled);
	case OUTPUT_12V: return kstrtobool(s, &output_12v);
	case WOL: wol = !strcmp(s, "enable"); break;
	case CI_INPUT:
		if (strcmp(s, "A") && strcmp(s, "B")) return -EINVAL;
		ci_b[index] = *s == 'B'; break;
	case VCODEC:
		if (strcmp(s, "h264")) return -EINVAL;
		c->hevc = 0; break;
	case ACODEC: return strcmp(s, "aac") ? -EINVAL : 0;
	case APPLY:
		if (kstrtouint(s, 10, &n)) return -EINVAL;
		if (n && (!c->bitrate || !c->width || !c->height || c->width > 1920 ||
		    c->height > 1080 || c->framerate < 1000 || c->framerate > 60000))
			return -ERANGE;
		c->enabled = !!n;
		c->generation++;
		enc[index].applied = *c;
		break;
	case INERT: case DVR_OFFSET: case ACODEC_CHOICES: case VCODEC_CHOICES:
		break; /* OEM write callback consumes input without changing state. */
	default: return -EIO;
	}
	return 0;
}
static int board_open(struct inode *inode, struct file *file)
{
	return single_open(file, board_show, PDE_DATA(inode));
}
static ssize_t board_write(struct file *file, const char __user *src, size_t len, loff_t *pos)
{
	struct seq_file *f = file->private_data;
	unsigned long key = (unsigned long)f->private;
	char buf[80];
	int ret;
	if (!len || len >= sizeof(buf)) return -EINVAL;
	if (copy_from_user(buf, src, len)) return -EFAULT;
	if (memchr(buf, 0, len)) return -EINVAL;
	buf[len] = 0;
	mutex_lock(&board_lock);
	ret = board_set(key & 255, key >> 8, strim(buf));
	mutex_unlock(&board_lock);
	return ret ? ret : (ssize_t)len;
}
static const struct file_operations board_ops = {
	.owner = THIS_MODULE, .open = board_open, .read = seq_read,
	.write = board_write, .llseek = seq_lseek, .release = single_release,
};
static bool add(struct proc_dir_entry *dir, const char *name, enum control id, unsigned int index)
{
	return dir && proc_create_data(name, 0644, dir, &board_ops,
			(void *)(unsigned long)((index << 8) | id));
}
int hidvb_board_proc_create(struct proc_dir_entry *root, struct proc_dir_entry *info)
{
	struct proc_dir_entry *fp, *fe, *encoder, *tsmux, *dir;
	unsigned int i, j;
	int ret = board_wakeup_init();
	if (ret) return ret;
	fp = hidvb_proc_fp();
	fe = proc_mkdir("frontend", root);
	encoder = proc_mkdir("encoder", root);
	tsmux = proc_mkdir("tsmux", root);
	if (!fp || !fe || !encoder || !tsmux) return -ENOMEM;
	for (i = 0; i < ARRAY_SIZE(fp_files); i++)
		if (!add(fp, fp_files[i].name, fp_files[i].id, 0)) return -ENOMEM;
	for (i = 0; i < ARRAY_SIZE(enc); i++) {
		const char *slot = i ? "1" : "0";
		struct hidvb_encoder_config initial = { .index = i, .bitrate = 2000000,
			.framerate = 25000, .width = 1280, .height = 720 };
		enc[i].pending = enc[i].applied = initial;
		dir = proc_mkdir(slot, encoder);
		for (j = 0; j < ARRAY_SIZE(enc_files); j++)
			if (!add(dir, enc_files[j].name, enc_files[j].id, i)) return -ENOMEM;
		if (i >= HIDVB_BOARD_TUNERS)
			continue;
		dir = proc_mkdir(slot, fe);
		if (!add(dir, "active_antenna_power", ANTENNA, i) || !add(dir, "t2mi", T2MI, i) ||
		    (!i && !add(dir, "static_current_limiting", INERT, 0))) return -ENOMEM;
	}
	if (!add(fe, "dvr_source_offset", DVR_OFFSET, 0) || !add(root, "log", LAST_LOG, 0) ||
	    !add(info, "sn", SERIAL, 0) || !add(info, "version", DRIVER_VERSION, 0) ||
	    !add(proc_mkdir("misc", root), "12V_output", OUTPUT_12V, 0) ||
	    !add(proc_mkdir("power", root), "wol", WOL, 0) ||
	    !add(tsmux, "ci0_input", CI_INPUT, 0) || !add(tsmux, "ci1_input", CI_INPUT, 1) ||
	    !add(tsmux, "input0", INERT, 0) || !add(tsmux, "input1", INERT, 1) ||
	    !add(tsmux, "lnb_b_input", INERT, 0)) return -ENOMEM;
	return 0;
}
void hidvb_board_proc_release(void)
{
	unsigned int i;

	for (i = 0; i < ARRAY_SIZE(fp_files); i++)
		remove_proc_subtree(fp_files[i].name, hidvb_proc_fp());
	if (wakeup_notifier_registered) {
		unregister_reboot_notifier(&board_reboot_notifier);
		wakeup_notifier_registered = false;
	}
	if (antenna_claimed) {
		gpio_direction_input(HIDVB_BOARD_ANTENNA_GPIO);
		gpio_free(HIDVB_BOARD_ANTENNA_GPIO);
		antenna_claimed = false;
	}
}
long hidvb_board_reader_ioctl(unsigned int cmd, unsigned long arg)
{
	void __user *user = (void __user *)arg;
	struct hidvb_encoder_config c;
	struct hidvb_board_serial id;
	if (cmd == HIDVB_READER_SET_SERIAL) {
		if (copy_from_user(&id, user, sizeof(id))) return -EFAULT;
		mutex_lock(&board_lock);
		serial = id;
		mutex_unlock(&board_lock);
		return 0;
	}
	if (cmd != HIDVB_READER_GET_ENCODER) return -ENOTTY;
	if (copy_from_user(&c, user, sizeof(c))) return -EFAULT;
	if (c.index >= ARRAY_SIZE(enc)) return -EINVAL;
	mutex_lock(&board_lock);
	c = enc[c.index].applied;
	mutex_unlock(&board_lock);
	return copy_to_user(user, &c, sizeof(c)) ? -EFAULT : 0;
}

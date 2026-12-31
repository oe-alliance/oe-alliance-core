// SPDX-License-Identifier: GPL-2.0-only
/*
 * allwinnersd_wakeup: deep standby with wakeup for Enigma2 on allwinnersd boxes.
 *
 * Enigma2 goes to deep standby by powering off. crust, the firmware of the AR100
 * (crust-allwinnersd, H6), or BL31 on the H616 and the A523, which have no crust
 * (tf-a-allwinnersd), then keeps the PMIC on and starts the box again on a power
 * key of the remote or on the alarm of the RTC.
 *
 *   /proc/stb/fp/wakeup_time       Enigma2 writes the time of its next timer
 *                                  (seconds since 1970, 0 for none) before it
 *                                  powers off; on power off the RTC alarm is set
 *                                  to it.
 *   /proc/stb/fp/was_timer_wakeup  1 when the box started at the time of the
 *                                  alarm, give or take a few minutes; Enigma2
 *                                  clears it with 0.
 *   /proc/stb/fp/rtc               the time of the RTC (seconds since 1970, UTC);
 *                                  Enigma2 writes the system time when it set it
 *                                  from NTP or DVB and when it shuts down.
 *
 * The RTC has no battery: after a power cut it starts at 1970. So that the alarm
 * fits the system time, power off and restart also write the system time to the
 * RTC, when it is a plausible one.
 *
 * The RTC driver clears the alarm when it starts, so the time of the alarm is kept
 * over power off in general purpose register 1 of the RTC. Registers 4 to 7 hold the
 * power keys of the remote for crust and BL31, 0 for none: NEC frames ~command << 24 |
 * command << 16 | ~address << 8 | address, as for the standby firmware of Amlogic
 * boxes. The module parameter ir_power_keys (up to four, hex, separated by commas)
 * writes them, reading it shows the registers; allwinnersd-ir-keymap sends the power
 * keys of the keymap in use. The boot loader may write them too. The registers keep
 * their value until the power is cut. crust uses registers 2 and 3.
 */

#define pr_fmt(fmt) KBUILD_MODNAME ": " fmt

#include <linux/io.h>
#include <linux/kernel.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/namei.h>
#include <linux/of.h>
#include <linux/of_address.h>
#include <linux/proc_fs.h>
#include <linux/reboot.h>
#include <linux/rtc.h>
#include <linux/seq_file.h>
#include <linux/slab.h>
#include <linux/string.h>
#include <linux/sysfs.h>
#include <linux/timekeeping.h>
#include <linux/uaccess.h>

#define GP_DATA(n)		(0x100 + 4 * (n))
#define GP_WAKEUP_TIME		1
#define GP_FIRST_IR_KEY		4
#define IR_KEYS			4

/* A start this long before or after the alarm counts as a timer wakeup (seconds). */
#define WAKEUP_EARLY		120
#define WAKEUP_LATE		600

/* Older system times are not set yet (2025-01-01 00:00 UTC). */
#define PLAUSIBLE_TIME		1735689600LL

static const char * const rtc_compatibles[] = {
	"allwinner,sun50i-h6-rtc",
	"allwinner,sun50i-h616-rtc",
	"allwinner,sun50i-r329-rtc",	/* A523 */
};

static void __iomem *rtc_base;
static DEFINE_MUTEX(lock);	/* wakeup_time, was_timer_wakeup, the registers */
static time64_t wakeup_time;
static bool was_timer_wakeup;
/* ir_power_keys given when the module loads, before the registers are mapped */
static u32 ir_keys_pending[IR_KEYS];
static bool ir_keys_given;

/* Called with the lock held. */
static void write_ir_keys(const u32 *keys)
{
	int i;

	for (i = 0; i < IR_KEYS; i++)
		writel(keys[i], rtc_base + GP_DATA(GP_FIRST_IR_KEY + i));
}

static int ir_keys_set(const char *val, const struct kernel_param *kp)
{
	u32 keys[IR_KEYS] = { 0 };
	char *buf, *rest, *word;
	int n = 0, ret = 0;

	buf = kstrdup(val, GFP_KERNEL);
	if (!buf)
		return -ENOMEM;
	rest = buf;
	while ((word = strsep(&rest, ", \t\n"))) {
		if (!*word)
			continue;
		if (n == IR_KEYS) {
			ret = -E2BIG;
			break;
		}
		ret = kstrtou32(word, 16, &keys[n++]);
		if (ret)
			break;
	}
	kfree(buf);
	if (ret)
		return ret;

	mutex_lock(&lock);
	if (rtc_base) {
		write_ir_keys(keys);
	} else {
		memcpy(ir_keys_pending, keys, sizeof(keys));
		ir_keys_given = true;
	}
	mutex_unlock(&lock);
	return 0;
}

static int ir_keys_get(char *buf, const struct kernel_param *kp)
{
	u32 keys[IR_KEYS] = { 0 };
	int i;

	mutex_lock(&lock);
	for (i = 0; rtc_base && i < IR_KEYS; i++)
		keys[i] = readl(rtc_base + GP_DATA(GP_FIRST_IR_KEY + i));
	mutex_unlock(&lock);
	return sysfs_emit(buf, "%08x,%08x,%08x,%08x\n", keys[0], keys[1], keys[2], keys[3]);
}

static const struct kernel_param_ops ir_keys_ops = {
	.set = ir_keys_set,
	.get = ir_keys_get,
};
module_param_cb(ir_power_keys, &ir_keys_ops, NULL, 0644);
MODULE_PARM_DESC(ir_power_keys, "NEC frames (hex) that also wake the box from power off, up to 4");

static int wakeup_time_show(struct seq_file *m, void *v)
{
	mutex_lock(&lock);
	seq_printf(m, "%lld\n", wakeup_time);
	mutex_unlock(&lock);
	return 0;
}

static int wakeup_time_open(struct inode *inode, struct file *file)
{
	return single_open(file, wakeup_time_show, NULL);
}

static ssize_t wakeup_time_write(struct file *file, const char __user *ubuf,
				 size_t count, loff_t *ppos)
{
	long long value;
	int ret;

	ret = kstrtoll_from_user(ubuf, count, 10, &value);
	if (ret)
		return ret;
	if (value < 0 || value > U32_MAX)
		return -ERANGE;
	mutex_lock(&lock);
	wakeup_time = value;
	mutex_unlock(&lock);
	return count;
}

static const struct proc_ops wakeup_time_ops = {
	.proc_open	= wakeup_time_open,
	.proc_read	= seq_read,
	.proc_lseek	= seq_lseek,
	.proc_release	= single_release,
	.proc_write	= wakeup_time_write,
};

static int was_timer_wakeup_show(struct seq_file *m, void *v)
{
	mutex_lock(&lock);
	seq_printf(m, "%d\n", was_timer_wakeup);
	mutex_unlock(&lock);
	return 0;
}

static int was_timer_wakeup_open(struct inode *inode, struct file *file)
{
	return single_open(file, was_timer_wakeup_show, NULL);
}

static ssize_t was_timer_wakeup_write(struct file *file, const char __user *ubuf,
				      size_t count, loff_t *ppos)
{
	bool value;
	int ret;

	ret = kstrtobool_from_user(ubuf, count, &value);
	if (ret)
		return ret;
	mutex_lock(&lock);
	was_timer_wakeup = value;
	mutex_unlock(&lock);
	return count;
}

static const struct proc_ops was_timer_wakeup_ops = {
	.proc_open	= was_timer_wakeup_open,
	.proc_read	= seq_read,
	.proc_lseek	= seq_lseek,
	.proc_release	= single_release,
	.proc_write	= was_timer_wakeup_write,
};

static int rtc_show(struct seq_file *m, void *v)
{
	struct rtc_device *rtc = rtc_class_open("rtc0");
	struct rtc_time tm;
	int ret;

	if (!rtc)
		return -ENODEV;
	ret = rtc_read_time(rtc, &tm);
	rtc_class_close(rtc);
	if (ret)
		return ret;
	seq_printf(m, "%lld\n", rtc_tm_to_time64(&tm));
	return 0;
}

static int rtc_open(struct inode *inode, struct file *file)
{
	return single_open(file, rtc_show, NULL);
}

/* The RTC core has its own lock: from the reboot notifier and from Enigma2. */
static int rtc_write_time(time64_t time)
{
	struct rtc_device *rtc = rtc_class_open("rtc0");
	struct rtc_time tm;
	int ret;

	if (!rtc)
		return -ENODEV;
	rtc_time64_to_tm(time, &tm);
	ret = rtc_set_time(rtc, &tm);
	rtc_class_close(rtc);
	return ret;
}

static ssize_t rtc_write(struct file *file, const char __user *ubuf, size_t count,
			 loff_t *ppos)
{
	long long value;
	int ret;

	ret = kstrtoll_from_user(ubuf, count, 10, &value);
	if (ret)
		return ret;
	if (value < 0 || value > U32_MAX)
		return -ERANGE;
	ret = rtc_write_time(value);
	return ret ? ret : count;
}

static const struct proc_ops rtc_ops = {
	.proc_open	= rtc_open,
	.proc_read	= seq_read,
	.proc_lseek	= seq_lseek,
	.proc_release	= single_release,
	.proc_write	= rtc_write,
};

/*
 * Power off: the RTC alarm for the next timer. Restart and halt: none to remember.
 * Power off and restart: the RTC to the system time first.
 */
static int wakeup_reboot(struct notifier_block *nb, unsigned long action, void *data)
{
	struct rtc_wkalrm alarm = { .enabled = 1 };
	struct rtc_device *rtc;
	time64_t now = ktime_get_real_seconds();
	u32 kept = 0;
	int ret;

	mutex_lock(&lock);
	if ((action == SYS_POWER_OFF || action == SYS_RESTART) && now >= PLAUSIBLE_TIME) {
		ret = rtc_write_time(now);
		if (ret)
			pr_err("RTC not set to the system time: %d\n", ret);
	}
	if (action == SYS_POWER_OFF && wakeup_time > now) {
		rtc = rtc_class_open("rtc0");
		if (rtc) {
			rtc_time64_to_tm(wakeup_time, &alarm.time);
			ret = rtc_set_alarm(rtc, &alarm);
			rtc_class_close(rtc);
		} else {
			ret = -ENODEV;
		}
		if (ret) {
			pr_err("no RTC alarm for the wakeup time %lld: %d\n", wakeup_time, ret);
		} else {
			kept = wakeup_time;
			pr_info("RTC alarm in %lld s for the next timer\n", wakeup_time - now);
		}
	}
	writel(kept, rtc_base + GP_DATA(GP_WAKEUP_TIME));
	mutex_unlock(&lock);
	return NOTIFY_DONE;
}

static struct notifier_block wakeup_reboot_nb = {
	.notifier_call = wakeup_reboot,
};

static bool proc_dir_exists(const char *name)
{
	struct path path;

	if (kern_path(name, LOOKUP_DIRECTORY, &path))
		return false;
	path_put(&path);
	return true;
}

/* /proc/stb/fp stays: the front LED driver may have its files there. */
static void remove_proc(void)
{
	remove_proc_entry("stb/fp/rtc", NULL);
	remove_proc_entry("stb/fp/was_timer_wakeup", NULL);
	remove_proc_entry("stb/fp/wakeup_time", NULL);
}

static int create_proc(void)
{
	/* /proc/stb is made by the OSD of sun4i-drm, /proc/stb/fp maybe by the front LED. */
	if (!proc_dir_exists("/proc/stb"))
		return -ENOENT;
	if (!proc_dir_exists("/proc/stb/fp") && !proc_mkdir("stb/fp", NULL))
		return -ENOMEM;
	if (!proc_create("stb/fp/wakeup_time", 0644, NULL, &wakeup_time_ops) ||
	    !proc_create("stb/fp/was_timer_wakeup", 0644, NULL, &was_timer_wakeup_ops) ||
	    !proc_create("stb/fp/rtc", 0644, NULL, &rtc_ops)) {
		remove_proc();
		return -ENOMEM;
	}
	return 0;
}

static int __init wakeup_init(void)
{
	struct device_node *np = NULL;
	time64_t now = ktime_get_real_seconds();
	u32 alarm;
	int i, ret;

	for (i = 0; !np && i < ARRAY_SIZE(rtc_compatibles); i++)
		np = of_find_compatible_node(NULL, NULL, rtc_compatibles[i]);
	if (!np)
		return -ENODEV;
	rtc_base = of_iomap(np, 0);
	of_node_put(np);
	if (!rtc_base)
		return -ENOMEM;

	mutex_lock(&lock);
	if (ir_keys_given)
		write_ir_keys(ir_keys_pending);
	mutex_unlock(&lock);

	/* A power off with an alarm left its time; the box now runs again. */
	alarm = readl(rtc_base + GP_DATA(GP_WAKEUP_TIME));
	writel(0, rtc_base + GP_DATA(GP_WAKEUP_TIME));
	was_timer_wakeup = alarm && now + WAKEUP_EARLY >= alarm && now <= alarm + WAKEUP_LATE;
	if (alarm)
		pr_info("started %lld s after the alarm: %s\n", now - alarm,
			was_timer_wakeup ? "timer wakeup" : "not by the timer");

	ret = create_proc();
	if (ret) {
		pr_err("no /proc/stb/fp entries: %d\n", ret);
		goto fail;
	}
	ret = register_reboot_notifier(&wakeup_reboot_nb);
	if (ret) {
		remove_proc();
		goto fail;
	}
	return 0;
fail:
	mutex_lock(&lock);
	iounmap(rtc_base);
	rtc_base = NULL;
	mutex_unlock(&lock);
	return ret;
}

static void __exit wakeup_exit(void)
{
	unregister_reboot_notifier(&wakeup_reboot_nb);
	remove_proc();
	mutex_lock(&lock);
	iounmap(rtc_base);
	rtc_base = NULL;
	mutex_unlock(&lock);
}

module_init(wakeup_init);
module_exit(wakeup_exit);

MODULE_DESCRIPTION("Deep standby with wakeup by remote and timer on allwinnersd boxes (crust)");
MODULE_LICENSE("GPL");

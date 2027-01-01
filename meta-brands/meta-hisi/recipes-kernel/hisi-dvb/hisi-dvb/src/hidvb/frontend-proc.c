// SPDX-License-Identifier: GPL-2.0-or-later
#ifndef HIDVB_PROC_TEST
#include <linux/kernel.h>
#include <linux/module.h>
#include <linux/proc_fs.h>
#include <linux/seq_file.h>
#include <linux/uaccess.h>
#include "decoder.h"
#include "decoder-abi.h"
#include "proc-board.h"
#include "proc-av.h"
#include "stb.h"
#endif
#include "frontend-proc.h"
#include "frontend-progress.h"
#include "settings-abi.h"

static const struct {
	const char *name;
	const char *value;
} identity[] = {
#include "board-identity.inc"
};

static struct proc_dir_entry *stb_root, *nim_link;
static struct file_operations nim_file_ops;

/* Enigma2 calls the 60 Hz modes "720p", "1080i", etc. */
static const char *const modes[HIDVB_MODE_COUNT] = {
	[HIDVB_MODE_576I50] = "576i", [HIDVB_MODE_576P50] = "576p",
	[HIDVB_MODE_720P50] = "720p50", [HIDVB_MODE_720P60] = "720p",
	[HIDVB_MODE_1080I50] = "1080i50", [HIDVB_MODE_1080I60] = "1080i",
	[HIDVB_MODE_1080P24] = "1080p24", [HIDVB_MODE_1080P25] = "1080p25",
	[HIDVB_MODE_1080P30] = "1080p30", [HIDVB_MODE_1080P50] = "1080p50",
	[HIDVB_MODE_1080P60] = "1080p", [HIDVB_MODE_2160P24] = "2160p24",
	[HIDVB_MODE_2160P25] = "2160p25", [HIDVB_MODE_2160P30] = "2160p30",
	[HIDVB_MODE_2160P50] = "2160p50", [HIDVB_MODE_2160P60] = "2160p",
	[HIDVB_MODE_PAL] = "pal", [HIDVB_MODE_NTSC] = "ntsc",
	[HIDVB_MODE_480I60] = "480i", [HIDVB_MODE_480P60] = "480p",
	[HIDVB_MODE_640X480P60] = "640X480",
};

enum video_file { VIDEO_MODE, VIDEO_CHOICES, VIDEO_PREFERRED, VIDEO_DECODERMODE, VIDEO_DECODERMODE_CHOICES };

/* First column of the OEM timing table is the CTA video identification code.
 * Tokens shared by aspect variants appear once, in the sink's published order. */
static const char *const vic_modes[] = {
	[1]="640X480", [2]="480p", [3]="480p", [4]="720p", [5]="1080i",
	[6]="480i", [7]="480i", [8]="240p", [9]="240p", [10]="480i", [11]="480i",
	[12]="240p", [13]="240p", [14]="480p", [15]="480p", [16]="1080p",
	[17]="576p", [18]="576p", [19]="720p50", [20]="1080i50", [21]="576i", [22]="576i",
	[31]="1080p50", [32]="1080p24", [33]="1080p25", [34]="1080p30",
	[60]="720p24", [61]="720p25", [62]="720p30",
	[93]="2160p24", [94]="2160p25", [95]="2160p30", [96]="2160p50", [97]="2160p",
	[98]="2160p24", [99]="2160p25", [100]="2160p30", [101]="2160p50", [102]="2160p",
	[103]="2160p24", [104]="2160p25", [105]="2160p30", [106]="2160p50", [107]="2160p"
};

static void append_preferred(struct seq_file *file, const char *name,
	const char **seen, unsigned int *count)
{
	unsigned int i;
	if (!name) return;
	for (i=0; i<*count; i++)
		if (!strcmp(name, seen[i])) return;
	if (*count >= HIDVB_MODE_COUNT + 3) return;
	seen[(*count)++] = name;
	seq_printf(file, "%s ", name);
}

static void preferred_show(struct seq_file *file)
{
	unsigned char edid[HIDVB_SETTINGS_EDID_MAX];
	const char *seen[HIDVB_MODE_COUNT + 3];
	unsigned int length = hidvb_av_copy_edid(edid, sizeof(edid));
	unsigned int block, at, end, count = 0, i;
	unsigned long long supported = hidvb_display_supported();
	if (length >= 128 && !memcmp(edid, "\x00\xff\xff\xff\xff\xff\xff\x00", 8)) {
		for (block=1; block<=edid[126] && (block+1)*128<=length; block++) {
			const unsigned char *cta = edid + block*128;
			if (cta[0]!=2 || cta[2]<4 || cta[2]>127) continue;
			for (at=4; at<cta[2]; at=end) {
				end = at+1+(cta[at]&31);
				if (end>cta[2]) break;
				if ((cta[at]>>5)!=2) continue;
				for (i=at+1; i<end; i++) {
					unsigned int vic = cta[i] & 127;
					if (vic<ARRAY_SIZE(vic_modes))
						append_preferred(file,vic_modes[vic],seen,&count);
				}
			}
		}
	}
	/* The SDK also identifies detailed timings and legacy HDMI 4K formats. */
	for (i=1; i<ARRAY_SIZE(modes); i++)
		if (supported & (1ULL<<i)) append_preferred(file,modes[i],seen,&count);
	seq_printf(file, "\n");
}

static int video_show(struct seq_file *file, void *unused)
{
	unsigned long which = (unsigned long)file->private;
	unsigned int id;

	if (which == VIDEO_MODE) {
		id = hidvb_display_current();
		if (id && id < ARRAY_SIZE(modes) && modes[id])
			seq_printf(file, "%s\n", modes[id]);
		return 0;
	}
	if (which == VIDEO_PREFERRED)
		preferred_show(file);
	else if (which == VIDEO_DECODERMODE)
		seq_puts(file, hidvb_decoder_is_mosaic() ? "mosaic\n" : "normal\n");
	else if (which == VIDEO_DECODERMODE_CHOICES)
		seq_puts(file, "normal mosaic\n");
	else
		seq_printf(file, "pal ntsc 480i 480p 576i 576p 720p50 720p 720p24 1080i50 1080i 1080p50 1080p 1080p24 2160p25 2160p30 2160p50 2160p 2160p24\n");
	return 0;
}

static int video_open(struct inode *inode, struct file *file)
{
	return single_open(file, video_show, PDE_DATA(inode));
}

static ssize_t video_write(struct file *file, const char __user *buf,
		size_t len, loff_t *pos)
{
	char text[24];
	unsigned int id;
	char *name;
	int ret;

	if (!len || len >= sizeof(text))
		return -EINVAL;
	if (copy_from_user(text, buf, len))
		return -EFAULT;
	if (memchr(text, '\0', len))
		return -EINVAL;
	text[len] = '\0';
	name = strim(text);
	for (id = 1; id < ARRAY_SIZE(modes); id++)
		if (modes[id] && !strcmp(name, modes[id])) {
			ret = hidvb_display_request(id);
			return ret ? ret : (ssize_t)len;
		}
	return -EINVAL;
}

static ssize_t immutable_write(struct file *file, const char __user *buf,
		size_t len, loff_t *pos);
static const struct file_operations video_ro_ops = {
	.owner = THIS_MODULE, .open = video_open, .read = seq_read,
	.write = immutable_write, .llseek = seq_lseek, .release = single_release,
};

/* The OEM accepts writes here, while the next read still comes from HDMI. */
static ssize_t preferred_write(struct file *file, const char __user *buf,
	size_t len, loff_t *pos)
{
	char chunk[32];
	size_t offset = 0;
	if (len > 4096) return -EINVAL;
	while (offset < len) {
		size_t n = len - offset;
		if (n > sizeof(chunk)) n = sizeof(chunk);
		if (copy_from_user(chunk, buf + offset, n)) return -EFAULT;
		offset += n;
	}
	return len;
}
static const struct file_operations preferred_ops = {
	.owner = THIS_MODULE, .open = video_open, .read = seq_read,
	.write = preferred_write, .llseek = seq_lseek, .release = single_release,
};

/* "mosaic" gives four windows for Quad PiP, there is no transcoding then */
static ssize_t decodermode_write(struct file *file, const char __user *buf, size_t len, loff_t *pos)
{
	char text[16];
	char *name;
	int ret;

	if (!len || len >= sizeof(text))
		return -EINVAL;
	if (copy_from_user(text, buf, len))
		return -EFAULT;
	text[len] = '\0';
	name = strim(text);
	if (strcmp(name, "normal") && strcmp(name, "mosaic"))
		return -EINVAL;
	ret = hidvb_decoder_mosaic(!strcmp(name, "mosaic"));
	return ret ? ret : (ssize_t)len;
}
static const struct file_operations decodermode_ops = {
	.owner = THIS_MODULE, .open = video_open, .read = seq_read,
	.write = decodermode_write, .llseek = seq_lseek, .release = single_release,
};

static const struct file_operations video_mode_ops = {
	.owner = THIS_MODULE, .open = video_open, .read = seq_read,
	.write = video_write, .llseek = seq_lseek, .release = single_release,
};

enum vmpeg_file { VMPEG_WIDTH, VMPEG_HEIGHT, VMPEG_RATE, VMPEG_PROGRESSIVE,
	VMPEG_ASPECT, VMPEG_GAMMA, VMPEG_FALLBACK, VMPEG_LEFT, VMPEG_TOP,
	VMPEG_WIN_WIDTH, VMPEG_WIN_HEIGHT, VMPEG_APPLY, VMPEG_ENABLE, VMPEG_ZORDER,
	VMPEG_TRANSFER };
static const char *const vmpeg_names[] = {
	"xres", "yres", "framerate", "progressive", "aspect", "gamma", "fallback_framerate",
	"dst_left", "dst_top", "dst_width", "dst_height", "dst_apply", "enable", "zorder",
	"transfer"
};

/* The transfer characteristics of the container for a VP9 stream, which does not carry them. dvbvideosink writes the
 * name, the numbers are those of the video standards. */
static const struct { const char *name; unsigned int number; } transfers[] = {
	{"unknown", 0}, {"sdr", 1}, {"pq", 16}, {"hlg", 18}
};
static unsigned int transfer;
extern void HDR_SetContainerTransfer(unsigned int number);

static void transfer_set(unsigned int index)
{
	typeof(&HDR_SetContainerTransfer) set = symbol_get(HDR_SetContainerTransfer);

	transfer = index;
	if (!set) return;
	set(transfers[index].number);
	symbol_put(HDR_SetContainerTransfer);
}

void hidvb_transfer_reset(void)
{
	if (transfer) transfer_set(0);
}

static int vmpeg_show(struct seq_file *file, void *unused)
{
	struct hidvb_decoder_state status;
	struct hidvb_rect rect;
	unsigned long key = (unsigned long)file->private;
	unsigned int id = key & 255, index = key >> 8;
	int ret;

	if (id == VMPEG_TRANSFER)
		seq_printf(file, "%s\n", transfers[transfer].name);
	if (id >= VMPEG_APPLY)
		return 0;
	if (id >= VMPEG_LEFT) {
		ret = hidvb_decoder_geometry_get(index, &rect);
		if (ret) return ret;
		switch (id) {
		case VMPEG_LEFT: seq_printf(file, "%x\n", rect.left); break;
		case VMPEG_TOP: seq_printf(file, "%x\n", rect.top); break;
		case VMPEG_WIN_WIDTH: seq_printf(file, "%x\n", rect.width); break;
		case VMPEG_WIN_HEIGHT: seq_printf(file, "%x\n", rect.height); break;
		}
		return 0;
	}
	ret = hidvb_decoder_snapshot(index, &status);
	if (ret) return ret;
	switch (id) {
	case VMPEG_WIDTH: seq_printf(file, "%x\n", status.width); break;
	case VMPEG_HEIGHT: seq_printf(file, "%x\n", status.height); break;
	case VMPEG_RATE: seq_printf(file, "%u\n", status.frame_rate); break;
	case VMPEG_PROGRESSIVE: seq_printf(file, "%u\n", status.width ? status.progressive : 0); break;
	/* MPEG aspect codes start at 2 for 4:3 and 3 for 16:9. */
	case VMPEG_ASPECT: seq_printf(file, "%u\n", status.width ? status.aspect + 2 : 3); break;
	case VMPEG_GAMMA: seq_printf(file, "%x\n", status.width ? status.gamma : 0); break;
	case VMPEG_FALLBACK: seq_printf(file, "%u\n", status.fallback_framerate); break;
	}
	return 0;
}

static int vmpeg_open(struct inode *inode, struct file *file)
{
	return single_open(file, vmpeg_show, PDE_DATA(inode));
}

static ssize_t vmpeg_write(struct file *file, const char __user *buf, size_t len, loff_t *pos)
{
	struct seq_file *seq = file->private_data;
	unsigned long key = (unsigned long)seq->private;
	unsigned int id = key & 255, index = key >> 8, value;
	char text[24];
	int ret;
	if (id < VMPEG_FALLBACK) return -EIO;
	if (!len || len >= sizeof(text)) return -EINVAL;
	if (copy_from_user(text, buf, len)) return -EFAULT;
	if (memchr(text, 0, len)) return -EINVAL;
	text[len] = 0;
	if (id == VMPEG_TRANSFER) {
		for (value = 0; value < ARRAY_SIZE(transfers); value++)
			if (!strcmp(strim(text), transfers[value].name)) {
				transfer_set(value);
				return len;
			}
		return -EINVAL;
	}
	ret = kstrtouint(strim(text), id >= VMPEG_LEFT && id <= VMPEG_APPLY ? 16 : 10, &value);
	if (ret) return ret;
	if (id >= VMPEG_LEFT && id <= VMPEG_APPLY)
		ret = hidvb_decoder_geometry(index, id - VMPEG_LEFT, value);
	else if (id == VMPEG_ENABLE)
		ret = hidvb_decoder_control(index, HIDVB_VIDEO_ENABLE, value);
	else if (id == VMPEG_ZORDER)
		ret = hidvb_decoder_control(index, HIDVB_VIDEO_ZORDER, value);
	else
		ret = hidvb_decoder_control(index, HIDVB_VIDEO_FALLBACK_FRAMERATE, value);
	return ret ? ret : (ssize_t)len;
}

static const struct file_operations vmpeg_ops = {
	.owner = THIS_MODULE, .open = vmpeg_open, .read = seq_read,
	.write = vmpeg_write, .llseek = seq_lseek, .release = single_release,
};

/* hiProc entries with no write callback return -EIO in proc_seq_write;
 * the original inode mode on this board is nevertheless 0644. */
static ssize_t immutable_write(struct file *file, const char __user *buf,
		size_t len, loff_t *pos)
{
	return -EIO;
}

static int identity_show(struct seq_file *file, void *unused)
{
	seq_printf(file, "%s\n", (const char *)file->private);
	return 0;
}

static int identity_open(struct inode *inode, struct file *file)
{
	return single_open(file, identity_show, PDE_DATA(inode));
}

static const struct file_operations info_ops = {
	.owner = THIS_MODULE,
	.open = identity_open,
	.read = seq_read,
	.write = immutable_write,
	.llseek = seq_lseek,
	.release = single_release,
};

void hidvb_proc_remove(void)
{
	/* all that is created below, /proc/stb itself belongs to hisi-stb */
	static const char *const entries[] = {
		"bus", "info", "video", "vmpeg", "audio", "avs", "denc", "hdmi", "fb",
		"frontend", "encoder", "tsmux", "misc", "power", "log",
	};
	unsigned int i;

	hidvb_progress_remove();
	proc_remove(nim_link);
	nim_link = NULL;
	for (i = 0; stb_root && i < ARRAY_SIZE(entries); i++)
		remove_proc_subtree(entries[i], stb_root);
	stb_root = NULL;
	hidvb_board_proc_release();
}

int hidvb_proc_create(const struct file_operations *nim_ops)
{
	struct proc_dir_entry *bus, *info, *video, *vmpeg, *windows[4];
	char name[2] = "0";
	unsigned int i, index;
	int ret = -ENOMEM;

	if (stb_root)
		return -EBUSY;
	stb_root = hidvb_proc_root();
	bus = proc_mkdir("bus", stb_root);
	info = proc_mkdir("info", stb_root);
	if (!bus || !info)
		goto fail;
	nim_file_ops = *nim_ops;
	nim_file_ops.write = immutable_write;
	if (!proc_create("nim_sockets", 0644, bus, &nim_file_ops))
		goto fail;
	for (i = 0; i < ARRAY_SIZE(identity); i++) {
		if (!proc_create_data(identity[i].name, 0644, info, &info_ops,
				     (void *)identity[i].value))
			goto fail;
	}
	nim_link = proc_symlink("bus/nim_sockets", NULL, "../stb/bus/nim_sockets");
	if (!nim_link)
		goto fail;
	video = proc_mkdir("video", stb_root);
	if (!video ||
	    !proc_create_data("videomode", 0644, video, &video_mode_ops, (void *)VIDEO_MODE) ||
	    !proc_create_data("videomode_choices", 0644, video, &video_ro_ops, (void *)VIDEO_CHOICES) ||
	    !proc_create_data("videomode_preferred", 0644, video, &preferred_ops, (void *)VIDEO_PREFERRED) ||
	    !proc_create_data("decodermode", 0644, video, &decodermode_ops, (void *)VIDEO_DECODERMODE) ||
	    !proc_create_data("decodermode_choices", 0644, video, &video_ro_ops, (void *)VIDEO_DECODERMODE_CHOICES))
		goto fail;
	vmpeg = proc_mkdir("vmpeg", stb_root);
	if (!vmpeg)
		goto fail;
	for (index = 0; index < ARRAY_SIZE(windows); index++) {
		name[0] = '0' + index;
		windows[index] = proc_mkdir(name, vmpeg);
		if (!windows[index])
			goto fail;
		for (i = 0; i < (index ? VMPEG_ENABLE : ARRAY_SIZE(vmpeg_names)); i++)
			if (!proc_create_data(vmpeg_names[i], 0644, windows[index], &vmpeg_ops,
					(void *)(unsigned long)((index << 8) | i)))
				goto fail;
	}
	ret = hidvb_board_proc_create(stb_root, info);
	if (ret) goto fail;
	ret = hidvb_av_proc_create(stb_root, video, windows[0], windows[1]);
	if (ret) goto fail;
	ret = hidvb_progress_create();
	if (ret) goto fail;
	return 0;
fail:
	hidvb_proc_remove();
	return ret;
}

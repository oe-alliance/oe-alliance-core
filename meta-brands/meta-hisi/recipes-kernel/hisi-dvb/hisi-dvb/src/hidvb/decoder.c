// SPDX-License-Identifier: GPL-2.0-or-later
#ifndef HIDVB_DECODER_CONTRACT_TEST
#include <linux/dvb/audio.h>
#include <linux/dvb/video.h>
#include <linux/errno.h>
#include <linux/fs.h>
#include <linux/list.h>
#include <linux/miscdevice.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/poll.h>
#include <linux/slab.h>
#include <linux/time.h>
#include <linux/uaccess.h>
#include <linux/wait.h>
#include <linux/vmalloc.h>
#include "dvbdev.h"
#endif
#include "decoder.h"
#include "decoder-abi.h"
#include "decoder-pes.h"
#include "frontend-proc.h"
#include "proc-av.h"
#include "proc-board.h"

#define HIDVB_EVENTS 32
#define HIDVB_QUEUE_PACKETS 256
/* External GStreamer DVB ABI: native ARM32 int + pointer, ioctl 0x40086f50. */
struct hidvb_video_codec_data { int length; u8 __user *data; };
/* stream type of the formats decoded by FFmpeg: codec data = name of the decoder (16 bytes), width, height, rate, data */
#define HIDVB_CODEC_SOFTWARE 64
#define HIDVB_VIDEO_SET_CODEC_DATA _IOW('o', 80, struct hidvb_video_codec_data)
/* As VIDEO_STILLPICTURE, but hand the completed picture to the reader so a
 * short-lived showiframe can close and the next DVB client can take over. */
#define HIDVB_VIDEO_SHOW_IFRAME _IOW('o', 0xd1, struct video_still_picture)
struct decoder_packet {
	struct list_head list;
	struct hidvb_reader_record header;
	u8 data[];
};
struct decoder_endpoint {
	unsigned int decoder, stream;
	struct dvb_device *device;
	struct file *playback_owner;
};
struct reader_session { u64 seen_state[HIDVB_DECODER_COUNT]; };
static struct {
	struct mutex lock, writer[HIDVB_DECODER_COUNT][2];
	wait_queue_head_t reader_wait, writer_wait, event_wait;
	struct hidvb_decoder_state state[HIDVB_DECODER_COUNT];
	struct hidvb_rect pending[HIDVB_DECODER_COUNT];
	u8 *codec_data[HIDVB_DECODER_COUNT];
	u32 codec_data_size[HIDVB_DECODER_COUNT];
	struct decoder_endpoint endpoint[HIDVB_DECODER_COUNT][2];
	struct list_head packets;
	size_t queued_bytes[HIDVB_DECODER_COUNT];
	unsigned int queued_packets[HIDVB_DECODER_COUNT];
	u64 packet_sequence;
	const void *feed_owner[HIDVB_DECODER_COUNT][3];
	struct video_event events[HIDVB_DECODER_COUNT][HIDVB_EVENTS];
	unsigned int event_head[HIDVB_DECODER_COUNT], event_count[HIDVB_DECODER_COUNT];
	bool ready, dying, reader_open;
} dec;

static void clear_codec_data_locked(unsigned int decoder)
{
	if (!dec.codec_data[decoder]) return;
	vfree(dec.codec_data[decoder]); dec.codec_data[decoder] = NULL;
	dec.codec_data_size[decoder] = 0;
	dec.state[decoder].stream[0].codec_data_generation++;
}

static void changed_locked(unsigned int decoder)
{
	dec.state[decoder].sequence++;
	wake_up_interruptible(&dec.reader_wait);
	wake_up_interruptible(&dec.writer_wait);
}

static void flush_locked(unsigned int decoder, unsigned int stream)
{
	struct decoder_packet *packet, *next;
	list_for_each_entry_safe(packet, next, &dec.packets, list) {
		if (packet->header.decoder != decoder || packet->header.stream != stream)
			continue;
		dec.queued_bytes[decoder] -= packet->header.payload_size;
		dec.queued_packets[decoder]--;
		list_del(&packet->list);
		kfree(packet);
	}
	dec.state[decoder].stream[stream].epoch++;
	dec.state[decoder].stream[stream].pts90k = HIDVB_PTS_NONE;
	if (stream == HIDVB_STREAM_VIDEO) {
		/* These values describe confirmed frames of this epoch, not the
		 * last channel/file. Do not expose them while the next decoder tunes. */
		dec.state[decoder].width = dec.state[decoder].height = dec.state[decoder].aspect = 0;
		dec.state[decoder].frame_rate = 0; dec.state[decoder].progressive = 0xffffffffU;
		dec.state[decoder].frame_count = 0; dec.state[decoder].gamma = 0xffffffffU;
		/* Old format events have no epoch field in the Linux DVB ABI. */
		dec.event_head[decoder] = dec.event_count[decoder] = 0;
	}
	wake_up_interruptible(&dec.writer_wait);
}

static void event_locked(unsigned int decoder, unsigned int type, unsigned int value)
{
	struct video_event *event;
	unsigned int index;
	if (dec.event_count[decoder] == HIDVB_EVENTS) {
		dec.event_head[decoder] = (dec.event_head[decoder] + 1) % HIDVB_EVENTS;
		dec.event_count[decoder]--;
	}
	index = (dec.event_head[decoder] + dec.event_count[decoder]++) % HIDVB_EVENTS;
	event = &dec.events[decoder][index];
	memset(event, 0, sizeof(*event));
	event->type = type;
	event->timestamp = get_seconds();
	if (type == VIDEO_EVENT_SIZE_CHANGED) {
		event->u.size.w = dec.state[decoder].width;
		event->u.size.h = dec.state[decoder].height;
		event->u.size.aspect_ratio = dec.state[decoder].aspect;
	} else {
		event->u.frame_rate = value;
	}
	wake_up_interruptible(&dec.event_wait);
}

int hidvb_decoder_bind(unsigned int decoder, unsigned int stream,
		unsigned int demux_id, unsigned int pid, const void *owner)
{
	unsigned int index;
	int ret = 0;
	if (decoder >= HIDVB_DECODER_COUNT || stream > HIDVB_STREAM_PCR || pid >= HIDVB_PID_NONE ||
	    demux_id == HIDVB_DEMUX_NONE || !owner)
		return -EINVAL;
	mutex_lock(&dec.lock);
	if (!dec.ready) { ret = -ENODEV; goto out; }
	if (dec.feed_owner[decoder][stream] && dec.feed_owner[decoder][stream] != owner) {
		ret = -EBUSY; goto out;
	}
	for (index = 0; index < 3; index++) {
		u32 other = index == HIDVB_STREAM_PCR ? dec.state[decoder].pcr_demux_id :
			dec.state[decoder].stream[index].demux_id;
		if (index != stream && dec.feed_owner[decoder][index] && other != demux_id) {
			ret = -EBUSY; goto out;
		}
	}
	dec.feed_owner[decoder][stream] = owner;
	if (stream == HIDVB_STREAM_PCR) {
		dec.state[decoder].pcr_demux_id = demux_id;
		dec.state[decoder].pcr_pid = pid;
	} else {
		flush_locked(decoder, stream);
		dec.state[decoder].stream[stream].demux_id = demux_id;
		dec.state[decoder].stream[stream].pid = pid;
	}
	changed_locked(decoder);
out:
	mutex_unlock(&dec.lock);
	return ret;
}

void hidvb_decoder_unbind(unsigned int decoder, unsigned int stream, const void *owner)
{
	if (decoder >= HIDVB_DECODER_COUNT || stream > HIDVB_STREAM_PCR || !owner)
		return;
	mutex_lock(&dec.lock);
	if (dec.feed_owner[decoder][stream] == owner) {
		dec.feed_owner[decoder][stream] = NULL;
		if (stream == HIDVB_STREAM_PCR) {
			dec.state[decoder].pcr_demux_id = HIDVB_DEMUX_NONE;
			dec.state[decoder].pcr_pid = HIDVB_PID_NONE;
		} else {
			flush_locked(decoder, stream);
			dec.state[decoder].stream[stream].demux_id = HIDVB_DEMUX_NONE;
			dec.state[decoder].stream[stream].pid = HIDVB_PID_NONE;
		}
		changed_locked(decoder);
	}
	mutex_unlock(&dec.lock);
}

int hidvb_decoder_snapshot(unsigned int decoder, struct hidvb_decoder_state *dst)
{
	if (decoder >= HIDVB_DECODER_COUNT || !dst) return -EINVAL;
	mutex_lock(&dec.lock); *dst = dec.state[decoder]; mutex_unlock(&dec.lock);
	return 0;
}
void hidvb_decoder_video_status(struct hidvb_decoder_state *dst)
{
	(void)hidvb_decoder_snapshot(0, dst);
}
int hidvb_decoder_geometry_get(unsigned int decoder, struct hidvb_rect *dst)
{
	if (decoder >= HIDVB_DECODER_COUNT || !dst) return -EINVAL;
	mutex_lock(&dec.lock); *dst = dec.pending[decoder]; mutex_unlock(&dec.lock);
	return 0;
}
int hidvb_decoder_geometry(unsigned int decoder, unsigned int field, u32 value)
{
	struct hidvb_rect *rect;
	int ret = 0;
	if (decoder >= HIDVB_DECODER_COUNT || field > HIDVB_GEOMETRY_APPLY) return -EINVAL;
	if (field != HIDVB_GEOMETRY_APPLY && value > 4096) return -ERANGE;
	mutex_lock(&dec.lock);
	if (!dec.ready) { ret = -ENODEV; goto out; }
	rect = &dec.pending[decoder];
	switch (field) {
	case HIDVB_GEOMETRY_LEFT: rect->left = value; break;
	case HIDVB_GEOMETRY_TOP: rect->top = value; break;
	case HIDVB_GEOMETRY_WIDTH: rect->width = value; break;
	case HIDVB_GEOMETRY_HEIGHT: rect->height = value; break;
	default:
		if ((!rect->width != !rect->height) || rect->left > 720 || rect->top > 576 ||
		    rect->width > 720 || rect->height > 576 ||
		    (rect->width && rect->left + rect->width > 720) ||
		    (rect->height && rect->top + rect->height > 576)) { ret = -ERANGE; break; }
		dec.state[decoder].window = *rect;
		changed_locked(decoder); break;
	}
out:
	mutex_unlock(&dec.lock); return ret;
}
int hidvb_decoder_control(unsigned int decoder, unsigned int control, u32 value)
{
	if (decoder >= HIDVB_DECODER_COUNT || control > HIDVB_VIDEO_FALLBACK_FRAMERATE) return -EINVAL;
	if ((control == HIDVB_VIDEO_ENABLE && value > 1) ||
	    (control == HIDVB_VIDEO_ZORDER && value > 1) ||
	    (control == HIDVB_VIDEO_FALLBACK_FRAMERATE && ((value && value < 1000) || value > 120000))) return -ERANGE;
	mutex_lock(&dec.lock);
	if (!dec.ready) { mutex_unlock(&dec.lock); return -ENODEV; }
	if (control == HIDVB_VIDEO_ENABLE) dec.state[decoder].window_enabled = value;
	else if (control == HIDVB_VIDEO_ZORDER) dec.state[decoder].window_zorder = value;
	else dec.state[decoder].fallback_framerate = value;
	changed_locked(decoder); mutex_unlock(&dec.lock); return 0;
}
/* Decoders 2 and 3 belong to the encoders. With an enabled window they show a picture instead. */
int hidvb_decoder_mosaic(bool on)
{
	unsigned int decoder;
	mutex_lock(&dec.lock);
	if (!dec.ready) { mutex_unlock(&dec.lock); return -ENODEV; }
	for (decoder = 2; decoder < 4; decoder++)
		if (dec.state[decoder].window_enabled != on) {
			dec.state[decoder].window_enabled = on;
			changed_locked(decoder);
		}
	mutex_unlock(&dec.lock); return 0;
}
bool hidvb_decoder_is_mosaic(void)
{
	bool on;
	mutex_lock(&dec.lock); on = dec.state[2].window_enabled; mutex_unlock(&dec.lock);
	return on;
}
/*
 * The reader needs up to a second for a new HDMI mode. Players read the mode back at once and take
 * the old one for the answer, so the requested one counts until the reader had time to refuse it.
 */
static u32 display_pending;
static unsigned long display_pending_end;
int hidvb_display_request(u32 mode)
{
	if (!mode || mode >= HIDVB_MODE_COUNT) return -EINVAL;
	mutex_lock(&dec.lock);
	if (!dec.ready) { mutex_unlock(&dec.lock); return -ENODEV; }
	dec.state[0].display_mode_request = mode; changed_locked(0);
	display_pending = mode; display_pending_end = jiffies + 3 * HZ;
	mutex_unlock(&dec.lock); return 0;
}
u32 hidvb_display_current(void)
{
	u32 mode;
	mutex_lock(&dec.lock);
	mode = dec.state[0].display_mode_current;
	if (time_after(jiffies, display_pending_end)) display_pending = 0;
	if (display_pending) mode = display_pending;
	mutex_unlock(&dec.lock);
	return mode;
}
u64 hidvb_display_supported(void)
{
	u64 modes;
	mutex_lock(&dec.lock); modes = dec.state[0].supported_modes; mutex_unlock(&dec.lock);
	return modes;
}

static int decoder_open(struct inode *inode, struct file *file)
{
	int ret;
	mutex_lock(&dec.lock);
	ret = dec.ready ? dvb_generic_open(inode, file) : -ENODEV;
	mutex_unlock(&dec.lock);
	return ret;
}
static unsigned int file_stream(struct file *file)
{
	struct dvb_device *device = file->private_data;
	struct decoder_endpoint *endpoint = device->priv;
	return endpoint->stream;
}
static unsigned int file_decoder(struct file *file)
{
	struct dvb_device *device = file->private_data;
	struct decoder_endpoint *endpoint = device->priv;
	return endpoint->decoder;
}
static int decoder_release(struct inode *inode, struct file *file)
{
	unsigned int decoder = file_decoder(file);
	unsigned int stream = file_stream(file);
	int ret;
	mutex_lock(&dec.lock);
	if (dec.endpoint[decoder][stream].playback_owner == file) {
		dec.endpoint[decoder][stream].playback_owner = NULL;
		dec.state[decoder].stream[stream].play_state = HIDVB_PLAY_STOPPED;
		dec.state[decoder].stream[stream].flags &= ~HIDVB_STREAM_STILL;
		if (!stream) clear_codec_data_locked(decoder);
		if (!stream && !decoder) hidvb_transfer_reset();
		flush_locked(decoder, stream);
		changed_locked(decoder);
	}
	ret = dvb_generic_release(inode, file);
	mutex_unlock(&dec.lock);
	return ret;
}

static ssize_t enqueue_user(struct file *file, unsigned int stream,
		const char __user *buffer, size_t count, bool still)
{
	unsigned int decoder = file_decoder(file);
	struct decoder_packet *packet;
	size_t done = 0;
	int ret = 0;
	u32 epoch;
	if (!count)
		return 0;
	if (mutex_lock_interruptible(&dec.writer[decoder][stream]))
		return -ERESTARTSYS;
	mutex_lock(&dec.lock);
	if (dec.endpoint[decoder][stream].playback_owner && dec.endpoint[decoder][stream].playback_owner != file) {
		mutex_unlock(&dec.lock);
		mutex_unlock(&dec.writer[decoder][stream]);
		return -EBUSY;
	}
	dec.endpoint[decoder][stream].playback_owner = file;
	epoch = dec.state[decoder].stream[stream].epoch;
	mutex_unlock(&dec.lock);
	while (done < count) {
		size_t chunk = min_t(size_t, count - done, HIDVB_MAX_PAYLOAD);
		mutex_lock(&dec.lock);
		if (!dec.ready || dec.dying) { ret = -ENODEV; goto unlock; }
		if (!dec.reader_open) { ret = -EPIPE; goto unlock; }
		if (dec.state[decoder].stream[stream].source != HIDVB_SOURCE_MEMORY) { ret = -EPERM; goto unlock; }
		if (dec.state[decoder].stream[stream].epoch != epoch) { ret = -EPIPE; goto unlock; }
		if (dec.queued_bytes[decoder] + chunk > HIDVB_QUEUE_BYTES || dec.queued_packets[decoder] == HIDVB_QUEUE_PACKETS) {
			mutex_unlock(&dec.lock);
			if (done || (file->f_flags & O_NONBLOCK)) { ret = -EAGAIN; break; }
			ret = wait_event_interruptible(dec.writer_wait,
				(READ_ONCE(dec.queued_bytes[decoder]) + chunk <= HIDVB_QUEUE_BYTES &&
				 READ_ONCE(dec.queued_packets[decoder]) < HIDVB_QUEUE_PACKETS) ||
				!READ_ONCE(dec.reader_open) || READ_ONCE(dec.dying) ||
				READ_ONCE(dec.state[decoder].stream[stream].epoch) != epoch);
			if (ret) break;
			continue;
		}
		packet = kmalloc(sizeof(*packet) + chunk, GFP_KERNEL);
		if (!packet) { ret = -ENOMEM; goto unlock; }
		if (copy_from_user(packet->data, buffer + done, chunk)) {
			kfree(packet); ret = -EFAULT; goto unlock;
		}
		memset(&packet->header, 0, sizeof(packet->header));
		packet->header.magic = HIDVB_RECORD_MAGIC;
		packet->header.version = HIDVB_ABI_VERSION;
		packet->header.kind = HIDVB_RECORD_DATA;
		packet->header.header_size = sizeof(packet->header);
		packet->header.payload_size = chunk;
		packet->header.stream = stream;
		packet->header.decoder = decoder;
		packet->header.epoch = epoch;
		packet->header.sequence = ++dec.packet_sequence;
		packet->header.flags = still ? HIDVB_DATA_STILL | (done + chunk == count ? HIDVB_DATA_END : 0) : HIDVB_DATA_PES_CHUNK;
		packet->header.pts90k = HIDVB_PTS_NONE;
		if (hidvb_pes_pts(packet->data, chunk, &packet->header.pts90k))
			packet->header.flags |= HIDVB_DATA_PTS_VALID;
		list_add_tail(&packet->list, &dec.packets);
		dec.queued_bytes[decoder] += chunk;
		dec.queued_packets[decoder]++;
		wake_up_interruptible(&dec.reader_wait);
		mutex_unlock(&dec.lock);
		done += chunk;
		continue;
unlock:
		mutex_unlock(&dec.lock);
		break;
	}
	mutex_unlock(&dec.writer[decoder][stream]);
	return done ? done : ret;
}

static ssize_t decoder_write(struct file *file, const char __user *buffer,
		size_t count, loff_t *offset)
{
	return enqueue_user(file, file_stream(file), buffer, count, false);
}
static unsigned int decoder_poll(struct file *file, poll_table *wait)
{
	unsigned int decoder = file_decoder(file);
	unsigned int mask = 0, stream = file_stream(file);
	poll_wait(file, &dec.writer_wait, wait);
	if (stream == HIDVB_STREAM_VIDEO)
		poll_wait(file, &dec.event_wait, wait);
	mutex_lock(&dec.lock);
	if (!dec.ready || dec.dying) mask |= POLLHUP;
	else {
		if (stream == HIDVB_STREAM_VIDEO && dec.event_count[decoder]) mask |= POLLPRI;
		if ((!dec.endpoint[decoder][stream].playback_owner || dec.endpoint[decoder][stream].playback_owner == file) &&
		    dec.reader_open && dec.state[decoder].stream[stream].source == HIDVB_SOURCE_MEMORY &&
		    dec.queued_bytes[decoder] + HIDVB_MAX_PAYLOAD <= HIDVB_QUEUE_BYTES &&
		    dec.queued_packets[decoder] < HIDVB_QUEUE_PACKETS)
			mask |= POLLOUT | POLLWRNORM;
	}
	mutex_unlock(&dec.lock);
	return mask;
}

static bool getter(unsigned int command)
{
	switch (command) {
	case AUDIO_GET_STATUS: case AUDIO_GET_CAPABILITIES: case AUDIO_GET_PTS:
	case VIDEO_GET_STATUS: case VIDEO_GET_CAPABILITIES: case VIDEO_GET_PTS:
	case VIDEO_GET_EVENT: case VIDEO_GET_SIZE: case VIDEO_GET_FRAME_RATE:
	case VIDEO_GET_FRAME_COUNT: case VIDEO_TRY_COMMAND:
		return true;
	default: return false;
	}
}

static long decoder_ioctl(struct file *file, unsigned int command, unsigned long arg)
{
	unsigned int decoder = file_decoder(file);
	unsigned int stream = file_stream(file);
	struct hidvb_stream_state *state = &dec.state[decoder].stream[stream];
	void __user *user = (void __user *)arg;
	int ret = 0;
	bool changed = false;
	bool playback_control = !getter(command) && command != AUDIO_SET_MIXER && command != AUDIO_SET_MUTE;
	if ((file->f_flags & O_ACCMODE) == O_RDONLY && !getter(command))
		return -EPERM;
	/* Do not allow audio commands on video nodes or vice versa. */
	if (_IOC_TYPE(command) != 'o' ||
	    (stream == HIDVB_STREAM_AUDIO ? _IOC_NR(command) > 20 : _IOC_NR(command) < 21))
		return -ENOTTY;
retry:
	mutex_lock(&dec.lock);
	if (!dec.ready) { ret = -ENODEV; goto out; }
	if (playback_control && dec.endpoint[decoder][stream].playback_owner && dec.endpoint[decoder][stream].playback_owner != file) {
		ret = -EBUSY; goto out;
	}
	switch (command) {
	case AUDIO_STOP: case VIDEO_STOP:
		state->play_state = HIDVB_PLAY_STOPPED;
		state->flags &= ~HIDVB_STREAM_STILL;
		flush_locked(decoder, stream); changed = true;
		if (stream == HIDVB_STREAM_VIDEO) event_locked(decoder, VIDEO_EVENT_DECODER_STOPPED, 0);
		break;
	case AUDIO_PLAY: case VIDEO_PLAY: case AUDIO_CONTINUE: case VIDEO_CONTINUE:
		if (command == VIDEO_PLAY && (state->flags & HIDVB_STREAM_STILL)) {
			state->flags &= ~HIDVB_STREAM_STILL; flush_locked(decoder, stream);
		}
		state->play_state = HIDVB_PLAY_PLAYING; changed = true; break;
	case AUDIO_PAUSE: case VIDEO_FREEZE:
		state->play_state = HIDVB_PLAY_PAUSED; changed = true; break;
	case AUDIO_SELECT_SOURCE: case VIDEO_SELECT_SOURCE:
		if (arg > HIDVB_SOURCE_MEMORY) { ret = -EINVAL; break; }
		if (state->source != arg) { flush_locked(decoder, stream); if (!stream) clear_codec_data_locked(decoder); state->flags &= ~HIDVB_STREAM_STILL; state->source = arg; changed = true; }
		break;
	case AUDIO_CLEAR_BUFFER: case VIDEO_CLEAR_BUFFER: {
		/* Enigma2 clears the buffers before it asks for the position that a relative seek starts from. */
		u64 position = state->source == HIDVB_SOURCE_DEMUX ? state->pts90k : HIDVB_PTS_NONE;
		flush_locked(decoder, stream); state->pts90k = position;
		changed = true; break;
	}
	case AUDIO_SET_STREAMTYPE: case VIDEO_SET_STREAMTYPE:
		if (arg > 255) { ret = -EINVAL; break; }
		if (state->codec != arg || (state->flags & HIDVB_STREAM_CODEC_BYPASS)) {
			if (!stream) clear_codec_data_locked(decoder);
			flush_locked(decoder, stream); state->codec = arg;
			state->flags &= ~HIDVB_STREAM_CODEC_BYPASS; changed = true;
		}
		break;
	case HIDVB_VIDEO_SET_CODEC_DATA: {
		struct hidvb_video_codec_data request;
		u8 *data;
		if (state->codec != 3 && state->codec != 5 && state->codec != HIDVB_CODEC_SOFTWARE) { ret = -EOPNOTSUPP; break; }
		if (copy_from_user(&request, user, sizeof(request))) { ret = -EFAULT; break; }
		if (request.length < 0 || request.length > HIDVB_CODEC_DATA_MAX ||
		    (request.length && (state->codec == 5 ? request.length != 33 :
		      request.length < (state->codec == HIDVB_CODEC_SOFTWARE ? 28 : 8)))) { ret = -EINVAL; break; }
		data = request.length ? vmalloc(request.length) : NULL;
		if (request.length && !data) { ret = -ENOMEM; break; }
		if (request.length && copy_from_user(data, request.data, request.length)) { vfree(data); ret = -EFAULT; break; }
		vfree(dec.codec_data[decoder]); dec.codec_data[decoder] = data;
		dec.codec_data_size[decoder] = request.length;
		state->codec_data_generation++;
		flush_locked(decoder, stream); changed = true;
		break;
	}
	case AUDIO_SET_BYPASS_MODE:
		if (arg > 255) { ret = -EINVAL; break; }
		if (dec.state[decoder].audio_bypass != arg || !(state->flags & HIDVB_STREAM_CODEC_BYPASS)) {
			flush_locked(decoder, stream); dec.state[decoder].audio_bypass = state->codec = arg;
			state->flags |= HIDVB_STREAM_CODEC_BYPASS; changed = true;
		}
		break;
	case AUDIO_SET_MUTE: dec.state[decoder].mute = !!arg; changed = true; break;
	case AUDIO_SET_AV_SYNC: dec.state[decoder].av_sync = !!arg; changed = true; break;
	case AUDIO_CHANNEL_SELECT:
		if (arg > AUDIO_STEREO_SWAPPED) { ret = -EINVAL; break; }
		dec.state[decoder].channel_select = arg; changed = true; break;
	case AUDIO_SET_MIXER: {
		audio_mixer_t mixer;
		if (copy_from_user(&mixer, user, sizeof(mixer))) { ret = -EFAULT; break; }
		if (mixer.volume_left > 63 || mixer.volume_right > 63) { ret = -EINVAL; break; }
		dec.state[decoder].volume_left = mixer.volume_left; dec.state[decoder].volume_right = mixer.volume_right;
		changed = true; break;
	}
	case VIDEO_SET_BLANK: dec.state[decoder].video_blank = !!arg; changed = true; break;
	case VIDEO_SET_DISPLAY_FORMAT:
		if (arg > VIDEO_CENTER_CUT_OUT) { ret = -EINVAL; break; }
		dec.state[decoder].display_format = arg; changed = true; break;
	case VIDEO_SET_FORMAT:
		if (arg > VIDEO_FORMAT_221_1) { ret = -EINVAL; break; }
		dec.state[decoder].video_format = arg; changed = true; break;
	case VIDEO_FAST_FORWARD:
		if (arg > 64) { ret = -ERANGE; break; }
		dec.state[decoder].fast_forward = arg;
		dec.state[decoder].speed = arg > 1 ? arg * 1000 :
			dec.state[decoder].slow_motion > 1 ? 1000 / dec.state[decoder].slow_motion : 1000;
		changed = true; break;
	case VIDEO_SLOWMOTION:
		if (arg > 1000) { ret = -ERANGE; break; }
		dec.state[decoder].slow_motion = arg;
		dec.state[decoder].speed = arg > 1 ? 1000 / arg :
			dec.state[decoder].fast_forward > 1 ? dec.state[decoder].fast_forward * 1000 : 1000;
		changed = true; break;
	case AUDIO_GET_PTS: case VIDEO_GET_PTS:
		if (state->pts90k == HIDVB_PTS_NONE) { ret = -EAGAIN; break; }
		if (copy_to_user(user, &state->pts90k, sizeof(state->pts90k))) ret = -EFAULT;
		break;
	case AUDIO_GET_CAPABILITIES: case VIDEO_GET_CAPABILITIES: {
		u32 caps = stream == HIDVB_STREAM_VIDEO ? VIDEO_CAP_MPEG1 | VIDEO_CAP_MPEG2 :
			AUDIO_CAP_MP1 | AUDIO_CAP_MP2 | AUDIO_CAP_MP3 | AUDIO_CAP_AAC | AUDIO_CAP_AC3;
		if (copy_to_user(user, &caps, sizeof(caps))) ret = -EFAULT;
		break;
	}
	case AUDIO_GET_STATUS: {
		audio_status_t status = { 0 };
		status.AV_sync_state = dec.state[decoder].av_sync; status.mute_state = dec.state[decoder].mute;
		status.play_state = state->play_state; status.stream_source = state->source;
		status.channel_select = dec.state[decoder].channel_select; status.bypass_mode = dec.state[decoder].audio_bypass;
		status.mixer_state.volume_left = dec.state[decoder].volume_left;
		status.mixer_state.volume_right = dec.state[decoder].volume_right;
		if (copy_to_user(user, &status, sizeof(status))) ret = -EFAULT;
		break;
	}
	case VIDEO_GET_STATUS: {
		struct video_status status = { 0 };
		status.video_blank = dec.state[decoder].video_blank; status.play_state = state->play_state;
		status.stream_source = state->source; status.video_format = dec.state[decoder].video_format;
		status.display_format = dec.state[decoder].display_format;
		if (copy_to_user(user, &status, sizeof(status))) ret = -EFAULT;
		break;
	}
	case VIDEO_GET_SIZE: {
		video_size_t size = { .w = dec.state[decoder].width, .h = dec.state[decoder].height, .aspect_ratio = dec.state[decoder].aspect };
		if (copy_to_user(user, &size, sizeof(size))) ret = -EFAULT;
		break;
	}
	case VIDEO_GET_FRAME_RATE:
		if (copy_to_user(user, &dec.state[decoder].frame_rate, sizeof(dec.state[decoder].frame_rate))) ret = -EFAULT;
		break;
	case VIDEO_GET_FRAME_COUNT:
		if (copy_to_user(user, &dec.state[decoder].frame_count, sizeof(dec.state[decoder].frame_count))) ret = -EFAULT;
		break;
	case VIDEO_GET_EVENT:
		if (!dec.event_count[decoder]) {
			if (file->f_flags & O_NONBLOCK) { ret = -EAGAIN; break; }
			mutex_unlock(&dec.lock);
			ret = wait_event_interruptible(dec.event_wait, READ_ONCE(dec.dying) || READ_ONCE(dec.event_count[decoder]));
			if (ret) return ret;
			goto retry;
		}
		if (copy_to_user(user, &dec.events[decoder][dec.event_head[decoder]], sizeof(struct video_event))) { ret = -EFAULT; break; }
		dec.event_head[decoder] = (dec.event_head[decoder] + 1) % HIDVB_EVENTS; dec.event_count[decoder]--;
		break;
	case VIDEO_COMMAND: case VIDEO_TRY_COMMAND: {
		struct video_command cmd;
		if (copy_from_user(&cmd, user, sizeof(cmd))) { ret = -EFAULT; break; }
		if (cmd.cmd > VIDEO_CMD_CONTINUE || cmd.flags ||
		    (cmd.cmd == VIDEO_CMD_PLAY && (cmd.play.speed < -64000 || cmd.play.speed > 64000))) {
			ret = -EOPNOTSUPP; break;
		}
		if (command == VIDEO_COMMAND) {
			if (cmd.cmd == VIDEO_CMD_PLAY) {
				dec.state[decoder].speed = cmd.play.speed ? cmd.play.speed : 1000;
				dec.state[decoder].fast_forward = dec.state[decoder].slow_motion = 0;
			}
			state->play_state = cmd.cmd == VIDEO_CMD_STOP ? HIDVB_PLAY_STOPPED :
				cmd.cmd == VIDEO_CMD_FREEZE ? HIDVB_PLAY_PAUSED : HIDVB_PLAY_PLAYING;
			if (cmd.cmd == VIDEO_CMD_STOP) flush_locked(decoder, stream);
			changed = true;
		}
		if (copy_to_user(user, &cmd, sizeof(cmd))) ret = -EFAULT;
		break;
	}
	case HIDVB_VIDEO_SHOW_IFRAME:
	case VIDEO_STILLPICTURE: {
		struct video_still_picture picture;
		u32 epoch;
		if (copy_from_user(&picture, user, sizeof(picture))) { ret = -EFAULT; break; }
		if (picture.size <= 0 || picture.size > HIDVB_QUEUE_BYTES) { ret = -EINVAL; break; }
		dec.endpoint[decoder][stream].playback_owner = file;
		flush_locked(decoder, stream); state->source = HIDVB_SOURCE_MEMORY;
		state->play_state = HIDVB_PLAY_PLAYING; state->flags |= HIDVB_STREAM_STILL;
		epoch = state->epoch;
		changed_locked(decoder); mutex_unlock(&dec.lock);
		ret = enqueue_user(file, stream, picture.iFrame, picture.size, true);
		mutex_lock(&dec.lock);
		if (state->epoch != epoch || dec.endpoint[decoder][stream].playback_owner != file) {
			ret = -EPIPE;
		} else if (ret != picture.size) {
			state->flags &= ~HIDVB_STREAM_STILL;
			state->play_state = HIDVB_PLAY_STOPPED;
			flush_locked(decoder, stream);
			changed_locked(decoder);
			ret = ret < 0 ? ret : -EAGAIN;
		} else {
			if (command == HIDVB_VIDEO_SHOW_IFRAME)
				dec.endpoint[decoder][stream].playback_owner = NULL;
			ret = 0;
		}
		goto out;
	}
	default: ret = -ENOTTY; break;
	}
	if (!ret && changed) {
		if (playback_control) dec.endpoint[decoder][stream].playback_owner = file;
		changed_locked(decoder);
	}
out:
	mutex_unlock(&dec.lock);
	return ret;
}

static const struct file_operations decoder_fops = {
	.owner = THIS_MODULE, .open = decoder_open, .release = decoder_release,
	.write = decoder_write, .poll = decoder_poll, .unlocked_ioctl = decoder_ioctl,
	.llseek = no_llseek,
};
static const struct dvb_device decoder_template = {
	.users = -1, .readers = -1, .writers = -1, .fops = &decoder_fops,
};

static int reader_open(struct inode *inode, struct file *file)
{
	unsigned int decoder;
	struct reader_session *session = kzalloc(sizeof(*session), GFP_KERNEL);
	int ret = 0;
	if (!session) return -ENOMEM;
	mutex_lock(&dec.lock);
	if (!dec.ready || dec.dying) ret = -ENODEV;
	else if (dec.reader_open) ret = -EBUSY;
	else {
		dec.reader_open = true; file->private_data = session;
		for (decoder = 0; decoder < HIDVB_DECODER_COUNT; decoder++) {
			dec.state[decoder].reader_online = 1; changed_locked(decoder);
		}
	}
	mutex_unlock(&dec.lock);
	if (ret) kfree(session);
	return ret;
}
static int reader_release(struct inode *inode, struct file *file)
{
	unsigned int decoder;
	mutex_lock(&dec.lock); dec.reader_open = false;
	for (decoder = 0; decoder < HIDVB_DECODER_COUNT; decoder++) {
		dec.state[decoder].reader_online = 0;
		dec.state[decoder].display_mode_current = HIDVB_MODE_UNSET;
		dec.state[decoder].hdmi_connected = 0; dec.state[decoder].supported_modes = 0;
		flush_locked(decoder, 0); flush_locked(decoder, 1); changed_locked(decoder);
	}
	mutex_unlock(&dec.lock); kfree(file->private_data); return 0;
}
static unsigned int pending_state(const struct reader_session *session)
{
	unsigned int decoder;
	for (decoder = 0; decoder < HIDVB_DECODER_COUNT; decoder++)
		if (session->seen_state[decoder] != READ_ONCE(dec.state[decoder].sequence)) return decoder;
	return HIDVB_DECODER_COUNT;
}
static bool data_pending(void)
{
	unsigned int decoder;
	for (decoder = 0; decoder < HIDVB_DECODER_COUNT; decoder++)
		if (READ_ONCE(dec.queued_packets[decoder])) return true;
	return false;
}
static ssize_t reader_read(struct file *file, char __user *buffer, size_t count, loff_t *offset)
{
	struct reader_session *session = file->private_data;
	struct hidvb_reader_record header;
	struct decoder_packet *packet = NULL;
	const void *payload;
	size_t length;
	unsigned int decoder;
	int ret;
	if (!count) return 0;
	for (;;) {
		mutex_lock(&dec.lock);
		if (dec.dying || !dec.ready) { ret = -ENODEV; goto out; }
		memset(&header, 0, sizeof(header)); decoder = pending_state(session);
		if (decoder < HIDVB_DECODER_COUNT) {
			header.magic = HIDVB_RECORD_MAGIC; header.version = HIDVB_ABI_VERSION;
			header.kind = HIDVB_RECORD_STATE; header.header_size = sizeof(header);
			header.payload_size = sizeof(dec.state[decoder]); header.stream = HIDVB_STREAM_ALL;
			header.decoder = decoder; header.sequence = dec.state[decoder].sequence;
			header.pts90k = HIDVB_PTS_NONE; payload = &dec.state[decoder];
		} else if (!list_empty(&dec.packets)) {
			packet = list_first_entry(&dec.packets, struct decoder_packet, list);
			header = packet->header; payload = packet->data; decoder = header.decoder;
		} else {
			mutex_unlock(&dec.lock);
			if (file->f_flags & O_NONBLOCK) return -EAGAIN;
			ret = wait_event_interruptible(dec.reader_wait, READ_ONCE(dec.dying) ||
				pending_state(session) < HIDVB_DECODER_COUNT || data_pending());
			if (ret) return ret;
			continue;
		}
		length = sizeof(header) + header.payload_size;
		if (count < length) { ret = -EMSGSIZE; goto out; }
		if (copy_to_user(buffer, &header, sizeof(header)) ||
		    copy_to_user(buffer + sizeof(header), payload, header.payload_size)) { ret = -EFAULT; goto out; }
		if (packet) {
			dec.queued_bytes[decoder] -= packet->header.payload_size; dec.queued_packets[decoder]--;
			list_del(&packet->list); kfree(packet); wake_up_interruptible(&dec.writer_wait);
		} else session->seen_state[decoder] = dec.state[decoder].sequence;
		ret = length;
out:
		mutex_unlock(&dec.lock); return ret;
	}
}
static unsigned int reader_poll(struct file *file, poll_table *wait)
{
	struct reader_session *session = file->private_data;
	unsigned int mask = 0;
	poll_wait(file, &dec.reader_wait, wait); mutex_lock(&dec.lock);
	if (dec.dying) mask = POLLHUP;
	else if (pending_state(session) < HIDVB_DECODER_COUNT || !list_empty(&dec.packets)) mask = POLLIN | POLLRDNORM;
	mutex_unlock(&dec.lock); return mask;
}
static long reader_ioctl(struct file *file, unsigned int command, unsigned long arg)
{
	unsigned int decoder;
	struct hidvb_reader_status status;
	void __user *user = (void __user *)arg;
	int ret = 0;
	if (command == HIDVB_READER_GET_CODEC_DATA) {
		struct hidvb_codec_data_chunk *chunk = kmalloc(sizeof(*chunk), GFP_KERNEL);
		if (!chunk) return -ENOMEM;
		if (copy_from_user(chunk, user, sizeof(*chunk))) { kfree(chunk); return -EFAULT; }
		decoder = chunk->decoder;
		if (chunk->version != HIDVB_ABI_VERSION || chunk->size != sizeof(*chunk) || decoder >= HIDVB_DECODER_COUNT) { kfree(chunk); return -EINVAL; }
		mutex_lock(&dec.lock);
		if (chunk->generation != dec.state[decoder].stream[0].codec_data_generation) ret = -ESTALE;
		else if (chunk->offset > dec.codec_data_size[decoder]) ret = -EINVAL;
		else {
			chunk->total = dec.codec_data_size[decoder];
			chunk->length = min_t(u32, HIDVB_CODEC_DATA_CHUNK, chunk->total - chunk->offset);
			chunk->reserved = 0; memset(chunk->data, 0, sizeof(chunk->data));
			if (chunk->length) memcpy(chunk->data, dec.codec_data[decoder] + chunk->offset, chunk->length);
			if (copy_to_user(user, chunk, sizeof(*chunk))) ret = -EFAULT;
		}
		mutex_unlock(&dec.lock); kfree(chunk); return ret;
	}
	if (command == HIDVB_READER_GET_STATE) {
		struct hidvb_decoder_state request;
		if (copy_from_user(&request, user, sizeof(request))) return -EFAULT;
		decoder = request.decoder;
		if (decoder >= HIDVB_DECODER_COUNT || request.version != HIDVB_ABI_VERSION) return -EINVAL;
		mutex_lock(&dec.lock);
		if (copy_to_user(user, &dec.state[decoder], sizeof(dec.state[decoder]))) ret = -EFAULT;
		mutex_unlock(&dec.lock); return ret;
	}
	if (command == HIDVB_READER_REPORT_GAMMA) {
		struct hidvb_gamma_report gamma;
		if (copy_from_user(&gamma, user, sizeof(gamma))) return -EFAULT;
		if (gamma.version != HIDVB_ABI_VERSION || gamma.size != sizeof(gamma) ||
		    gamma.decoder >= HIDVB_DECODER_COUNT || (gamma.gamma > 3 && gamma.gamma != 0xffffffffU)) return -EINVAL;
		decoder = gamma.decoder;
		mutex_lock(&dec.lock);
		if (gamma.epoch != dec.state[decoder].stream[HIDVB_STREAM_VIDEO].epoch) ret = -ESTALE;
		else if (dec.state[decoder].gamma != gamma.gamma) {
			dec.state[decoder].gamma = gamma.gamma;
			/* E2 decoder.cpp consumes gamma from frame_rate on event type17. */
			if (gamma.gamma <= 3) event_locked(decoder, 17, gamma.gamma);
		}
		mutex_unlock(&dec.lock); return ret;
	}
	if (command != HIDVB_READER_REPORT_STATUS) {
		long result = hidvb_av_ioctl(command, arg);
		return result == -ENOIOCTLCMD ? hidvb_board_reader_ioctl(command, arg) : result;
	}
	if (copy_from_user(&status, user, sizeof(status))) return -EFAULT;
	decoder = status.decoder;
	if (decoder >= HIDVB_DECODER_COUNT || ((status.valid & HIDVB_STATUS_DISPLAY) && decoder) ||
	    status.version != HIDVB_ABI_VERSION || status.size != sizeof(status) ||
	    (status.valid & ~127U) || (status.valid & ~HIDVB_STATUS_DISPLAY && status.stream > 1) ||
	    ((status.valid & (HIDVB_STATUS_VIDEO_SIZE | HIDVB_STATUS_FRAME_RATE | HIDVB_STATUS_PROGRESSIVE | HIDVB_STATUS_FRAME_COUNT)) && status.stream != HIDVB_STREAM_VIDEO) ||
	    status.width > 8192 || status.height > 8192 || status.aspect > 2 || status.progressive > 1 ||
	    status.display_mode_current >= HIDVB_MODE_COUNT)
		return -EINVAL;
	mutex_lock(&dec.lock);
	if ((status.valid & ~HIDVB_STATUS_DISPLAY) &&
	    status.epoch != dec.state[decoder].stream[status.stream].epoch) { ret = -ESTALE; goto out; }
	if (status.valid & HIDVB_STATUS_PTS)
		dec.state[decoder].stream[status.stream].pts90k = status.pts90k & ((1ULL << 33) - 1);
	if (status.valid & HIDVB_STATUS_VIDEO_SIZE) {
		if (dec.state[decoder].width != status.width || dec.state[decoder].height != status.height || dec.state[decoder].aspect != status.aspect) {
			dec.state[decoder].width = status.width; dec.state[decoder].height = status.height; dec.state[decoder].aspect = status.aspect;
			event_locked(decoder, VIDEO_EVENT_SIZE_CHANGED, 0);
		}
	}
	if ((status.valid & HIDVB_STATUS_FRAME_RATE) && dec.state[decoder].frame_rate != status.frame_rate) {
		dec.state[decoder].frame_rate = status.frame_rate; event_locked(decoder, VIDEO_EVENT_FRAME_RATE_CHANGED, status.frame_rate);
	}
	if ((status.valid & HIDVB_STATUS_PROGRESSIVE) && dec.state[decoder].progressive != status.progressive) {
		dec.state[decoder].progressive = status.progressive; event_locked(decoder, 16, status.progressive);
	}
	if (status.valid & HIDVB_STATUS_FRAME_COUNT) dec.state[decoder].frame_count = status.frame_count;
	if (status.valid & HIDVB_STATUS_ERROR) dec.state[decoder].last_error = status.error;
	if (status.valid & HIDVB_STATUS_DISPLAY) {
		dec.state[decoder].display_mode_current = status.display_mode_current;
		dec.state[decoder].hdmi_connected = !!status.hdmi_connected;
		dec.state[decoder].supported_modes = status.supported_modes & ((1ULL << HIDVB_MODE_COUNT) - 2);
	}
out:
	mutex_unlock(&dec.lock);
	return ret;
}
static const struct file_operations reader_fops = {
	.owner = THIS_MODULE, .open = reader_open, .release = reader_release,
	.read = reader_read, .poll = reader_poll, .unlocked_ioctl = reader_ioctl,
	.llseek = no_llseek,
};
static struct miscdevice reader_device = {
	.minor = MISC_DYNAMIC_MINOR, .name = "hidvb-reader", .fops = &reader_fops, .mode = 0600,
};

int hidvb_decoder_create(struct dvb_adapter *adapter)
{
	unsigned int decoder, stream;
	int ret;
	BUILD_BUG_ON(sizeof(struct hidvb_reader_record) != 48);
	BUILD_BUG_ON(sizeof(struct hidvb_decoder_state) != 248);
	BUILD_BUG_ON(sizeof(struct hidvb_reader_status) != 80);
	BUILD_BUG_ON(sizeof(struct hidvb_codec_data_chunk) != 1056);
#ifndef HIDVB_DECODER_CONTRACT_TEST
	BUILD_BUG_ON(HIDVB_VIDEO_SET_CODEC_DATA != 0x40086f50);
#endif
	memset(&dec, 0, sizeof(dec)); mutex_init(&dec.lock);
	init_waitqueue_head(&dec.reader_wait); init_waitqueue_head(&dec.writer_wait);
	init_waitqueue_head(&dec.event_wait); INIT_LIST_HEAD(&dec.packets);
	for (decoder = 0; decoder < HIDVB_DECODER_COUNT; decoder++) {
		struct hidvb_decoder_state *state = &dec.state[decoder];
		state->version = HIDVB_ABI_VERSION; state->size = sizeof(*state); state->decoder = decoder;
		state->sequence = 1; state->av_sync = 1; state->speed = 1000;
		/* The volume of decoder 0 is the one of the outputs. The others are only turned down on top of it. */
		state->volume_left = state->volume_right = decoder ? 0 : 63;
		state->pcr_demux_id = HIDVB_DEMUX_NONE; state->pcr_pid = HIDVB_PID_NONE;
		state->display_mode_request = decoder ? 0 : HIDVB_MODE_1080P50;
		state->audio_bypass = 1; state->window_enabled = decoder < 2; state->window_zorder = decoder == 1;
		state->fallback_framerate = 0; state->gamma = state->progressive = 0xffffffffU;
		for (stream = 0; stream < 2; stream++) {
			mutex_init(&dec.writer[decoder][stream]);
			state->stream[stream].pid = HIDVB_PID_NONE; state->stream[stream].demux_id = HIDVB_DEMUX_NONE;
			state->stream[stream].pts90k = HIDVB_PTS_NONE; state->stream[stream].epoch = 1;
			dec.endpoint[decoder][stream].decoder = decoder; dec.endpoint[decoder][stream].stream = stream;
		}
		state->stream[HIDVB_STREAM_AUDIO].codec = 1;
		state->stream[HIDVB_STREAM_AUDIO].flags = HIDVB_STREAM_CODEC_BYPASS;
	}
	for (decoder = 0; decoder < HIDVB_DECODER_COUNT; decoder++)
		for (stream = 0; stream < 2; stream++) {
			ret = dvb_register_device(adapter, &dec.endpoint[decoder][stream].device, &decoder_template,
				&dec.endpoint[decoder][stream], stream == HIDVB_STREAM_VIDEO ? DVB_DEVICE_VIDEO : DVB_DEVICE_AUDIO);
			if (ret) goto fail;
			if (dec.endpoint[decoder][stream].device->id != decoder) { ret = -EBUSY; goto fail; }
		}
	ret = misc_register(&reader_device);
	if (ret) goto fail;
	dec.ready = true; return 0;
fail:
	for (decoder = 0; decoder < HIDVB_DECODER_COUNT; decoder++)
		for (stream = 0; stream < 2; stream++)
			if (dec.endpoint[decoder][stream].device) {
				dvb_unregister_device(dec.endpoint[decoder][stream].device); dec.endpoint[decoder][stream].device = NULL;
			}
	return ret;
}
void hidvb_decoder_destroy(void)
{
	unsigned int decoder, stream;
	mutex_lock(&dec.lock); dec.ready = false; dec.dying = true;
	for (decoder = 0; decoder < HIDVB_DECODER_COUNT; decoder++) { flush_locked(decoder, 0); flush_locked(decoder, 1); clear_codec_data_locked(decoder); }
	wake_up_interruptible(&dec.reader_wait); wake_up_interruptible(&dec.event_wait); mutex_unlock(&dec.lock);
	misc_deregister(&reader_device);
	for (decoder = 0; decoder < HIDVB_DECODER_COUNT; decoder++)
		for (stream = 0; stream < 2; stream++)
			if (dec.endpoint[decoder][stream].device) {
				dvb_unregister_device(dec.endpoint[decoder][stream].device); dec.endpoint[decoder][stream].device = NULL;
			}
}

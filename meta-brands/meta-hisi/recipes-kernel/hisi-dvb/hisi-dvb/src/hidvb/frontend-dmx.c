// SPDX-License-Identifier: GPL-2.0
/* SF8008/SPC050: SDK POST channels -> Linux DVB software section/TS filters.
 * Every SDK operation runs in a private kthread: SDK resource ownership is a
 * TGID, not the file pointer passed to CreateChannel. Never globally deinit.
 */
#include <linux/completion.h>
#include <linux/delay.h>
#include <linux/err.h>
#include <linux/fs.h>
#include <linux/kthread.h>
#include <linux/mutex.h>
#include <linux/poll.h>
#include <linux/uaccess.h>
#include <linux/slab.h>
#include <linux/spinlock.h>
#include <linux/vmalloc.h>
#include <linux/wait.h>

#include "board.h"
#include "dvb_demux.h"
#include "dmxdev.h"
#include "dvb_net.h"
#include "hi_drv_demux.h"
#include "hi_error_mpi.h"
#include "frontend-dmx.h"
#include "frontend-ts.h"
#include "frontend-ram.h"
#include "frontend-vtuner.h"
#include "frontend-ca.h"
#include "decoder.h"

#define HIDVB_DMX_CHANNELS 96
#define HIDVB_DMX_FEEDS 128
#define HIDVB_DMX_BATCH 64
#define HIDVB_TS_SIZE 188
#define HIDVB_DMX_INPUTS 2
#define HIDVB_SDK_DEMUXES 5
#define HIDVB_DVR_SOURCE_BASE 16
#define HIDVB_DVR_CHUNK (64 * 1024)
#define HIDVB_NO_PORT UINT_MAX
/* no input selected yet, only on boards without a built-in tuner */
#define HIDVB_NO_SOURCE UINT_MAX

struct hidvb_input_port {
	struct hidvb_ts_port ts;
	unsigned int references;
	bool advertised;
};

enum hidvb_dmx_operation {
	HIDVB_FEED_START,
	HIDVB_FEED_STOP,
	HIDVB_SET_SOURCE,
	HIDVB_DVR_OPEN,
	HIDVB_DVR_CLOSE,
	HIDVB_DVR_WRITE,
	HIDVB_CA_EXECUTE,
	HIDVB_CA_SET,
};

struct hidvb_pid_channel {
	struct hidvb_dmx *owner;
	HI_HANDLE handle;
	DMX_MMZ_BUF_S buffer;
	u16 pid;
	unsigned int users;
	bool allocated;
	bool opened;
	bool failed;
};

struct hidvb_dmx_command {
	struct completion done;
	struct dvb_demux_feed *feed;
	enum hidvb_dmx_operation operation;
	unsigned int source;
	const u8 *data;
	unsigned int length;
	int (*execute)(void *, unsigned int, struct file *);
	void *data_arg;
	int result;
};

struct hidvb_dmx {
	struct dvb_demux demux;
	struct dmxdev dmxdev;
	struct dvb_net net;
	struct dmx_frontend frontend;
	struct task_struct *thread;
	struct completion ready;
	wait_queue_head_t wake;
	struct mutex submit_lock;
	struct mutex writer_lock;
	wait_queue_head_t write_wait;
	struct file *writer;
	const struct file_operations *legacy_dvr_fops;
	u8 *write_buffer;
	struct hidvb_ram_ts ram;
	struct hidvb_ca *ca;
	unsigned long ca_next_poll;
	spinlock_t command_lock;
	struct hidvb_dmx_command *pending;
	struct file sdk_file;
	struct hidvb_input_port *home_port;
	struct hidvb_input_port *route_port;
	struct hidvb_pid_channel channels[HIDVB_DMX_CHANNELS];
	unsigned int demux_id;
	unsigned int logical_id;
	unsigned int post_feeds;
	unsigned int tuner_port;
	unsigned int raw_port;
	DMX_PORT_MODE_E port_mode;
	unsigned int source;
	unsigned int active_feeds;
	int init_result;
	bool stopping;
	bool attached;
	bool route_failed;
	bool sdk_open;
	bool writer_active;
	bool net_registered;
	bool ca_lease;
	int writable;
};

/* Serializes our port check/attach operations; the SDK has no port lease API.
 * The OEM bridge must not run concurrently on these reserved demux IDs.
 */
static DEFINE_MUTEX(hidvb_port_lock);
static struct hidvb_input_port hidvb_inputs[HIDVB_DMX_INPUTS];
struct hidvb_decoder_route {
	struct hidvb_dmx *owner;
	unsigned int feeds;
	unsigned int port;
	unsigned int demux;
	DMX_PORT_MODE_E mode;
};
static struct hidvb_decoder_route hidvb_decoder_routes[4];
static const void *hidvb_sdk_demux_owner[HIDVB_SDK_DEMUXES];
static int hidvb_clone_get(struct hidvb_dmx *ctx, unsigned int decoder);
static void hidvb_clone_put(struct hidvb_dmx *ctx, unsigned int decoder);
static int hidvb_post_get(struct hidvb_dmx *ctx);
static void hidvb_post_put(struct hidvb_dmx *ctx);

static int hidvb_sdk_error(HI_S32 result)
{
	if (result == HI_SUCCESS)
		return 0;
	if (result == HI_ERR_DMX_INVALID_PARA)
		return -EINVAL;
	if (result == HI_ERR_DMX_NOFREE_CHAN)
		return -ENOSPC;
	if (result == HI_ERR_DMX_OCCUPIED_PID)
		return -EBUSY;
	return -EIO;
}

static int hidvb_channel_release(struct hidvb_pid_channel *channel)
{
	HI_S32 close_result = HI_SUCCESS, result;

	channel->users = 0;
	if (!channel->allocated)
		return 0;
	if (channel->opened) {
		close_result = HI_DRV_DMX_CloseChannel(channel->handle);
		channel->opened = false;
	}
	if (channel->owner && channel->owner->ca)
		hidvb_ca_channel_close(channel->owner->ca, channel->handle);
	result = HI_DRV_DMX_DestroyChannel(channel->handle);
	/* SDK DmxChnRelease clears the bitmap even if destruction reports failure.
	 * Never retry a saved handle which another client may have reallocated.
	 * The private-TGID Close below handles any remaining owned resources.
	 */
	memset(channel, 0, sizeof(*channel));
	if (result != HI_SUCCESS || close_result != HI_SUCCESS)
		pr_err("hidvb: channel cleanup failed: close=%#x destroy=%#x\n",
			close_result, result);
	return hidvb_sdk_error(result != HI_SUCCESS ? result : close_result);
}

static int hidvb_channel_start(struct hidvb_dmx *ctx,
		struct dvb_demux_feed *feed)
{
	struct hidvb_pid_channel *channel = NULL;
	HI_UNF_DMX_CHAN_ATTR_S attr = {0};
	HI_S32 result;
	unsigned int index;
	int error;

	if (feed->priv)
		return -EBUSY;
	for (index = 0; index < HIDVB_DMX_CHANNELS; index++) {
		struct hidvb_pid_channel *candidate = &ctx->channels[index];

		if (candidate->allocated && candidate->users &&
				candidate->pid == feed->pid) {
			if (candidate->failed)
				return -EIO;
			candidate->users++;
			feed->priv = candidate;
			return 0;
		}
		if (!candidate->allocated && !channel)
			channel = candidate;
	}
	if (!channel)
		return -ENOSPC;

	attr.u32BufSize = 64 * 1024;
	attr.enChannelType = HI_UNF_DMX_CHAN_TYPE_POST;
	attr.enCRCMode = HI_UNF_DMX_CHAN_CRC_MODE_FORBID;
	attr.enOutputMode = HI_UNF_DMX_CHAN_OUTPUT_MODE_PLAY;
	attr.enSecureMode = HI_UNF_DMX_SECURE_MODE_NONE;
	/* Create a new owned channel; CreateChannelWithPID can reuse foreign ones. */
	result = HI_DRV_DMX_CreateChannel(ctx->demux_id, &attr,
		&channel->handle, &channel->buffer, &ctx->sdk_file);
	if (result != HI_SUCCESS) {
		pr_err_ratelimited("hidvb: demux %u PID %#x create failed: %#x\n",
				ctx->demux_id, feed->pid, result);
		return hidvb_sdk_error(result);
	}
	channel->allocated = true;
	channel->owner = ctx;
	channel->pid = feed->pid;
	if (!channel->buffer.VirAddr || channel->buffer.Size < HIDVB_TS_SIZE ||
			(channel->buffer.Flag != DMX_MMZ_BUF &&
			 channel->buffer.Flag != DMX_MMU_BUF)) {
		error = -EIO;
		goto fail;
	}
	result = HI_DRV_DMX_SetChannelPID(channel->handle, feed->pid);
	if (result != HI_SUCCESS) {
		pr_err_ratelimited("hidvb: demux %u PID %#x set failed: %#x\n",
				ctx->demux_id, feed->pid, result);
		error = hidvb_sdk_error(result);
		goto fail;
	}
	if (ctx->ca) {
		error = hidvb_ca_channel_open(ctx->ca, feed->pid, channel->handle);
		if (error)
			goto fail;
	}
	result = HI_DRV_DMX_OpenChannel(channel->handle);
	if (result != HI_SUCCESS) {
		pr_err_ratelimited("hidvb: demux %u PID %#x open failed: %#x\n",
				ctx->demux_id, feed->pid, result);
		error = hidvb_sdk_error(result);
		goto fail;
	}
	channel->opened = true;
	channel->users = 1;
	feed->priv = channel;
	return 0;
fail:
	hidvb_channel_release(channel);
	return error;
}

static int hidvb_channel_stop(struct dvb_demux_feed *feed)
{
	struct hidvb_pid_channel *channel = feed->priv;

	if (!channel || !channel->users)
		return -EINVAL;
	feed->priv = NULL;
	if (--channel->users)
		return 0;
	return hidvb_channel_release(channel);
}

static int hidvb_decoder_stream(enum dmx_ts_pes pes)
{
	/* Stream numbers are the internal decoder.h/reader ABI: V=0,A=1,PCR=2. */
	switch (pes) {
	case DMX_PES_VIDEO0:
	case DMX_PES_VIDEO1:
	case DMX_PES_VIDEO2:
	case DMX_PES_VIDEO3:
		return 0;
	case DMX_PES_AUDIO0:
	case DMX_PES_AUDIO1:
	case DMX_PES_AUDIO2:
	case DMX_PES_AUDIO3:
		return 1;
	case DMX_PES_PCR0:
	case DMX_PES_PCR1:
	case DMX_PES_PCR2:
	case DMX_PES_PCR3:
		return 2;
	default:
		return -EOPNOTSUPP;
	}
}

static unsigned int hidvb_decoder_index(enum dmx_ts_pes pes)
{
	switch (pes) {
	case DMX_PES_VIDEO1: case DMX_PES_AUDIO1: case DMX_PES_PCR1: return 1;
	case DMX_PES_VIDEO2: case DMX_PES_AUDIO2: case DMX_PES_PCR2: return 2;
	case DMX_PES_VIDEO3: case DMX_PES_AUDIO3: case DMX_PES_PCR3: return 3;
	default: return 0;
	}
}

static int hidvb_feed_start(struct hidvb_dmx *ctx,
		struct dvb_demux_feed *feed)
{
	bool decoder = feed->type == DMX_TYPE_TS && (feed->ts_type & TS_DECODER);
	unsigned int decoder_index = hidvb_decoder_index(feed->pes_type);
	int stream = -1, error;

	if (ctx->route_failed)
		return -EIO;
	if (feed->priv)
		return -EBUSY;
	if (decoder) {
		stream = hidvb_decoder_stream(feed->pes_type);
		if (stream < 0)
			return stream;
		error = hidvb_clone_get(ctx, decoder_index);
		if (error < 0)
			return error;
		error = hidvb_decoder_bind(decoder_index, stream, error,
			feed->pid, feed);
		if (error) {
			hidvb_clone_put(ctx, decoder_index);
			return error;
		}
	}
	if (!decoder || (feed->ts_type & TS_PACKET)) {
		error = hidvb_post_get(ctx);
		if (!error) {
			error = hidvb_channel_start(ctx, feed);
			if (error)
				hidvb_post_put(ctx);
		}
		if (error) {
			if (decoder) {
				hidvb_decoder_unbind(decoder_index, stream, feed);
				hidvb_clone_put(ctx, decoder_index);
			}
			return error;
		}
	} else {
		/* AVPLAY owns its A/V/PCR resources on the separate decoder demux. */
		feed->priv = feed;
	}
	ctx->active_feeds++;
	return 0;
}

static int hidvb_feed_stop(struct hidvb_dmx *ctx,
		struct dvb_demux_feed *feed)
{
	bool decoder = feed->type == DMX_TYPE_TS && (feed->ts_type & TS_DECODER);
	unsigned int decoder_index = hidvb_decoder_index(feed->pes_type);
	int error = 0;

	if (!feed->priv || !ctx->active_feeds)
		return -EINVAL;
	if (!decoder || (feed->ts_type & TS_PACKET)) {
		error = hidvb_channel_stop(feed);
		hidvb_post_put(ctx);
	} else
		feed->priv = NULL;
	if (decoder) {
		hidvb_decoder_unbind(decoder_index, hidvb_decoder_stream(feed->pes_type), feed);
		hidvb_clone_put(ctx, decoder_index);
	}
	ctx->active_feeds--;
	return error;
}

static int hidvb_submit(struct hidvb_dmx *ctx,
		struct hidvb_dmx_command *command)
{
	unsigned long flags;
	int result;

	mutex_lock(&ctx->submit_lock);
	if (command->operation != HIDVB_FEED_STOP &&
			command->operation != HIDVB_DVR_CLOSE &&
			command->operation != HIDVB_CA_EXECUTE &&
			command->operation != HIDVB_CA_SET && ctx->stopping) {
		mutex_unlock(&ctx->submit_lock);
		return -ESHUTDOWN;
	}
	init_completion(&command->done);
	spin_lock_irqsave(&ctx->command_lock, flags);
	ctx->pending = command;
	spin_unlock_irqrestore(&ctx->command_lock, flags);
	wake_up(&ctx->wake);
	/* Uninterruptible: the worker must finish using this stack command. */
	wait_for_completion(&command->done);
	result = command->result;
	mutex_unlock(&ctx->submit_lock);
	return result;
}

int hidvb_dmx_ca_execute(struct hidvb_dmx *ctx, unsigned int lease,
		int (*execute)(void *data, unsigned int sdk_demux, struct file *owner),
		void *data)
{
	struct hidvb_dmx_command command = {
		.operation = HIDVB_CA_EXECUTE, .source = lease,
		.execute = execute, .data_arg = data,
	};
	if (!ctx || !execute || lease > 2)
		return -EINVAL;
	return hidvb_submit(ctx, &command);
}

static int hidvb_start_feed(struct dvb_demux_feed *feed)
{
	struct hidvb_dmx_command command = {
		.feed = feed, .operation = HIDVB_FEED_START,
	};
	struct hidvb_dmx *ctx = feed->demux->priv;
	int error;

	if (feed->pid > 0x1fff)
		return -EOPNOTSUPP; /* PID 0x2000/full multiplex is not a POST channel. */
	if (feed->type == DMX_TYPE_TS) {
		if (!(feed->ts_type & (TS_DECODER | TS_PACKET)))
			return -EOPNOTSUPP;
	} else if (feed->type != DMX_TYPE_SEC) {
		return -EOPNOTSUPP;
	}
	error = hidvb_submit(ctx, &command);
	/* the source does not change while a feed runs */
	if (!error)
		hidvb_vtuner_pid(ctx->source, feed->pid, true);
	return error;
}

static int hidvb_stop_feed(struct dvb_demux_feed *feed)
{
	struct hidvb_dmx_command command = {
		.feed = feed, .operation = HIDVB_FEED_STOP,
	};
	struct hidvb_dmx *ctx = feed->demux->priv;
	int source = ctx->source, error = hidvb_submit(ctx, &command);

	/* -EINVAL: the feed was not running */
	if (error != -EINVAL)
		hidvb_vtuner_pid(source, feed->pid, false);
	return error;
}

static int hidvb_set_source(struct dmx_demux *demux, const dmx_source_t *source)
{
	struct dvb_demux *dvb = container_of(demux, struct dvb_demux, dmx);
	struct hidvb_dmx_command command = { .operation = HIDVB_SET_SOURCE };

	if (!source)
		return -EINVAL;
	if ((*source >= DMX_SOURCE_FRONT0 && *source < DMX_SOURCE_FRONT0 + HIDVB_DMX_INPUTS) ||
	    hidvb_vtuner_port(*source - DMX_SOURCE_FRONT0) >= 0)
		command.source = *source - DMX_SOURCE_FRONT0;
	else if (*source == HIDVB_DVR_SOURCE_BASE + ((struct hidvb_dmx *)dvb->priv)->logical_id)
		command.source = *source;
	else
		return -EOPNOTSUPP;
	return hidvb_submit(dvb->priv, &command);
}

static bool hidvb_poll_channel(struct hidvb_dmx *ctx,
		struct hidvb_pid_channel *channel)
{
	DMX_UserMsg_S messages[HIDVB_DMX_BATCH];
	HI_U32 count = 0, index;
	HI_S32 result;

	result = HI_DRV_DMX_AcquireBuf(channel->handle, HIDVB_DMX_BATCH,
		&count, messages, 0);
	if (result != HI_SUCCESS) {
		if (result != HI_ERR_DMX_NOAVAILABLE_DATA && result != HI_ERR_DMX_TIMEOUT)
			pr_err_ratelimited("hidvb: PID %#x acquire failed: %#x\n",
				channel->pid, result);
		return false;
	}
	if (!count)
		return false;
	if (count > HIDVB_DMX_BATCH) {
		pr_err("hidvb: invalid SDK descriptor count %u\n", count);
		channel->failed = true;
		return false;
	}
	for (index = 0; index < count; index++) {
		DMX_UserMsg_S *message = &messages[index];
		HI_U32 offset;
		const u8 *packet;

		/* The SDK returns physical/IOVA descriptors, never cast them to pointers. */
		if (message->u32BufStartAddr < channel->buffer.PhyAddr)
			goto invalid;
		offset = message->u32BufStartAddr - channel->buffer.PhyAddr;
		if (message->u32MsgLen != HIDVB_TS_SIZE ||
				offset > channel->buffer.Size - HIDVB_TS_SIZE)
			goto invalid;
		packet = channel->buffer.VirAddr + offset;
		if (packet[0] != 0x47 ||
				(((packet[1] & 0x1f) << 8) | packet[2]) != channel->pid)
			goto invalid;
		dvb_dmx_swfilter_packets(&ctx->demux, packet, 1);
		continue;
invalid:
		pr_err_ratelimited("hidvb: invalid POST descriptor for PID %#x\n",
			channel->pid);
		channel->failed = true;
	}
	/* Return exactly the original descriptors, including a rejected packet. */
	result = HI_DRV_DMX_ReleaseBuf(channel->handle, count, messages);
	if (result != HI_SUCCESS) {
		pr_err("hidvb: PID %#x release failed: %#x\n", channel->pid, result);
		channel->failed = true;
	}
	return true;
}

/* Caller holds hidvb_port_lock. Ports outlive their registering frontend while
 * another demux still uses them, so teardown cannot restore a live TSI format. */
static void hidvb_port_put(struct hidvb_input_port *port)
{
	if (port && --port->references == 0) {
		hidvb_ts_restore(&port->ts);
		memset(port, 0, sizeof(*port));
	}
}

static bool hidvb_port_matches(unsigned int demux, DMX_PORT_MODE_E expected_mode,
		unsigned int expected)
{
	DMX_PORT_MODE_E mode;
	HI_U32 port;
	return HI_DRV_DMX_GetPortId(demux, &mode, &port) == HI_SUCCESS &&
		mode == expected_mode && port == expected;
}

static HI_S32 hidvb_attach(unsigned int demux, DMX_PORT_MODE_E mode, unsigned int port)
{
	return mode == DMX_PORT_MODE_RAM ? HI_DRV_DMX_AttachRamPort(demux, port) :
		HI_DRV_DMX_AttachTunerPort(demux, port);
}

/* Caller holds hidvb_port_lock; only a successful attach reserves an SDK ID. */
static int hidvb_route_get(const void *owner, DMX_PORT_MODE_E mode, unsigned int port)
{
	unsigned int id;
	if (port == HIDVB_NO_PORT)
		return -ENODEV; /* frontend source on a board without tuner */
	for (id = 0; id < HIDVB_SDK_DEMUXES; id++) {
		DMX_PORT_MODE_E present_mode;
		HI_U32 present_port;
		HI_S32 result;
		if (hidvb_sdk_demux_owner[id])
			continue;
		result = HI_DRV_DMX_GetPortId(id, &present_mode, &present_port);
		if (result == HI_SUCCESS)
			continue; /* Foreign route is not ours to steal. */
		if (result != HI_ERR_DMX_NOATTACH_PORT)
			return hidvb_sdk_error(result);
		result = hidvb_attach(id, mode, port);
		if (result != HI_SUCCESS)
			return hidvb_sdk_error(result);
		hidvb_sdk_demux_owner[id] = owner;
		return id;
	}
	return -EBUSY;
}

static void hidvb_route_put(const void *owner, unsigned int id,
		DMX_PORT_MODE_E mode, unsigned int port)
{
	if (id >= HIDVB_SDK_DEMUXES || hidvb_sdk_demux_owner[id] != owner)
		return;
	if (hidvb_port_matches(id, mode, port) && HI_DRV_DMX_DetachPort(id) != HI_SUCCESS)
		pr_err("hidvb: SDK demux%u detach failed\n", id);
	/* A failed detach stays visible to GetPortId and prevents reallocation. */
	hidvb_sdk_demux_owner[id] = NULL;
}

static int hidvb_post_get(struct hidvb_dmx *ctx)
{
	int id;
	mutex_lock(&hidvb_port_lock);
	if (ctx->post_feeds) {
		id = hidvb_port_matches(ctx->demux_id, ctx->port_mode, ctx->raw_port) ? 0 : -EBUSY;
		if (!id)
			ctx->post_feeds++;
	} else {
		id = hidvb_route_get(ctx, ctx->port_mode, ctx->raw_port);
		if (id >= 0) {
			ctx->demux_id = id;
			ctx->attached = true;
			ctx->post_feeds = 1;
			id = 0;
		}
	}
	mutex_unlock(&hidvb_port_lock);
	return id;
}

static void hidvb_post_put(struct hidvb_dmx *ctx)
{
	mutex_lock(&hidvb_port_lock);
	if (ctx->post_feeds && --ctx->post_feeds == 0) {
		hidvb_route_put(ctx, ctx->demux_id, ctx->port_mode, ctx->raw_port);
		ctx->attached = false;
	}
	mutex_unlock(&hidvb_port_lock);
}

static int hidvb_clone_get(struct hidvb_dmx *ctx, unsigned int decoder)
{
	struct hidvb_decoder_route *route = &hidvb_decoder_routes[decoder];
	int id;
	mutex_lock(&hidvb_port_lock);
	if (route->feeds) {
		if (route->owner != ctx || !hidvb_port_matches(route->demux, route->mode, route->port))
			id = -EBUSY;
		else {
			route->feeds++;
			id = route->demux;
		}
	} else {
		id = hidvb_route_get(route, ctx->port_mode, ctx->raw_port);
		if (id >= 0) {
			route->owner = ctx;
			route->port = ctx->raw_port;
			route->mode = ctx->port_mode;
			route->demux = id;
			route->feeds = 1;
		}
	}
	mutex_unlock(&hidvb_port_lock);
	return id;
}

static void hidvb_clone_put(struct hidvb_dmx *ctx, unsigned int decoder)
{
	struct hidvb_decoder_route *route = &hidvb_decoder_routes[decoder];
	mutex_lock(&hidvb_port_lock);
	if (route->owner == ctx && route->feeds && --route->feeds == 0) {
		hidvb_route_put(route, route->demux, route->mode, route->port);
		memset(route, 0, sizeof(*route));
	}
	mutex_unlock(&hidvb_port_lock);
}

unsigned int hidvb_dmx_ca_routes(struct hidvb_dmx *ctx, unsigned int ids[5])
{
	unsigned int count = 0, decoder, index;
	mutex_lock(&hidvb_port_lock);
	if (ctx->attached)
		ids[count++] = ctx->demux_id;
	for (decoder = 0; decoder < ARRAY_SIZE(hidvb_decoder_routes); decoder++) {
		struct hidvb_decoder_route *route = &hidvb_decoder_routes[decoder];
		if (!route->feeds || route->owner != ctx)
			continue;
		for (index = 0; index < count; index++)
			if (ids[index] == route->demux)
				break;
		if (index == count && count < 5)
			ids[count++] = route->demux;
	}
	mutex_unlock(&hidvb_port_lock);
	return count;
}

static int hidvb_source_change(struct hidvb_dmx *ctx, unsigned int source)
{
	struct hidvb_input_port *next = NULL;
	DMX_PORT_MODE_E mode;
	unsigned int raw;
	int error = 0, vtuner = hidvb_vtuner_port(source);
	if (source >= HIDVB_DMX_INPUTS && source != HIDVB_DVR_SOURCE_BASE + ctx->logical_id &&
	    source != HIDVB_NO_SOURCE && vtuner < 0)
		return -EOPNOTSUPP;
	mutex_lock(&hidvb_port_lock);
	if (ctx->route_failed) {
		error = -EIO;
		goto out;
	}
	if (ctx->attached && !hidvb_port_matches(ctx->demux_id, ctx->port_mode, ctx->raw_port)) {
		error = -EBUSY;
		goto out;
	}
	if (source == ctx->source)
		goto out;
	if (ctx->active_feeds || ctx->post_feeds || ctx->writer_active) {
		error = -EBUSY;
		goto out;
	}
	if (vtuner >= 0) {
		/* the port and its buffer belong to the virtual tuner */
		mode = DMX_PORT_MODE_RAM;
		raw = vtuner;
	} else if (source < HIDVB_DMX_INPUTS || source == HIDVB_NO_SOURCE) {
		mode = DMX_PORT_MODE_TUNER;
		raw = HIDVB_NO_PORT;
		if (HIDVB_BOARD_TUNERS) {
			next = &hidvb_inputs[source];
			if (!next->advertised) {
				error = -ENODEV;
				goto out;
			}
			next->references++;
			raw = next->ts.raw;
		}
	} else {
		error = hidvb_ram_open(&ctx->ram, ctx->logical_id, &ctx->sdk_file);
		if (error)
			goto out;
		mode = DMX_PORT_MODE_RAM;
		raw = ctx->ram.port;
	}
	hidvb_port_put(ctx->route_port);
	ctx->route_port = next;
	ctx->port_mode = mode;
	ctx->raw_port = raw;
	ctx->source = source;
	if (source != HIDVB_DVR_SOURCE_BASE + ctx->logical_id)
		hidvb_ram_close(&ctx->ram);
out:
	mutex_unlock(&hidvb_port_lock);
	return error;
}

static int hidvb_sdk_start(struct hidvb_dmx *ctx)
{
	HI_UNF_DMX_CAPABILITY_S cap = {0};
	HI_S32 result;
	int error;
	mutex_lock(&hidvb_port_lock);
	result = HI_DRV_DMX_Open(&ctx->sdk_file);
	if (result != HI_SUCCESS) {
		error = hidvb_sdk_error(result);
		goto out;
	}
	ctx->sdk_open = true;
	if (HI_DRV_DMX_GetCapability(&cap) != HI_SUCCESS || cap.u32DmxNum < HIDVB_SDK_DEMUXES) {
		error = -ENODEV;
		goto out;
	}
	if (!HIDVB_BOARD_TUNERS) {
		/* The demux has no input until DMX_SET_SOURCE or a DVR write selects a memory port. */
		ctx->raw_port = HIDVB_NO_PORT;
		ctx->port_mode = DMX_PORT_MODE_TUNER;
		error = 0;
		goto out;
	}
	if (ctx->logical_id < HIDVB_DMX_INPUTS) {
		if (hidvb_inputs[ctx->logical_id].references) {
			error = -EBUSY;
			goto out;
		}
		ctx->home_port = &hidvb_inputs[ctx->logical_id];
		ctx->home_port->references = 1;
		error = hidvb_ts_prepare(&ctx->home_port->ts, ctx->tuner_port);
		if (error)
			goto out;
		ctx->home_port->advertised = true;
	}
	ctx->route_port = &hidvb_inputs[ctx->source];
	if (!ctx->route_port->advertised) {
		ctx->route_port = NULL;
		error = -ENODEV;
		goto out;
	}
	ctx->route_port->references++;
	ctx->raw_port = ctx->route_port->ts.raw;
	ctx->port_mode = DMX_PORT_MODE_TUNER;
	error = 0;
out:
	mutex_unlock(&hidvb_port_lock);
	return error;
}

static void hidvb_sdk_stop(struct hidvb_dmx *ctx)
{
	unsigned int index;
	for (index = 0; index < HIDVB_DMX_CHANNELS; index++)
		hidvb_channel_release(&ctx->channels[index]);
	mutex_lock(&hidvb_port_lock);
	if (ctx->home_port)
		ctx->home_port->advertised = false;
	if (ctx->attached)
		hidvb_route_put(ctx, ctx->demux_id, ctx->port_mode, ctx->raw_port);
	hidvb_ram_close(&ctx->ram);
	hidvb_port_put(ctx->route_port);
	hidvb_port_put(ctx->home_port);
	mutex_unlock(&hidvb_port_lock);
	if (ctx->sdk_open)
		HI_DRV_DMX_Close(&ctx->sdk_file);
}

static int hidvb_writer_start(struct hidvb_dmx *ctx)
{
	unsigned int original_source = ctx->source;
	int error;
	if (ctx->writer_active)
		return -EBUSY;
	error = hidvb_source_change(ctx, HIDVB_DVR_SOURCE_BASE + ctx->logical_id);
	if (error)
		return error;
	error = hidvb_ram_reset(&ctx->ram);
	if (!error)
		ctx->writer_active = true;
	else if (ctx->source != original_source && hidvb_source_change(ctx, original_source))
		pr_err("hidvb: DVR%u open route rollback failed\n", ctx->logical_id);
	return error;
}

static int hidvb_ca_command(struct hidvb_dmx *ctx, struct hidvb_dmx_command *cmd)
{
	bool acquired = false;
	int result;
	if (ctx->stopping && cmd->source != 2)
		return -ESHUTDOWN;
	if (cmd->source == 1 && !ctx->ca_lease) {
		result = hidvb_post_get(ctx);
		if (result)
			return result;
		ctx->ca_lease = acquired = true;
	}
	result = cmd->execute(cmd->data_arg, ctx->attached ? ctx->demux_id : UINT_MAX,
		&ctx->sdk_file);
	if (ctx->ca_lease && ((acquired && result) || (cmd->source == 2 && !result))) {
		ctx->ca_lease = false;
		hidvb_post_put(ctx);
	}
	return result;
}

static int hidvb_dmx_thread(void *data)
{
	struct hidvb_dmx *ctx = data;

	ctx->init_result = hidvb_sdk_start(ctx);
	complete(&ctx->ready);
	if (ctx->init_result) {
		wait_event(ctx->wake, kthread_should_stop());
		goto out;
	}
	while (!kthread_should_stop()) {
		struct hidvb_dmx_command *command;
		unsigned long flags;
		unsigned int index;
		bool received = false;

		spin_lock_irqsave(&ctx->command_lock, flags);
		command = ctx->pending;
		ctx->pending = NULL;
		spin_unlock_irqrestore(&ctx->command_lock, flags);
		if (command) {
			switch (command->operation) {
			case HIDVB_FEED_START:
				command->result = hidvb_feed_start(ctx, command->feed);
				break;
			case HIDVB_FEED_STOP:
				command->result = hidvb_feed_stop(ctx, command->feed);
				break;
			case HIDVB_SET_SOURCE:
				command->result = hidvb_source_change(ctx, command->source);
				break;
			case HIDVB_DVR_OPEN:
				command->result = hidvb_writer_start(ctx);
				break;
			case HIDVB_DVR_CLOSE:
				ctx->writer_active = false;
				command->result = hidvb_ram_reset(&ctx->ram);
				break;
			case HIDVB_DVR_WRITE:
				command->result = ctx->writer_active ?
					hidvb_ram_write(&ctx->ram, command->data, command->length) : -EBADF;
				break;
			case HIDVB_CA_EXECUTE:
				command->result = hidvb_ca_command(ctx, command);
				break;
			case HIDVB_CA_SET:
				ctx->ca = command->data_arg;
				command->result = 0;
				break;
			}
			complete(&command->done);
		}
		if (ctx->writer_active) {
			int space = hidvb_ram_space(&ctx->ram);
			WRITE_ONCE(ctx->writable, space);
			if (space)
				wake_up_interruptible(&ctx->write_wait);
		}
		if (ctx->ca && time_after_eq(jiffies, ctx->ca_next_poll)) {
			hidvb_ca_reconcile(ctx->ca);
			ctx->ca_next_poll = jiffies + msecs_to_jiffies(100);
		}
		for (index = 0; index < HIDVB_DMX_CHANNELS; index++) {
			struct hidvb_pid_channel *channel = &ctx->channels[index];

			if (channel->users && !channel->failed)
				received |= hidvb_poll_channel(ctx, channel);
		}
		if (!received)
			wait_event_interruptible_timeout(ctx->wake,
				kthread_should_stop() || READ_ONCE(ctx->pending),
				msecs_to_jiffies(5));
		cond_resched();
	}
out:
	hidvb_sdk_stop(ctx);
	return 0;
}

static struct hidvb_dmx *hidvb_dvr_context(struct file *file)
{
	struct dvb_device *device = file->private_data;
	struct dmxdev *dmxdev = device->priv;
	return container_of(dmxdev, struct hidvb_dmx, dmxdev);
}

static int hidvb_dvr_open(struct inode *inode, struct file *file)
{
	struct hidvb_dmx *ctx = hidvb_dvr_context(file);
	struct dvb_device *device = file->private_data;
	struct hidvb_dmx_command command = { .operation = HIDVB_DVR_OPEN };
	int result;
	if ((file->f_flags & O_ACCMODE) == O_RDONLY)
		return ctx->legacy_dvr_fops->open(inode, file);
	if ((file->f_flags & O_ACCMODE) != O_WRONLY)
		return -EOPNOTSUPP;
	if (file->f_flags & O_NONBLOCK) {
		if (!mutex_trylock(&ctx->writer_lock))
			return -EAGAIN;
	} else if (mutex_lock_interruptible(&ctx->writer_lock))
		return -ERESTARTSYS;
	mutex_lock(&ctx->dmxdev.mutex);
	if (ctx->dmxdev.exit || READ_ONCE(ctx->stopping))
		result = -ENODEV;
	else if (ctx->writer)
		result = -EBUSY;
	else {
		result = hidvb_submit(ctx, &command);
		if (!result) {
			ctx->writer = file;
			device->users++;
		}
	}
	mutex_unlock(&ctx->dmxdev.mutex);
	mutex_unlock(&ctx->writer_lock);
	return result;
}

static int hidvb_dvr_release(struct inode *inode, struct file *file)
{
	struct hidvb_dmx *ctx = hidvb_dvr_context(file);
	struct dvb_device *device = file->private_data;
	struct hidvb_dmx_command command = { .operation = HIDVB_DVR_CLOSE };
	if ((file->f_flags & O_ACCMODE) == O_RDONLY)
		return ctx->legacy_dvr_fops->release(inode, file);
	mutex_lock(&ctx->writer_lock);
	mutex_lock(&ctx->dmxdev.mutex);
	if (ctx->writer == file) {
		if (hidvb_submit(ctx, &command))
			pr_warn("hidvb: DVR%u close reset failed\n", ctx->demux_id);
		ctx->writer = NULL;
		WRITE_ONCE(ctx->writable, 0);
		device->users--;
		if (device->users == 1 && ctx->dmxdev.exit)
			wake_up(&device->wait_queue);
	}
	mutex_unlock(&ctx->dmxdev.mutex);
	mutex_unlock(&ctx->writer_lock);
	return 0;
}

static ssize_t hidvb_dvr_write(struct file *file, const char __user *buffer,
		size_t count, loff_t *position)
{
	struct hidvb_dmx *ctx = hidvb_dvr_context(file);
	struct hidvb_dmx_command command = { .operation = HIDVB_DVR_WRITE };
	size_t copied, consumed = 0, chunk = min_t(size_t, count, HIDVB_DVR_CHUNK);
	int error = 0;
	if (!count)
		return 0;
	if (file->f_flags & O_NONBLOCK) {
		if (!mutex_trylock(&ctx->writer_lock))
			return -EAGAIN;
	} else if (mutex_lock_interruptible(&ctx->writer_lock))
		return -ERESTARTSYS;
	if (ctx->writer != file) {
		error = -EBADF;
		goto out;
	}
	copied = chunk - copy_from_user(ctx->write_buffer, buffer, chunk);
	if (!copied) {
		error = -EFAULT;
		goto out;
	}
	while (consumed < copied) {
		if (READ_ONCE(ctx->stopping) || ctx->dmxdev.exit) {
			error = -ESHUTDOWN;
			break;
		}
		if (signal_pending(current)) {
			error = -ERESTARTSYS;
			break;
		}
		command.data = ctx->write_buffer + consumed;
		command.length = copied - consumed;
		error = hidvb_submit(ctx, &command);
		if (error > 0) {
			consumed += error;
			continue;
		}
		if (error != -EAGAIN || (file->f_flags & O_NONBLOCK) || consumed)
			break;
		/* GetTSBuffer(timeout=0) never stalls the owner thread: it keeps
		 * servicing POST readers and stop commands while hardware drains. */
		if (wait_event_interruptible_timeout(ctx->write_wait,
				READ_ONCE(ctx->stopping) || READ_ONCE(ctx->writable) < 0,
				msecs_to_jiffies(5)) < 0) {
			error = -ERESTARTSYS;
			break;
		}
	}
out:
	mutex_unlock(&ctx->writer_lock);
	return consumed ? (ssize_t)consumed : error;
}

static unsigned int hidvb_dvr_poll(struct file *file, poll_table *wait)
{
	struct hidvb_dmx *ctx = hidvb_dvr_context(file);
	int space;
	if ((file->f_flags & O_ACCMODE) == O_RDONLY)
		return ctx->legacy_dvr_fops->poll(file, wait);
	poll_wait(file, &ctx->write_wait, wait);
	if (READ_ONCE(ctx->stopping) || ctx->dmxdev.exit)
		return POLLERR | POLLHUP;
	space = READ_ONCE(ctx->writable);
	return space < 0 ? POLLERR : space > 0 ? POLLOUT | POLLWRNORM : 0;
}

static long hidvb_dvr_ioctl(struct file *file, unsigned int cmd, unsigned long arg)
{
	struct hidvb_dmx *ctx = hidvb_dvr_context(file);
	if ((file->f_flags & O_ACCMODE) == O_RDONLY)
		return ctx->legacy_dvr_fops->unlocked_ioctl(file, cmd, arg);
	/* The core's buffer-size ioctl only changes its READ ring. */
	return -ENOTTY;
}

static int hidvb_dvr_install(struct hidvb_dmx *ctx)
{
	struct file_operations *fops;
	ctx->write_buffer = vmalloc(HIDVB_DVR_CHUNK);
	if (!ctx->write_buffer)
		return -ENOMEM;
	ctx->legacy_dvr_fops = ctx->dmxdev.dvr_dvbdev->fops;
	fops = kmemdup(ctx->legacy_dvr_fops, sizeof(*fops), GFP_KERNEL);
	if (!fops) {
		ctx->legacy_dvr_fops = NULL;
		vfree(ctx->write_buffer);
		ctx->write_buffer = NULL;
		return -ENOMEM;
	}
	fops->owner = THIS_MODULE;
	fops->open = hidvb_dvr_open;
	fops->release = hidvb_dvr_release;
	fops->write = hidvb_dvr_write;
	fops->poll = hidvb_dvr_poll;
	fops->unlocked_ioctl = hidvb_dvr_ioctl;
	fops->llseek = no_llseek;
	/* dvb_register_device allocated the original table. Keep it alive for
	 * early readers; the replacement is freed by dvb_unregister_device.
	 * demux->write remains NULL, so early core WRONLY opens stay rejected. */
	smp_wmb();
	WRITE_ONCE(ctx->dmxdev.dvr_dvbdev->fops, fops);
	return 0;
}

int hidvb_dmx_create(struct dvb_adapter *adapter, unsigned int demux_id,
		unsigned int tuner_port, struct hidvb_dmx **out)
{
	struct hidvb_dmx *ctx;
	struct hidvb_ca *ca = NULL;
	struct hidvb_dmx_command ca_connect = { .operation = HIDVB_CA_SET };
	unsigned int index;
	int error;

	if (!adapter || !out || demux_id >= HIDVB_LINUX_DEMUXES)
		return -EINVAL;
	*out = NULL;
	ctx = kzalloc(sizeof(*ctx), GFP_KERNEL);
	if (!ctx)
		return -ENOMEM;
	ctx->logical_id = demux_id;
	ctx->demux_id = UINT_MAX;
	ctx->tuner_port = tuner_port;
	ctx->source = !HIDVB_BOARD_TUNERS ? HIDVB_NO_SOURCE : demux_id < HIDVB_DMX_INPUTS ? demux_id : 0;
	ctx->port_mode = DMX_PORT_MODE_TUNER;
	mutex_init(&ctx->submit_lock);
	mutex_init(&ctx->writer_lock);
	init_waitqueue_head(&ctx->write_wait);
	spin_lock_init(&ctx->command_lock);
	init_waitqueue_head(&ctx->wake);
	init_completion(&ctx->ready);
	ctx->demux.priv = ctx;
	ctx->demux.filternum = HIDVB_DMX_FEEDS;
	ctx->demux.feednum = HIDVB_DMX_FEEDS;
	ctx->demux.start_feed = hidvb_start_feed;
	ctx->demux.stop_feed = hidvb_stop_feed;
	ctx->demux.dmx.capabilities = DMX_TS_FILTERING | DMX_SECTION_FILTERING;
	error = dvb_dmx_init(&ctx->demux);
	if (error)
		goto free_ctx;
	/* The target 4.4 DVB core vmallocs feeds and initializes only state/index.
	 * priv belongs to the driver and must be initialized before start_feed. */
	for (index = 0; index < ctx->demux.feednum; index++)
		ctx->demux.feed[index].priv = NULL;
	ctx->demux.dmx.write = NULL; /* Only the safe module-local DVR fops can inject. */
	ctx->demux.dmx.set_source = hidvb_set_source;
	ctx->frontend.source = DMX_FRONTEND_0;
	error = ctx->demux.dmx.add_frontend(&ctx->demux.dmx, &ctx->frontend);
	if (error)
		goto release_demux;
	error = ctx->demux.dmx.connect_frontend(&ctx->demux.dmx, &ctx->frontend);
	if (error)
		goto remove_frontend;
	ctx->thread = kthread_run(hidvb_dmx_thread, ctx, "hidvb-dmx%u", demux_id);
	if (IS_ERR(ctx->thread)) {
		error = PTR_ERR(ctx->thread);
		goto disconnect;
	}
	wait_for_completion(&ctx->ready);
	error = ctx->init_result;
	if (error)
		goto stop_thread;
	ctx->dmxdev.filternum = HIDVB_DMX_FEEDS;
	/* Core writer polling assumes OEM hi_chan; install safe private fops below. */
	ctx->dmxdev.capabilities = 0;
	ctx->dmxdev.demux = &ctx->demux.dmx;
	error = dvb_dmxdev_init(&ctx->dmxdev, adapter);
	if (error)
		goto stop_thread;
	/* This kernel's dmxdev_init does not propagate dvb_register_device errors. */
	if (!ctx->dmxdev.dvbdev || !ctx->dmxdev.dvr_dvbdev) {
		mutex_lock(&ctx->submit_lock);
		ctx->stopping = true;
		mutex_unlock(&ctx->submit_lock);
		ctx->dmxdev.exit = 1;
		if (ctx->dmxdev.dvbdev)
			wait_event(ctx->dmxdev.dvbdev->wait_queue,
				ctx->dmxdev.dvbdev->users == 1);
		if (ctx->dmxdev.dvr_dvbdev)
			wait_event(ctx->dmxdev.dvr_dvbdev->wait_queue,
				ctx->dmxdev.dvr_dvbdev->users == 1);
		if (ctx->dmxdev.dvbdev)
			dvb_unregister_device(ctx->dmxdev.dvbdev);
		if (ctx->dmxdev.dvr_dvbdev)
			dvb_unregister_device(ctx->dmxdev.dvr_dvbdev);
		vfree(ctx->dmxdev.filter);
		ctx->demux.dmx.close(&ctx->demux.dmx);
		error = -ENODEV;
		goto stop_thread;
	}
	error = hidvb_dvr_install(ctx);
	if (error) {
		dvb_dmxdev_release(&ctx->dmxdev);
		goto stop_thread;
	}
	error = dvb_net_init(adapter, &ctx->net, &ctx->demux.dmx);
	if (error) {
		dvb_dmxdev_release(&ctx->dmxdev);
		kfree(ctx->legacy_dvr_fops);
		vfree(ctx->write_buffer);
		goto stop_thread;
	}
	ctx->net_registered = true;
	error = hidvb_ca_create(adapter, ctx->logical_id, ctx, &ca);
	if (error) {
		dvb_net_release(&ctx->net);
		dvb_dmxdev_release(&ctx->dmxdev);
		kfree(ctx->legacy_dvr_fops);
		vfree(ctx->write_buffer);
		goto stop_thread;
	}
	ca_connect.data_arg = ca;
	hidvb_submit(ctx, &ca_connect);
	*out = ctx;
	return 0;
stop_thread:
	kthread_stop(ctx->thread);
disconnect:
	ctx->demux.dmx.disconnect_frontend(&ctx->demux.dmx);
remove_frontend:
	ctx->demux.dmx.remove_frontend(&ctx->demux.dmx, &ctx->frontend);
release_demux:
	dvb_dmx_release(&ctx->demux);
free_ctx:
	kfree(ctx);
	return error;
}

void hidvb_dmx_destroy(struct hidvb_dmx *ctx)
{
	struct hidvb_ca *ca;
	struct hidvb_dmx_command ca_disconnect = { .operation = HIDVB_CA_SET };
	if (!ctx)
		return;
	ca = ctx->ca;
	mutex_lock(&ctx->submit_lock);
	ctx->stopping = true;
	mutex_unlock(&ctx->submit_lock);
	wake_up_interruptible(&ctx->write_wait);
	hidvb_submit(ctx, &ca_disconnect);
	if (ca)
		hidvb_ca_destroy(ca);
	if (ctx->net_registered)
		dvb_net_release(&ctx->net);
	/* Allow stop_feed while dmxdev waits for existing users to close. */
	dvb_dmxdev_release(&ctx->dmxdev);
	kfree(ctx->legacy_dvr_fops);
	vfree(ctx->write_buffer);
	kthread_stop(ctx->thread);
	ctx->demux.dmx.disconnect_frontend(&ctx->demux.dmx);
	ctx->demux.dmx.remove_frontend(&ctx->demux.dmx, &ctx->frontend);
	dvb_dmx_release(&ctx->demux);
	kfree(ctx);
}

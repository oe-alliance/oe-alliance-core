/* SPDX-License-Identifier: GPL-2.0-or-later */
#define _POSIX_C_SOURCE 200809L
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <time.h>
#include <unistd.h>
#include "sdk_display.h"
#include "sdk_session.h"
#include "sdk_encoder.h"
#include "sdk_settings.h"
#include "pes.h"
#include "bcmv.h"

static volatile sig_atomic_t running = 1;
static void stop(int number) { (void)number; running = 0; }
/* one picture at 25 Hz */
#define POSITION_MS 40

struct reader {
	int fd;
	struct reader_display display;
	struct reader_settings settings;
	struct reader_session sessions[HIDVB_DECODER_COUNT];
	struct hidvb_decoder_state state[HIDVB_DECODER_COUNT];
	struct reader_pes parser[HIDVB_DECODER_COUNT][2];
	struct reader_feed feed[HIDVB_DECODER_COUNT][2];
	struct reader_vc1_frames vc1[HIDVB_DECODER_COUNT];
	int codec_error[HIDVB_DECODER_COUNT];
	int data_error[HIDVB_DECODER_COUNT][2];
	unsigned char *still[HIDVB_DECODER_COUNT];
	size_t still_used[HIDVB_DECODER_COUNT];
};
static void report_error(struct reader *r, unsigned decoder, int error)
{
	struct hidvb_reader_status status;
	unsigned i;
	fprintf(stderr, "reader decoder=%u error=%d hex=0x%08x\n", decoder, error, (unsigned)error);
	for (i = 0; i < 2; i++) {
		memset(&status, 0, sizeof(status)); status.version = HIDVB_ABI_VERSION; status.size = sizeof(status);
		status.decoder = decoder; status.valid = HIDVB_STATUS_ERROR; status.stream = i;
		status.epoch = r->state[decoder].stream[i].epoch; status.error = error;
		if (ioctl(r->fd, HIDVB_READER_REPORT_STATUS, &status) < 0 && errno != ESTALE) perror("REPORT_ERROR");
	}
}
static void display_status(struct reader *r)
{
	struct hidvb_reader_status status;
	memset(&status, 0, sizeof(status)); status.version = HIDVB_ABI_VERSION; status.size = sizeof(status);
	status.valid = HIDVB_STATUS_DISPLAY; status.stream = HIDVB_STREAM_ALL;
	status.display_mode_current = r->display.current_mode; status.hdmi_connected = r->display.connected;
	status.supported_modes = r->display.supported_modes;
	if (ioctl(r->fd, HIDVB_READER_REPORT_STATUS, &status) < 0) perror("REPORT_DISPLAY");
}
static int same_controls(const struct hidvb_decoder_state *a, const struct hidvb_decoder_state *b)
{
	unsigned i;
	for (i = 0; i < 2; i++) {
		const struct hidvb_stream_state *x = &a->stream[i], *y = &b->stream[i];
		if (x->source != y->source || x->play_state != y->play_state || x->codec != y->codec ||
		    x->demux_id != y->demux_id || x->pid != y->pid || x->epoch != y->epoch || x->flags != y->flags ||
		    x->codec_data_generation != y->codec_data_generation) return 0;
	}
	return a->pcr_demux_id == b->pcr_demux_id && a->pcr_pid == b->pcr_pid && a->mute == b->mute &&
		a->volume_left == b->volume_left && a->volume_right == b->volume_right && a->av_sync == b->av_sync &&
		a->channel_select == b->channel_select && a->audio_bypass == b->audio_bypass && a->video_blank == b->video_blank &&
		a->speed == b->speed && a->window_enabled == b->window_enabled && a->window_zorder == b->window_zorder &&
		a->fallback_framerate == b->fallback_framerate && !memcmp(&a->window, &b->window, sizeof(a->window));
}
static int update_state(struct reader *r, const struct hidvb_decoder_state *state)
{
	unsigned i, n = state->decoder;
	int changed, result;
	if (state->version != HIDVB_ABI_VERSION || state->size != sizeof(*state) || n >= HIDVB_DECODER_COUNT) return -EPROTO;
	if (state->sequence < r->state[n].sequence) return 0;
	if (state->stream[0].codec_data_generation != r->state[n].stream[0].codec_data_generation) {
		result = reader_session_fetch_codec_data(&r->sessions[n], r->fd, state);
		if (result == -ESTALE) return 0; /* GET_STATE again; never mix blob generations. */
		r->codec_error[n] = result;
		if (result) reader_session_codec_data(&r->sessions[n], state->stream[0].codec,
			state->stream[0].codec_data_generation, NULL, 0);
	}
	changed = !same_controls(&r->state[n], state);
	for (i = 0; i < 2; i++) if (r->state[n].stream[i].epoch != state->stream[i].epoch) {
		reader_pes_reset(&r->parser[n][i]); r->data_error[n][i] = 0;
		if (!i) { free(r->still[n]); r->still[n] = NULL; r->still_used[n] = 0; reader_vc1_reset(&r->vc1[n]); }
	}
	r->state[n] = *state;
	if (!n && state->display_mode_request && state->display_mode_request != r->display.current_mode) {
		result = reader_display_mode(&r->display, state->display_mode_request); display_status(r);
		if (result) report_error(r, n, result);
		else for (i = 0; i < HIDVB_DECODER_COUNT; i++) {
			result = reader_session_geometry(&r->sessions[i]); if (result) report_error(r, i, result);
		}
	}
	if (changed) {
		result = reader_session_apply(&r->sessions[n], state); report_error(r, n, result ? result : r->codec_error[n]);
		for (i = 0; i < HIDVB_DECODER_COUNT; i++)
			if (i != n && r->sessions[i].window_refused && r->sessions[i].window_created && !reader_session_geometry(&r->sessions[i]))
				report_error(r, i, r->codec_error[i]);
		reader_settings_poll(&r->settings, r->fd, &r->display, r->sessions, HIDVB_DECODER_COUNT);
	}
	return 0;
}
static int refresh_state(struct reader *r)
{
	unsigned n;
	for (n = 0; n < HIDVB_DECODER_COUNT; n++) {
		struct hidvb_decoder_state state;
		int result;
		memset(&state, 0, sizeof(state)); state.version = HIDVB_ABI_VERSION; state.decoder = n;
		if (ioctl(r->fd, HIDVB_READER_GET_STATE, &state) < 0) return -errno;
		result = update_state(r, &state); if (result) return result;
	}
	return 0;
}
static int receive_data(struct reader *r, const struct hidvb_reader_record *header, const unsigned char *data)
{
	unsigned n = header->decoder, stream = header->stream;
	if (n >= HIDVB_DECODER_COUNT || stream > 1) return -EPROTO;
	if (header->epoch != r->state[n].stream[stream].epoch) return 0;
	if (!stream && r->codec_error[n]) return 0;
	if (header->flags & HIDVB_DATA_STILL) {
		int result;
		if (stream || !(r->state[n].stream[0].flags & HIDVB_STREAM_STILL)) return -EPROTO;
		if (header->payload_size > HIDVB_QUEUE_BYTES - r->still_used[n]) return -EMSGSIZE;
		if (!r->still[n]) { r->still[n] = malloc(HIDVB_QUEUE_BYTES); if (!r->still[n]) return -ENOMEM; }
		memcpy(r->still[n] + r->still_used[n], data, header->payload_size); r->still_used[n] += header->payload_size;
		if (!(header->flags & HIDVB_DATA_END)) return 0;
		result = reader_session_still(&r->sessions[n], r->still[n], r->still_used[n]);
		free(r->still[n]); r->still[n] = NULL; r->still_used[n] = 0;
		if (result) report_error(r, n, result);
		return 0;
	}
	if (!stream && (r->state[n].stream[0].codec == 5 || reader_bcmv_codec(r->state[n].stream[0].codec)))
		return reader_vc1_append(&r->vc1[n], data, header->payload_size);
	return reader_pes_append(&r->parser[n][stream], data, header->payload_size,
		(header->flags & HIDVB_DATA_PTS_VALID) ? header->pts90k : READER_NO_PTS);
}
int main(int argc, char **argv)
{
	static struct reader reader;
	union { struct hidvb_reader_record align; unsigned char bytes[sizeof(struct hidvb_reader_record) + HIDVB_MAX_PAYLOAD]; } record;
	const char *device = "/dev/hidvb-reader";
	unsigned mode = HIDVB_MODE_1080P50, i, n;
	struct timespec delay = {0, 10000000}, last_status = {0, 0}, last_position = {0, 0};
	int result = 0, runtime_initialized = 0, playing = 0;
	for (i = 1; i < (unsigned)argc; i++) {
		if (!strcmp(argv[i], "--mode") && i + 1 < (unsigned)argc) mode = reader_display_parse_mode(argv[++i]);
		else if (!strcmp(argv[i], "--device") && i + 1 < (unsigned)argc) device = argv[++i];
		else { fprintf(stderr, "usage: %s [--mode MODE] [--device /dev/hidvb-reader]\n", argv[0]); return strcmp(argv[i], "--help") ? 2 : 0; }
	}
	if (!mode) return 2;
	signal(SIGINT, stop); signal(SIGTERM, stop); reader_settings_init(&reader.settings);
	reader.fd = open(device, O_RDWR | O_NONBLOCK | O_CLOEXEC);
	if (reader.fd < 0) { perror(device); return 1; }
	reader_board_identity(reader.fd);
	result = reader_display_init(&reader.display, mode); if (result) goto finish;
	display_status(&reader); runtime_initialized = 1;
	result = reader_runtime_init(); if (result) goto finish;
	for (n = 0; n < HIDVB_DECODER_COUNT; n++) {
		reader_session_init(&reader.sessions[n], n);
		for (i = 0; i < 2; i++) { reader_pes_reset(&reader.parser[n][i]); reader.feed[n][i].session = &reader.sessions[n]; reader.feed[n][i].stream = i; }
	}
	result = refresh_state(&reader);
	while (!result && running) {
		struct pollfd descriptor = {reader.fd, POLLIN, 0}; struct timespec now; int blocked = 0;
		clock_gettime(CLOCK_MONOTONIC, &now);
		if ((now.tv_sec - last_position.tv_sec) * 1000 + (now.tv_nsec - last_position.tv_nsec) / 1000000 >= POSITION_MS) {
			for (n = playing = 0; n < HIDVB_DECODER_COUNT; n++)
				playing |= reader_session_position(&reader.sessions[n], reader.fd);
			last_position = now;
		}
		if ((now.tv_sec - last_status.tv_sec) * 1000 + (now.tv_nsec - last_status.tv_nsec) / 1000000 >= 250) {
			int display_result = reader_display_poll(&reader.display);
			if (display_result) report_error(&reader, 0, display_result);
			if (reader_display_osd(&reader.display) == 1)
				for (n = 0; n < HIDVB_DECODER_COUNT; n++) (void)reader_session_geometry(&reader.sessions[n]);
			display_status(&reader);
			reader_settings_poll(&reader.settings, reader.fd, &reader.display, reader.sessions, HIDVB_DECODER_COUNT);
			for (n = 0; n < HIDVB_DECODER_COUNT; n++) {
				reader_session_status(&reader.sessions[n], reader.fd);
				if (n == 2 || n == 3) reader_encoder_poll(n, reader.fd, &reader.sessions[n]);
			}
			if (!READER_HDR_ABI_SF8008) {
				if (reader.sessions[0].gamma_reported && reader.sessions[0].gamma <= 3)
					reader.display.hdr_source = reader.sessions[0].gamma;
				for (n = reader.display.windows = 0; n < HIDVB_DECODER_COUNT; n++)
					reader.display.windows += reader.sessions[n].window_created && !reader.sessions[n].window_virtual &&
						reader.sessions[n].state.window_enabled;
				(void)reader_display_hdr(&reader.display);
			}
			last_status = now;
		}
		result = refresh_state(&reader); if (result) break;
		for (n = 0; n < HIDVB_DECODER_COUNT; n++) for (i = 0; i < 2; i++) {
			unsigned codec = i ? 0 : reader.state[n].stream[0].codec;
			int drain = codec == 5 ?
				reader_vc1_drain(&reader.vc1[n], reader_session_feed, &reader.feed[n][i]) :
				reader_bcmv_codec(codec) ?
				reader_bcmv_drain(&reader.vc1[n], codec, reader_session_feed, &reader.feed[n][i]) :
				reader_pes_drain(&reader.parser[n][i], reader_session_feed, &reader.feed[n][i]);
			if (drain == -EAGAIN) blocked = 1;
			else if (drain) { if (reader.data_error[n][i] != drain) report_error(&reader, n, drain); reader.data_error[n][i] = drain; reader_pes_reset(&reader.parser[n][i]); if (!i) reader_vc1_reset(&reader.vc1[n]); }
		}
		if (blocked) { nanosleep(&delay, NULL); continue; }
		result = poll(&descriptor, 1, playing ? POSITION_MS : 250);
		if (result < 0) { if (errno == EINTR) { result = 0; continue; } result = -errno; break; }
		if (!result) continue;
		if (descriptor.revents & (POLLHUP | POLLERR | POLLNVAL)) { result = -ENODEV; break; }
		if (descriptor.revents & POLLIN) {
			struct hidvb_reader_record *header = &record.align;
			ssize_t count = read(reader.fd, record.bytes, sizeof(record)); result = 0;
			if (count < 0) { if (errno == EAGAIN || errno == EINTR) continue; result = -errno; break; }
			if ((size_t)count < sizeof(*header) || header->magic != HIDVB_RECORD_MAGIC || header->version != HIDVB_ABI_VERSION ||
			    header->header_size != sizeof(*header) || header->payload_size != (size_t)count - sizeof(*header) || header->decoder >= HIDVB_DECODER_COUNT) { result = -EPROTO; break; }
			if (header->kind == HIDVB_RECORD_STATE) {
				struct hidvb_decoder_state state;
				if (header->payload_size != sizeof(state)) { result = -EPROTO; break; }
				memcpy(&state, record.bytes + sizeof(*header), sizeof(state));
				result = state.decoder != header->decoder ? -EPROTO : update_state(&reader, &state);
			} else if (header->kind == HIDVB_RECORD_DATA) result = receive_data(&reader, header, record.bytes + sizeof(*header));
			else result = -EPROTO;
		}
	}
finish:
	if (result) report_error(&reader, 0, result);
	reader_settings_close(&reader.settings);
	if (runtime_initialized) {
		for (n = 0; n < HIDVB_DECODER_COUNT; n++) { reader_session_close(&reader.sessions[n]); free(reader.still[n]); reader_vc1_reset(&reader.vc1[n]); }
		reader_runtime_close();
	}
	reader_display_close(&reader.display); close(reader.fd); return result ? 1 : 0;
}

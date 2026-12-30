/* SPDX-License-Identifier: GPL-2.0-or-later */
/* The mixed sound of the box as an ALSA capture device, for Bluetooth. Enigma2 switches it with
 * /proc/stb/audio/btaudio. The other end is BTAudioConnect of the BTDevicesManager plugin, it runs
 * "arecord | aplay -D bluetooth" with the sound card Loopback. This is snd-aloop: what is
 * played to its device 1 can be recorded from device 0. */
#define _GNU_SOURCE
#include <alsa/asoundlib.h>
#include <errno.h>
#include <pthread.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include "hi_unf_sound.h"
#include "sdk_btaudio.h"
#include "sdk_display.h"

#define DEVICE "hw:CARD=Loopback,DEV=1"
#define RATE 48000
#define PERIOD 1024
/* samples in the loop: 43 ms after a start, 85 ms at most. The two clocks are not the same. */
#define FILL 2048
#define FILL_MAX 4096

static struct {
	pthread_t thread;
	volatile int run;
	int on;
	HI_HANDLE cast;
	snd_pcm_t *pcm;
	volatile float gain;	/* 0..1 */
	float now;
} bt = { .gain = 1 };

static int open_loop(void)
{
	snd_pcm_hw_params_t *hw;
	snd_pcm_uframes_t period = PERIOD, buffer = FILL_MAX + 2 * PERIOD;
	int result = snd_pcm_open(&bt.pcm, DEVICE, SND_PCM_STREAM_PLAYBACK, SND_PCM_NONBLOCK);

	if (result < 0) { bt.pcm = NULL; return result; }
	snd_pcm_hw_params_alloca(&hw);
	if ((result = snd_pcm_hw_params_any(bt.pcm, hw)) >= 0 &&
	    (result = snd_pcm_hw_params_set_access(bt.pcm, hw, SND_PCM_ACCESS_RW_INTERLEAVED)) >= 0 &&
	    (result = snd_pcm_hw_params_set_format(bt.pcm, hw, SND_PCM_FORMAT_S16_LE)) >= 0 &&
	    (result = snd_pcm_hw_params_set_channels(bt.pcm, hw, 2)) >= 0 &&
	    (result = snd_pcm_hw_params_set_rate(bt.pcm, hw, RATE, 0)) >= 0 &&
	    (result = snd_pcm_hw_params_set_period_size_near(bt.pcm, hw, &period, NULL)) >= 0 &&
	    (result = snd_pcm_hw_params_set_buffer_size_near(bt.pcm, hw, &buffer)) >= 0 &&
	    (result = snd_pcm_hw_params(bt.pcm, hw)) >= 0)
		return 0;
	snd_pcm_close(bt.pcm);
	bt.pcm = NULL;
	return result;
}

/* over 20 ms, otherwise each change is a click */
static void fade(short *data, unsigned samples)
{
	const float step = 1.0f / (RATE / 50);
	const float gain = bt.gain;

	while (samples--) {
		if (bt.now < gain) bt.now = bt.now + step > gain ? gain : bt.now + step;
		else if (bt.now > gain) bt.now = bt.now - step < gain ? gain : bt.now - step;
		*data = *data * bt.now; data++;
		*data = *data * bt.now; data++;
	}
}

static void play(const short *data, snd_pcm_uframes_t samples)
{
	static const short silence[FILL * 2];
	snd_pcm_sframes_t delay = 0;
	snd_pcm_state_t state = snd_pcm_state(bt.pcm);

	if (state != SND_PCM_STATE_RUNNING) {
		/* first samples, or nothing came for a while */
		if (snd_pcm_prepare(bt.pcm) < 0) return;
		snd_pcm_writei(bt.pcm, silence, FILL);
	} else if (snd_pcm_delay(bt.pcm, &delay) >= 0 && delay + (snd_pcm_sframes_t)samples > FILL_MAX) {
		return;
	}
	snd_pcm_writei(bt.pcm, data, samples);
	if (snd_pcm_state(bt.pcm) == SND_PCM_STATE_PREPARED) snd_pcm_start(bt.pcm);
}

static void *worker(void *unused)
{
	HI_UNF_AO_FRAMEINFO_S frame;
	short out[2 * 2048];
	unsigned told = 0;

	(void)unused;
	pthread_setname_np(pthread_self(), "btaudio");
	while (bt.run) {
		unsigned i, n;

		memset(&frame, 0, sizeof(frame));
		if (HI_UNF_SND_AcquireCastFrame(bt.cast, &frame, 100)) { usleep(5000); continue; }
		n = frame.u32PcmSamplesPerFrame;
		if (frame.u32Channels == 2 && frame.u32SampleRate == RATE && frame.bInterleaved &&
		    frame.ps32PcmBuffer && n <= 2048 && (frame.s32BitPerSample == 16 || frame.s32BitPerSample == 24)) {
			if (frame.s32BitPerSample == 16) memcpy(out, frame.ps32PcmBuffer, 4 * n);
			else for (i = 0; i < 2 * n; i++) out[i] = frame.ps32PcmBuffer[i] >> 16;
			fade(out, n);
			play(out, n);
		} else if (!told++) {
			fprintf(stderr, "reader btaudio format not supported: %d bit, %u channels, %u Hz\n",
				frame.s32BitPerSample, frame.u32Channels, frame.u32SampleRate);
		}
		HI_UNF_SND_ReleaseCastFrame(bt.cast, &frame);
	}
	return NULL;
}

/* the cast is in front of the volume of the outputs */
void reader_btaudio_volume(double linear)
{
	bt.gain = linear;
}

int reader_btaudio_set(int on)
{
	HI_UNF_SND_CAST_ATTR_S attr;
	int result;

	if (on == bt.on) return 0;
	if (!on) {
		bt.run = 0;
		pthread_join(bt.thread, NULL);
		HI_UNF_SND_SetCastEnable(bt.cast, HI_FALSE);
		reader_sdk_result("SND_DestroyCast", HI_UNF_SND_DestroyCast(bt.cast));
		snd_pcm_close(bt.pcm);
		bt.pcm = NULL;
		bt.on = 0;
		return 0;
	}
	result = open_loop();
	if (result) {
		fprintf(stderr, "reader btaudio %s: %s\n", DEVICE, snd_strerror(result));
		return -ENODEV;
	}
	result = HI_UNF_SND_GetDefaultCastAttr(HI_UNF_SND_0, &attr);
	if (!result) result = HI_UNF_SND_CreateCast(HI_UNF_SND_0, &attr, &bt.cast);
	if (result) goto close;
	bt.now = 0;
	result = HI_UNF_SND_SetCastEnable(bt.cast, HI_TRUE);
	if (result) goto destroy;
	bt.run = 1;
	result = pthread_create(&bt.thread, NULL, worker, NULL) ? -EAGAIN : 0;
	if (result) goto destroy;
	bt.on = 1;
	return 0;
destroy:
	HI_UNF_SND_DestroyCast(bt.cast);
close:
	snd_pcm_close(bt.pcm);
	bt.pcm = NULL;
	return result;
}

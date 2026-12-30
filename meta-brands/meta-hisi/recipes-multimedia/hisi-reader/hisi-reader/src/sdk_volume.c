/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Volume and mute of the box. The volume of the outputs changes in steps of 1 dB from one sample to
 * the next, each step is a click. The volume of the mixer in front of them has 1/8 dB and is faded
 * by the DSP. The outputs stay at 0 dB. */
#include <math.h>
#include <string.h>
#include "sdk_btaudio.h"
#include "sdk_display.h"
#include "sdk_volume.h"

#define SILENCE (-81)

static struct { int attenuation, mute, output_mute; } volume = { 0, 0, -1 };

int reader_volume_init(void)
{
	HI_UNF_SND_GAIN_ATTR_S gain = { .bLinearMode = HI_FALSE, .s32Gain = 0 };

	volume.output_mute = -1;
	return HI_UNF_SND_SetVolume(HI_UNF_SND_0, HI_UNF_SND_OUTPUTPORT_ALL, &gain);
}

/* attenuation 0..63 of the DVB API, mute 0..1, -1 = as before */
int reader_volume_set(int attenuation, int mute)
{
	HI_UNF_SND_PRECIGAIN_ATTR_S gain = { SILENCE, 0 };
	HI_UNF_SND_HDMI_MODE_E hdmi = HI_UNF_SND_HDMI_MODE_LPCM;
	double linear;
	int result, bitstream;

	if (attenuation >= 0) volume.attenuation = attenuation > 63 ? 63 : attenuation;
	if (mute >= 0) volume.mute = !!mute;
	linear = volume.mute ? 0 : (63 - volume.attenuation) / 63.0;
	if (linear > 0) {
		int eighth = (int)lrint(160 * log10(linear));

		gain.s32IntegerGain = eighth / 8;
		gain.s32DecimalGain = eighth % 8 * 125;
	}
	reader_btaudio_volume(linear);
	result = HI_UNF_SND_SetPrecisionVolume(HI_UNF_SND_0, HI_UNF_SND_OUTPUTPORT_ALL, &gain);
	/* a bitstream goes past the mixer */
	if (HI_UNF_SND_GetHdmiMode(HI_UNF_SND_0, HI_UNF_SND_OUTPUTPORT_HDMI0, &hdmi)) hdmi = HI_UNF_SND_HDMI_MODE_LPCM;
	bitstream = hdmi != HI_UNF_SND_HDMI_MODE_LPCM && volume.mute;
	if (bitstream != volume.output_mute) {
		int muted = HI_UNF_SND_SetMute(HI_UNF_SND_0, HI_UNF_SND_OUTPUTPORT_ALL, bitstream ? HI_TRUE : HI_FALSE);

		if (!muted) volume.output_mute = bitstream;
		else if (!result) result = muted;
	}
	return result;
}

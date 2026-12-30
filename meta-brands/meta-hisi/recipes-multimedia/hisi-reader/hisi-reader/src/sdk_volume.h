/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef READER_SDK_VOLUME_H
#define READER_SDK_VOLUME_H
#include "hi_unf_sound.h"
int reader_volume_init(void);
int reader_volume_set(int attenuation, int mute);
#endif

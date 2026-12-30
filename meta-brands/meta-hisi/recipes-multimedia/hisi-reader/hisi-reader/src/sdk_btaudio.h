/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef READER_SDK_BTAUDIO_H
#define READER_SDK_BTAUDIO_H
/* sound for Bluetooth: 0 = off */
int reader_btaudio_set(int on);
/* 0..1 */
void reader_btaudio_volume(double linear);
#endif

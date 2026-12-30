# libreader, the test player and the codec libraries that the SDK loads by name.
#   HISI_INCLUDE, HISI_DVB_INCLUDE  headers of hisi-libs and of hisi-dvb
#   HDR_ABI_SF8008=1                for the closed library of the SF8008, its HDR structures have another layout
CC ?= cc
CFLAGS ?= -O2
HISI_INCLUDE ?= /usr/include/hisi
HISI_DVB_INCLUDE ?= /usr/include/hisi-dvb
HDR_ABI_SF8008 ?= 0

WARNINGS = -Wall -Wextra
HISI_CFLAGS = $(WARNINGS) -I$(HISI_INCLUDE) -I$(HISI_DVB_INCLUDE)
PLUGIN_CFLAGS = -std=gnu11 -fPIC -shared $(HISI_CFLAGS) -Wl,-soname,$@ -Wl,-z,defs
HIDDEN = -fvisibility=hidden

READER = main.c sdk_display.c sdk_session.c sdk_settings.c sdk_btaudio.c sdk_volume.c sdk_encoder.c encoder-ts.c pes.c
AUDIO = $(foreach codec,MPEG AAC EAC3 DTS TRUEHD,libHA.AUDIO.FFMPEG_$(codec).decode.so)
PLUGINS = $(AUDIO) libHA.AUDIO.FFMPEG_PCM.decode.so libHA.AUDIO.FFMPEG_AAC.encode.so libHV.VIDEO.FFMPEG.decode.so

.PHONY: all clean
all: libreader dvb-ts-play $(PLUGINS)

libreader: $(READER) $(wildcard *.h)
	$(CC) $(CFLAGS) -std=c11 $(HISI_CFLAGS) -DREADER_HDR_ABI_SF8008=$(HDR_ABI_SF8008) -o $@ $(READER) $(LDFLAGS) \
		-lhi_msp -lhi_common -lasound -lpthread -ldl -lm -lrt

dvb-ts-play: dvb-ts-play.c
	$(CC) $(CFLAGS) -std=c11 $(WARNINGS) -o $@ $< $(LDFLAGS)

$(AUDIO): libHA.AUDIO.FFMPEG_%.decode.so: ha-ffmpeg.c ha-bitstream.c $(wildcard *.h)
	$(CC) $(CFLAGS) $(PLUGIN_CFLAGS) -DHA_BUILD_$* -o $@ ha-ffmpeg.c ha-bitstream.c $(LDFLAGS) \
		-lavformat -lavcodec -lavutil -lswresample

libHA.AUDIO.FFMPEG_PCM.decode.so: ha-pcm.c $(wildcard *.h)
	$(CC) $(CFLAGS) $(PLUGIN_CFLAGS) -o $@ $< $(LDFLAGS) -lavcodec -lavutil -lswresample

libHA.AUDIO.FFMPEG_AAC.encode.so: ha-aac-encode.c $(wildcard *.h)
	$(CC) $(CFLAGS) $(HIDDEN) $(PLUGIN_CFLAGS) -o $@ $< $(LDFLAGS) -lavcodec -lavutil

libHV.VIDEO.FFMPEG.decode.so: hv-ffmpeg.c $(wildcard *.h)
	$(CC) $(CFLAGS) $(HIDDEN) $(PLUGIN_CFLAGS) -o $@ $< $(LDFLAGS) -lavcodec -lavutil -lswscale -lpthread

clean:
	rm -f libreader dvb-ts-play $(PLUGINS)

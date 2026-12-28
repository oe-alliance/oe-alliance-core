SUMMARY = "Audio decoding service for the first WeTek Play and WeTek Core"
DESCRIPTION = "The kernel offers one audio decoder per audio decoder of the DVB API (dreamaudio). This service decodes the audio for it and writes it with its PTS to the I2S output of the SoC, whose PCM paces the output by the DVB system time clock. HDMI, the AV jack and S/PDIF play the same output."
require conf/license/license-gplv2.inc

# A variant of wetek-dreamaudiod: keep both in step.
COMPATIBLE_MACHINE = "^wetek-linux310$"
PACKAGE_ARCH = "${MACHINE_ARCH}"
PR = "r2"

DEPENDS = "alsa-lib faad2 ffmpeg virtual/kernel"

SRC_URI = " \
    file://dreamaudiod.cpp \
    file://dreamaudiod.init \
    file://70-wetekplay-dvb-audio.rules \
"

S = "${UNPACKDIR}"

inherit update-rc.d

INITSCRIPT_NAME = "dreamaudiod"
INITSCRIPT_PARAMS = "start 40 S . stop 40 0 6 ."

# the uapi header of the dreamaudio device comes from the kernel source
do_configure[depends] += "virtual/kernel:do_shared_workdir"

do_configure() {
    install -m 0644 ${STAGING_KERNEL_DIR}/include/uapi/linux/dvb/dreamaudio.h ${S}/dreamaudio.h
}

do_compile() {
    ${CXX} ${CXXFLAGS} ${LDFLAGS} -std=c++17 -Wall -o dreamaudiod dreamaudiod.cpp \
        -lavformat -lavcodec -lswresample -lavutil -lfaad -lasound -lm
}

do_install() {
    install -d ${D}${bindir} ${D}${sysconfdir}/init.d
    install -m 0755 ${S}/dreamaudiod ${D}${bindir}/dreamaudiod
    install -m 0755 ${S}/dreamaudiod.init ${D}${sysconfdir}/init.d/dreamaudiod
    install -Dm0644 ${S}/70-wetekplay-dvb-audio.rules ${D}${sysconfdir}/udev/rules.d/70-wetekplay-dvb-audio.rules
}

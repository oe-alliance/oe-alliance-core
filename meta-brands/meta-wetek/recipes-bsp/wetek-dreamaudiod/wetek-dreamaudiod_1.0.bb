SUMMARY = "Audio decoding service for the WeTek Play2"
DESCRIPTION = "The S905 has no audio decoder. The kernel offers one per audio decoder of the DVB API (dreamaudio); this service decodes or packs the audio for it and writes it with its PTS to the AIU S/PDIF FIFO, whose driver paces the output by the DVB system time clock."
require conf/license/license-gplv2.inc

COMPATIBLE_MACHINE = "^wetekplay2$"
PACKAGE_ARCH = "${MACHINE_ARCH}"

PR = "r2"

DEPENDS = "alsa-lib faad2 ffmpeg virtual/kernel"
RDEPENDS:${PN} = "kernel-module-snd-soc-meson-dreamaudio"

SRC_URI = " \
    file://dreamaudiod.cpp \
    file://dreamaudiod.init \
    file://70-wetek-dvb-audio.rules \
"

S = "${UNPACKDIR}"

inherit update-rc.d

INITSCRIPT_NAME = "dreamaudiod"
INITSCRIPT_PARAMS = "start 40 S . stop 40 0 6 ."

# the uapi headers of the dreamaudio device and AUDIO_GET_PTS come from the
# kernel source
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
    install -Dm0644 ${S}/70-wetek-dvb-audio.rules ${D}${sysconfdir}/udev/rules.d/70-wetek-dvb-audio.rules
}

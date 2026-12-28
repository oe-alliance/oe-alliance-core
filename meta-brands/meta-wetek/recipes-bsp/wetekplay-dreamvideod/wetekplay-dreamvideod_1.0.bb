SUMMARY = "Video decoding service for the first WeTek Play and WeTek Core"
DESCRIPTION = "The kernel offers the DVB video decoder of Enigma2 and dvbmediasink as /dev/dvb/adapter0/video0 (dreamvideo). This service takes the elementary stream from it and feeds the hardware decoder of the Meson6 or Meson8 (amstream). The pictures stay in the kernel: decoder, deinterlacer and video layer, timed by the DVB system time clock."
require conf/license/license-gplv2.inc

COMPATIBLE_MACHINE = "^wetek-linux310$"
PACKAGE_ARCH = "${MACHINE_ARCH}"
PR = "r1"

DEPENDS = "virtual/kernel"

SRC_URI = " \
    file://dreamvideod.cpp \
    file://esinfo.h \
    file://dreamvideod.init \
"

S = "${UNPACKDIR}"

inherit update-rc.d

INITSCRIPT_NAME = "dreamvideod"
# before bootlogo (S06), whose showiframe needs the decoder
INITSCRIPT_PARAMS = "start 05 S . stop 40 0 6 ."

# the uapi header of the dreamvideo device comes from the kernel source
do_configure[depends] += "virtual/kernel:do_shared_workdir"

do_configure() {
    install -m 0644 ${STAGING_KERNEL_DIR}/include/uapi/linux/dvb/dreamvideo.h ${S}/dreamvideo.h
}

do_compile() {
    ${CXX} ${CXXFLAGS} ${LDFLAGS} -std=c++17 -Wall -o dreamvideod dreamvideod.cpp
}

do_install() {
    install -d ${D}${bindir} ${D}${sysconfdir}/init.d
    install -m 0755 ${S}/dreamvideod ${D}${bindir}/dreamvideod
    install -m 0755 ${S}/dreamvideod.init ${D}${sysconfdir}/init.d/dreamvideod
}

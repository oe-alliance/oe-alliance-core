SUMMARY = "Video decoding service of the generic GXL SD image"
DESCRIPTION = "The kernel offers the DVB video decoder of Enigma2 and dvbmediasink as /dev/dvb/adapter0/video0 (meson-dreamvideo). This service takes the elementary stream from it, decodes it on the stateless Amlogic decoder (amvdec, V4L2 request API) and queues the DMA-BUF frames back to the kernel, which presents them on the meson-drm video layer by the DVB system time clock. VP8 and VP9 go through the software decoder of ffmpeg, as does MPEG-4 Part 2 (Xvid, DivX, Sorenson Spark), for which amvdec has no codec. AVS and AVS+ go to the amvdec stream decoder over plain V4L2, without ffmpeg."
require conf/license/license-gplv2.inc

# the private ffmpeg is LGPL-2.1+
LICENSE = "GPL-2.0-or-later AND LGPL-2.1-or-later"
LIC_FILES_CHKSUM += "file://${FFMPEG_DIR}/COPYING.LGPLv2.1;md5=eed22b3456132611e3d4aa7a7ec64dac"
PR = "r1"

# A copy of wetek-dreamvideod (meta-wetek): keep both in step.
COMPATIBLE_MACHINE = "^amlgx$"
PACKAGE_ARCH = "${MACHINE_ARCH}"

DEPENDS = "libdrm udev virtual/kernel"
RDEPENDS:${PN} = "kernel-module-meson-dreamvideo"
# VP8 and VP9 (amvdec has no VP9 codec here, the GXBB of the WeTek no VP9
# decoder at all): the private ffmpeg decodes them in software (VP9 up to 1440p, the YouTube formats), as MPEG-4 Part 2
# (Xvid, DivX, Sorenson Spark), for which the amvdec driver has no codec
# amvdec needs microcode beyond linux-firmware for H.264, MPEG-2, VC-1 and AVS
RRECOMMENDS:${PN} = "kernel-module-meson-amvdec amlgx-vdec-firmware"
# interlaced pictures: the hardware deinterlacer (meson-di), two progressive
# pictures per frame; without it the kernel shows them field by field (bob)
RRECOMMENDS:${PN} += "kernel-module-meson-di"

# The ffmpeg of OE-Alliance has no V4L2 request API hwaccel. The service links
# a small static ffmpeg of its own from the branch LibreELEC uses for Amlogic
# (chewitt/ffmpeg armsoc-9.0.2), so the system ffmpeg stays untouched.
# The branch gets rebased on new ffmpeg releases; keep the git mirror tarball
# of DL_DIR or move SRCREV and branch together.
SRCREV_ffmpeg = "ad8c2e36ee2d5a30442f6e4ca0e82df2622f8958"
FFMPEG_DIR = "ffmpeg"

SRC_URI = " \
    git://github.com/chewitt/ffmpeg.git;protocol=https;branch=armsoc-9.0.2;name=ffmpeg;destsuffix=${FFMPEG_DIR} \
    file://0001-avcodec-v4l2_request-no-crash-without-an-OUTPUT-buffer.patch;patchdir=${FFMPEG_DIR} \
    file://dreamvideod.cpp \
    file://dreamvideod.init \
"

S = "${UNPACKDIR}"
B = "${WORKDIR}/build"

inherit pkgconfig update-rc.d

INITSCRIPT_NAME = "dreamvideod"
# S05 runs after modutils.sh (S04) has loaded meson-dreamvideo and amvdec
# and before bootlogo (S06), whose showiframe needs the decoder
INITSCRIPT_PARAMS = "start 05 S . stop 40 0 6 ."

FFMPEG_B = "${B}/ffmpeg"
FFMPEG_PREFIX = "${B}/ffmpeg-install"

FFMPEG_OECONF = " \
    --disable-everything \
    --disable-autodetect \
    --disable-doc \
    --disable-programs \
    --disable-avdevice \
    --disable-avformat \
    --disable-avfilter \
    --disable-swscale \
    --disable-swresample \
    --disable-network \
    --disable-stripping \
    --enable-static \
    --disable-shared \
    --enable-pic \
    --enable-pthreads \
    --enable-libdrm \
    --enable-libudev \
    --enable-v4l2-request \
    --enable-decoder=h264,hevc,mpeg1video,mpeg2video,mpeg4,vc1,wmv3,vp8,vp9 \
    --enable-parser=h264,hevc,mpeg4video,mpegvideo,vc1 \
    --enable-hwaccel=h264_v4l2request,hevc_v4l2request,mpeg2_v4l2request,vc1_v4l2request,wmv3_v4l2request \
    --prefix=${FFMPEG_PREFIX} \
    --libdir=${FFMPEG_PREFIX}/lib \
    --incdir=${FFMPEG_PREFIX}/include \
    --cross-prefix=${TARGET_PREFIX} \
    --ld='${CCLD}' \
    --cc='${CC}' \
    --cxx='${CXX}' \
    --arch=${TARGET_ARCH} \
    --cpu=generic \
    --target-os=linux \
    --enable-cross-compile \
    --extra-cflags='${CFLAGS} ${HOST_CC_ARCH}${TOOLCHAIN_OPTIONS}' \
    --extra-ldflags='${LDFLAGS}' \
    --sysroot='${STAGING_DIR_TARGET}' \
    --pkg-config=pkg-config \
"

# the uapi header of the dreamvideo device comes from the kernel source
do_configure[depends] += "virtual/kernel:do_shared_workdir"
do_configure[cleandirs] = "${B}"

do_configure() {
    install -m 0644 ${STAGING_KERNEL_DIR}/include/uapi/linux/dvb/dreamvideo.h ${B}/dreamvideo.h

    mkdir -p ${FFMPEG_B}/tmp
    cd ${FFMPEG_B}
    TMPDIR="${FFMPEG_B}/tmp" ${S}/${FFMPEG_DIR}/configure ${FFMPEG_OECONF}
    for c in h264 hevc mpeg2 vc1; do
        grep -q "^#define CONFIG_$(echo $c | tr a-z A-Z)_V4L2REQUEST_HWACCEL 1" config_components.h || \
            bbfatal "ffmpeg: the ${c} v4l2request hwaccel was not enabled, see ${FFMPEG_B}/ffbuild/config.log"
    done
}

do_compile() {
    oe_runmake -C ${FFMPEG_B} V=1
    oe_runmake -C ${FFMPEG_B} install-libs install-headers

    ${CXX} ${CXXFLAGS} ${LDFLAGS} -std=c++17 -Wall \
        -I${B} -I${FFMPEG_PREFIX}/include $(pkg-config --cflags libdrm) \
        -o ${B}/dreamvideod ${S}/dreamvideod.cpp \
        -L${FFMPEG_PREFIX}/lib -lavcodec -lavutil \
        $(pkg-config --libs libdrm libudev) -lpthread -lm
}

do_install() {
    install -d ${D}${bindir} ${D}${sysconfdir}/init.d
    install -m 0755 ${B}/dreamvideod ${D}${bindir}/dreamvideod
    install -m 0755 ${S}/dreamvideod.init ${D}${sysconfdir}/init.d/dreamvideod
}

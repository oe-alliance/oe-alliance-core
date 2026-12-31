SUMMARY = "Video decoding service of the allwinnersd image"
DESCRIPTION = "The kernel offers the DVB video decoder of Enigma2 and dvbmediasink as /dev/dvb/adapter0/video0 (sun4i-dreamvideo). This service takes the elementary stream from it, decodes it on the stateless decoders of the SoC (Cedrus: MPEG-2, H.264, HEVC, VP8; Hantro G2: VP9; V4L2 request API) and queues the DMA-BUF frames back to the kernel, which presents them on a VI layer of the sun8i mixer by the DVB system time clock. Codecs without a decoder in the SoC (MPEG-1, MPEG-4 Part 2, VC-1) go through the software decoder of ffmpeg."
require conf/license/license-gplv2.inc

# the private ffmpeg is LGPL-2.1+
LICENSE = "GPL-2.0-or-later AND LGPL-2.1-or-later"
LIC_FILES_CHKSUM += "file://${FFMPEG_DIR}/COPYING.LGPLv2.1;md5=eed22b3456132611e3d4aa7a7ec64dac"
# r12: HDR10 and HLG of VP9 by the transfer the player knows (dreamvideo_state.transfer)
# r13: the deinterlacer of the H616 (sun50i-di300)
# r14: AFBC and 8K at half the size on the A523
PR = "r14"

# A copy of wetek-dreamvideod (meta-wetek): keep both in step.
COMPATIBLE_MACHINE = "^allwinnersd$"
PACKAGE_ARCH = "${MACHINE_ARCH}"

DEPENDS = "libdrm udev virtual/kernel"
RDEPENDS:${PN} = "kernel-module-sun4i-dreamvideo"
# Cedrus is built in; VP9 comes from the Hantro G2 (H6), without it the
# private ffmpeg decodes VP9 in software. The service finds the codecs of
# the decoders at its start. Interlaced pictures go through the deinterlacer
# of the H6 (sun50i-di, a picture per field); without it they go out field
# by field (bob in the kernel).
RRECOMMENDS:${PN} = "kernel-module-hantro-vpu kernel-module-sun50i-di"

# The ffmpeg of OE-Alliance has no V4L2 request API hwaccel. The service links
# a small static ffmpeg of its own from the branch LibreELEC uses for Allwinner
# and Amlogic (chewitt/ffmpeg armsoc-9.0.2), so the system ffmpeg stays untouched.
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
# AFBC (H616 and A523: their kernel shows AFBC on the video layer, the one of the
# H6 does not, there Cedrus must keep giving linear pictures)
SRC_URI:append:allwinnerh616 = " \
    file://0002-hwcontext_v4l2request-the-Allwinner-AFBC-formats-without-kernel-headers.patch;patchdir=${FFMPEG_DIR} \
"
SRC_URI:append:allwinnera523 = " \
    file://0002-hwcontext_v4l2request-the-Allwinner-AFBC-formats-without-kernel-headers.patch;patchdir=${FFMPEG_DIR} \
"

S = "${UNPACKDIR}"
B = "${WORKDIR}/build"

inherit pkgconfig update-rc.d

INITSCRIPT_NAME = "dreamvideod"
# S05 runs after modutils.sh (S04) has loaded sun4i-dreamvideo and hantro-vpu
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
    --enable-hwaccel=h264_v4l2request,hevc_v4l2request,mpeg2_v4l2request,vp8_v4l2request,vp9_v4l2request \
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
    for c in h264 hevc mpeg2 vp8 vp9; do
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

# An update stops the service, and update-rc.d starts it again in runlevel S
# only: no picture until the next start of the box.
pkg_postinst:${PN}:append() {
    if [ -z "$D" ]; then
        ${sysconfdir}/init.d/dreamvideod start
    fi
}

SUMMARY = "Transcoding worker of the Enigma2 stream server on the Allwinner H6 and H616"
DESCRIPTION = "h6-transcode takes the plain stream of a service from the Enigma2 stream server and writes it out as an MPEG transport stream with H.264 and AAC, for transcoding on port 8001 and the HLS of enigma2-live555. It runs a private ffmpeg: the Cedrus decoder (V4L2 request API), the deinterlacer (sun50i-di on the H6, sun50i-di300 on the H616) for interlaced pictures and the H.264 encoder of Cedrus (V4L2 M2M), which scales. Same contract as gtx-transcode."
require conf/license/license-gplv2.inc

# the private ffmpeg is LGPL-2.1+
LICENSE = "GPL-2.0-or-later AND LGPL-2.1-or-later"
LIC_FILES_CHKSUM += "file://${FFMPEG_DIR}/COPYING.LGPLv2.1;md5=eed22b3456132611e3d4aa7a7ec64dac"
# r7: the H616, too
PR = "r7"

COMPATIBLE_MACHINE = "^(allwinnerh6|allwinnerh616)$"
PACKAGE_ARCH = "${MACHINE_ARCH}"

DEPENDS = "libdrm udev"
# The H.264 encoder of Cedrus is built in; without the deinterlacer
# interlaced services cannot be transcoded.
RRECOMMENDS:${PN}:append:allwinnerh6 = " kernel-module-sun50i-di"
RRECOMMENDS:${PN}:append:allwinnerh616 = " kernel-module-sun50i-di300"

# The same ffmpeg branch as allwinnersd-dreamvideod, with its patch: keep
# both recipes in step. The system ffmpeg stays untouched; this one only
# has what the worker needs.
SRCREV_ffmpeg = "ad8c2e36ee2d5a30442f6e4ca0e82df2622f8958"
FFMPEG_DIR = "ffmpeg"

SRC_URI = " \
    git://github.com/chewitt/ffmpeg.git;protocol=https;branch=armsoc-9.0.2;name=ffmpeg;destsuffix=${FFMPEG_DIR} \
    file://0001-avcodec-v4l2_request-no-crash-without-an-OUTPUT-buffer.patch;patchdir=${FFMPEG_DIR} \
    file://0002-avfilter-deinterlace_v4l2m2m-an-option-to-pass-progressive-frames-through.patch;patchdir=${FFMPEG_DIR} \
    file://0003-avcodec-v4l2_m2m_enc-give-the-CAPTURE-buffer-back-at-once.patch;patchdir=${FFMPEG_DIR} \
    file://0004-avcodec-v4l2_m2m_enc-take-DRM-PRIME-frames-and-let-the-driver-scale.patch;patchdir=${FFMPEG_DIR} \
    file://h6-transcode.c \
"

S = "${UNPACKDIR}"
B = "${WORKDIR}/build"

inherit pkgconfig

FFMPEG_B = "${B}/ffmpeg"
H6_TRANSCODE_LIBEXEC = "${libexecdir}/h6-transcode"

FFMPEG_OECONF = " \
    --disable-everything \
    --disable-autodetect \
    --disable-doc \
    --disable-ffplay \
    --disable-ffprobe \
    --enable-ffmpeg \
    --disable-avdevice \
    --disable-stripping \
    --enable-static \
    --disable-shared \
    --enable-pic \
    --enable-pthreads \
    --enable-libdrm \
    --enable-libudev \
    --enable-v4l2-request \
    --enable-v4l2-m2m \
    --enable-protocol=file,http,pipe,tcp \
    --enable-demuxer=mpegts \
    --enable-muxer=mpegts \
    --enable-decoder=h264,hevc,mpeg1video,mpeg2video,mp1,mp2,mp3,ac3,eac3,aac,aac_latm \
    --enable-parser=h264,hevc,mpegvideo,mpegaudio,ac3,aac,aac_latm \
    --enable-hwaccel=h264_v4l2request,hevc_v4l2request,mpeg2_v4l2request \
    --enable-encoder=h264_v4l2m2m,aac \
    --enable-filter=deinterlace_v4l2m2m,fps,hwdownload,format,scale,pad,setsar,aresample,aformat,null,anull \
    --prefix=${prefix} \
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

do_configure[cleandirs] = "${B}"

do_configure() {
    mkdir -p ${FFMPEG_B}/tmp
    cd ${FFMPEG_B}
    TMPDIR="${FFMPEG_B}/tmp" ${S}/${FFMPEG_DIR}/configure ${FFMPEG_OECONF}
    for c in H264_V4L2REQUEST_HWACCEL HEVC_V4L2REQUEST_HWACCEL MPEG2_V4L2REQUEST_HWACCEL \
             H264_V4L2M2M_ENCODER DEINTERLACE_V4L2M2M_FILTER HTTP_PROTOCOL MPEGTS_MUXER; do
        grep -q "^#define CONFIG_${c} 1" config_components.h || \
            bbfatal "ffmpeg: ${c} was not enabled, see ${FFMPEG_B}/ffbuild/config.log"
    done
}

do_compile() {
    oe_runmake -C ${FFMPEG_B} V=1 ffmpeg

    ${CC} ${CFLAGS} ${LDFLAGS} -std=gnu11 -Wall \
        -DH6_TRANSCODE_FFMPEG='"${H6_TRANSCODE_LIBEXEC}/ffmpeg"' \
        -o ${B}/h6-transcode ${S}/h6-transcode.c
}

do_install() {
    install -d ${D}${bindir} ${D}${H6_TRANSCODE_LIBEXEC}
    install -m 0755 ${B}/h6-transcode ${D}${bindir}/h6-transcode
    install -m 0755 ${FFMPEG_B}/ffmpeg ${D}${H6_TRANSCODE_LIBEXEC}/ffmpeg
}

FILES:${PN} = "${bindir}/h6-transcode ${H6_TRANSCODE_LIBEXEC}/ffmpeg"

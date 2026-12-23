SUMMARY = "FFmpeg with the V4L2 request API for Kodi on the Allwinner SD image"
DESCRIPTION = "Kodi decodes video on the stateless Allwinner decoders (Cedrus, the Hantro G2 for VP9) through the V4L2 request hwaccel of ffmpeg and presents the DRM PRIME frames itself. The ffmpeg of OE-Alliance has no such hwaccel, so Kodi links this build of the branch LibreELEC uses for Allwinner and Amlogic (chewitt/ffmpeg armsoc-9.0.2). The libraries carry the suffix _kodi (libavcodec_kodi.so) and stay apart from the system ffmpeg of Enigma2 and GStreamer."
HOMEPAGE = "https://github.com/chewitt/ffmpeg"

# --enable-gpl --enable-version3 (openssl)
LICENSE = "GPL-3.0-or-later"
LIC_FILES_CHKSUM = "file://COPYING.GPLv3;md5=d32239bcb673463ab874e80d47fae504"

COMPATIBLE_MACHINE = "^allwinnersd$"
PACKAGE_ARCH = "${MACHINE_ARCH}"

# A copy of amlgx-kodi-ffmpeg (meta-amlogic) and wetek-kodi-ffmpeg (meta-wetek): keep them in
# step. Same branch and revision as the private ffmpeg of allwinnersd-dreamvideod
FILESEXTRAPATHS:prepend := "${THISDIR}/../../recipes-bsp/allwinnersd-dreamvideod/files:"
SRCREV = "ad8c2e36ee2d5a30442f6e4ca0e82df2622f8958"
SRC_URI = " \
    git://github.com/chewitt/ffmpeg.git;protocol=https;branch=armsoc-9.0.2 \
    file://0001-avcodec-v4l2_request-no-crash-without-an-OUTPUT-buffer.patch \
"

B = "${WORKDIR}/build"

DEPENDS = "libdrm udev openssl zlib bzip2 libxml2 dav1d"

inherit pkgconfig

KODI_FFMPEG_SUFFIX = "_kodi"
# Kodi gets FFMPEG_PATH = ${libdir}/kodi-ffmpeg and searches its lib/pkgconfig
KODI_FFMPEG_PCDIR = "${libdir}/kodi-ffmpeg/lib/pkgconfig"

# The feature set of LibreELEC for Allwinner and Amlogic: V4L2 request and m2m, DRM PRIME,
# all demuxers, parsers and filters, few encoders (passthrough, thumbnails)
EXTRA_OECONF = " \
    --prefix=${prefix} \
    --libdir=${libdir} \
    --shlibdir=${libdir} \
    --incdir=${includedir}/kodi-ffmpeg \
    --pkgconfigdir=${KODI_FFMPEG_PCDIR} \
    --build-suffix=${KODI_FFMPEG_SUFFIX} \
    --enable-cross-compile \
    --cross-prefix=${TARGET_PREFIX} \
    --sysroot=${STAGING_DIR_TARGET} \
    --target-os=linux \
    --arch=${TARGET_ARCH} \
    --cpu=generic \
    --cc='${CC}' \
    --cxx='${CXX}' \
    --ld='${CC}' \
    --nm='${NM}' \
    --ar='${AR}' \
    --ranlib='${RANLIB}' \
    --host-cc='${BUILD_CC}' \
    --extra-cflags='${CFLAGS} ${HOST_CC_ARCH}${TOOLCHAIN_OPTIONS}' \
    --extra-ldflags='${LDFLAGS}' \
    --pkg-config=pkg-config \
    --disable-static \
    --enable-shared \
    --enable-pic \
    --enable-gpl \
    --enable-version3 \
    --disable-doc \
    --disable-programs \
    --disable-debug \
    --disable-stripping \
    --disable-extra-warnings \
    --disable-symver \
    --enable-avdevice \
    --disable-devices \
    --disable-indevs \
    --disable-outdevs \
    --enable-pthreads \
    --enable-network \
    --disable-gnutls \
    --enable-openssl \
    --enable-runtime-cpudetect \
    --disable-hardcoded-tables \
    --enable-libdrm \
    --enable-libudev \
    --enable-v4l2_m2m \
    --enable-v4l2-request \
    --enable-hwaccels \
    --disable-vaapi \
    --disable-vdpau \
    --disable-vulkan \
    --disable-encoders \
    --enable-encoder=ac3,eac3,aac,wmav2,mjpeg,png \
    --disable-muxers \
    --enable-muxer=spdif,adts,asf,ipod,mpegts \
    --enable-demuxers \
    --enable-parsers \
    --enable-bsfs \
    --enable-filters \
    --enable-bzlib \
    --enable-zlib \
    --enable-libxml2 \
    --enable-libdav1d \
    --disable-lzma \
    --disable-alsa \
    --disable-libfreetype \
    --disable-librtmp \
    --disable-sdl2 \
    --enable-neon \
"

do_configure() {
    mkdir -p ${B}/tmp
    cd ${B}
    TMPDIR="${B}/tmp" ${S}/configure ${EXTRA_OECONF}
    for c in h264 hevc mpeg2 vc1; do
        grep -q "^#define CONFIG_$(echo $c | tr a-z A-Z)_V4L2REQUEST_HWACCEL 1" config_components.h || \
            bbfatal "ffmpeg: the ${c} v4l2request hwaccel was not enabled, see ${B}/ffbuild/config.log"
    done
}

do_compile() {
    oe_runmake -C ${B}
}

do_install() {
    oe_runmake -C ${B} DESTDIR=${D} install-libs install-headers
    # Kodi's FindFFMPEG looks for the unsuffixed module names and maps each
    # -l<name> flag to an ffmpeg::lib<name> target, so it needs unsuffixed
    # library names as well. Give Kodi its own view: unsuffixed .pc files and
    # link names in ${libdir}/kodi-ffmpeg/lib. The libraries keep their
    # suffixed SONAMEs, Kodi still loads lib*_kodi.so.* at runtime.
    cd ${D}${KODI_FFMPEG_PCDIR}
    for pc in *${KODI_FFMPEG_SUFFIX}.pc; do
        name=$(basename $pc ${KODI_FFMPEG_SUFFIX}.pc)
        sed -e 's|^libdir=.*|libdir=${libdir}/kodi-ffmpeg/lib|' \
            -e 's|${KODI_FFMPEG_SUFFIX}||g' $pc > $name.pc
        ln -sf "../../$name"${KODI_FFMPEG_SUFFIX}.so "../$name.so"
    done
    rm -rf ${D}${datadir}
}

FILES:${PN} = "${libdir}/lib*${KODI_FFMPEG_SUFFIX}.so.*"
FILES:${PN}-dev = "${libdir}/lib*${KODI_FFMPEG_SUFFIX}.so ${includedir}/kodi-ffmpeg ${libdir}/kodi-ffmpeg"

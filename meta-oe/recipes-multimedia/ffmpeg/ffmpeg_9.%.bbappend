FILESEXTRAPATHS:prepend := "${THISDIR}/${PN}:"

# The OE-Alliance fork carries the target patches and parallel make fixes.
inherit gitpkgv

PV:class-target = "9.0.3+git"
PR:class-target = "r5"
SRCREV:class-target = "${AUTOREV}"
SRC_URI:class-target = "git://github.com/oe-alliance/FFmpeg.git;protocol=https;branch=release/9.0-oe"
# live DASH: advert breaks lost the audio or did not resume
SRC_URI:append:class-target = " file://dash-period-audio.patch"
# DASH: open only the selected qualities and languages (dash_open_on_demand)
SRC_URI:append:class-target = " file://dash-open-on-demand.patch"

# GITPKGV already contains the revision. Do not append BitBake's SRCPV again.
python package_setup_pkgv:class-target() {
    d.setVar("PKGV", d.getVar("PV") + d.getVar("GITPKGV"))
}

# The SONAME determines the ABI package (e.g. libavcodec63). Do not pin
# consumers or FFmpeg's own tools and libraries to a particular Git build.
python package_do_shlibs:append:class-target() {
    from pathlib import Path

    version = d.getVar("PKGV")
    for provider in Path(d.getVar("SHLIBSWORKDIR")).glob("*.list"):
        # Let OE map unversioned dependencies to the ABI name at package write time.
        alias = "RPROVIDES:" + provider.stem
        if (d.getVar(alias) or "").strip() == f"{provider.stem} (={version})":
            d.delVar(alias)
        provider.write_text(provider.read_text().replace(":" + version + "\n", ":\n"))
    for deps in Path(d.getVar("PKGDEST")).glob("*.shlibdeps"):
        deps.write_text(deps.read_text().replace(" (>= " + version + ")", ""))
}

# The fork's nearest local tag can be n6.2-dev. Use the release identifier
# shipped in the source tree, as in the upstream release tarballs.
do_configure:prepend:class-target() {
    cp ${S}/RELEASE ${S}/VERSION
}

SRC_URI:append:class-native = " file://0001-makefile-add-demux-header.patch \
            file://0002-fix-mpegts.patch \
            file://0003-allow-to-choose-rtmp-impl-at-runtime.patch \
            file://0004-hls-replace-key-uri.patch \
            file://0005-mips64-cpu-detection.patch \
            file://0006-optimize-aac.patch \
            file://0007-increase-buffer-size.patch \
            file://0008-recheck-discard-flags.patch \
            file://0009-ffmpeg-fix-edit-list-parsing.patch \
            file://0011-rtsp.patch \
            file://0012-dxva2.patch \
            file://0013-add-av_stream_get_first_dts-for-chromium.patch \
            file://ffmpeg_ac4.patch \
            "

PACKAGECONFIG:append = " gpl libbluray libdav1d libfreetype librtmp libxml2 openssl x264 x265 srt"

PACKAGECONFIG[libbluray] = "--enable-libbluray --enable-protocol=bluray,--disable-libbluray,libbluray"
PACKAGECONFIG[libfreetype] = "--enable-libfreetype,--disable-libfreetype,freetype"
PACKAGECONFIG[librtmp] = "--enable-librtmp,--disable-librtmp,librtmp rtmpdump"
PACKAGECONFIG[libv4l2] = "--enable-libv4l2,--disable-libv4l2,v4l-utils"
PACKAGECONFIG[libxml2] = "--enable-libxml2,--disable-libxml2,libxml2"

MIPSFPU = "${@bb.utils.contains('TARGET_FPU', 'soft', '--disable-mipsfpu', '--enable-mipsfpu', d)}"

EXTRA_FFCONF = " \
    --prefix=${prefix} \
    --disable-static \
    --disable-runtime-cpudetect \
    --enable-ffprobe \
    --disable-altivec \
    --disable-amd3dnow \
    --disable-amd3dnowext \
    --disable-mmx \
    --disable-mmxext \
    --disable-sse \
    --disable-sse2 \
    --disable-sse3 \
    --disable-ssse3 \
    --disable-sse4 \
    --disable-sse42 \
    --disable-avx \
    --disable-xop \
    --disable-fma3 \
    --disable-fma4 \
    --disable-avx2 \
    --disable-inline-asm \
    --disable-x86asm \
    --disable-fast-unaligned \
    --enable-protocol=http \
    --enable-protocol=rtmp \
    --enable-demuxer=dash \
    --enable-demuxer=rtsp \
    \
    --disable-muxers \
    --enable-muxer=adts \
    --enable-muxer=mpeg1video \
    --enable-muxer=h264 \
    --enable-muxer=mp4 \
    --enable-muxer=ac3 \
    --enable-muxer=aac \
    --enable-muxer=mp3 \
    --enable-muxer=mpeg \
    --enable-muxer=image2 \
    --enable-muxer=mjpeg \
    --enable-muxer=rawvideo \
    --enable-muxer=mpeg2video \
    --enable-muxer=matroska \
    --enable-muxer=m4v \
    --enable-muxer=image2pipe \
    --enable-muxer=apng \
    --enable-muxer=mpegts \
    --enable-muxer=asf \
    --enable-muxer=spdif \
    --enable-muxer=rtsp \
    --disable-encoders \
    --enable-encoder=ac3 \
    --enable-encoder=eac3 \
    --enable-encoder=aac \
    --enable-encoder=mp2 \
    --enable-encoder=mpeg1video \
    --enable-encoder=libx264 \
    --enable-encoder=ljpeg \
    --enable-encoder=mjpeg \
    --enable-encoder=mpeg4 \
    --enable-encoder=jpeg2000 \
    --enable-encoder=jpegls \
    --enable-encoder=png \
    --enable-encoder=rawvideo \
    --enable-encoder=wmav2 \
    --enable-encoder=pcm_s16le \
    --enable-decoder=truehd \
    --enable-decoder=mlp \
    \
    --disable-debug \
    --disable-doc \
    --disable-htmlpages \
    --disable-manpages \
    --disable-podpages \
    --disable-txtpages \
    ${@bb.utils.contains("TARGET_ARCH", "mipsel", "${MIPSFPU} --extra-libs=-latomic --disable-mips32r5 --disable-mipsdsp --disable-mipsdspr2 \
                             --disable-loongson2 --disable-loongson3 --disable-mmi --disable-msa", "", d)} \
    ${@bb.utils.contains("TARGET_ARCH", "arm", "--enable-armv6 --enable-armv6t2 --enable-vfp --enable-neon", "", d)} \
    ${@bb.utils.contains("TUNE_FEATURES", "aarch64", "--enable-armv8 --enable-vfp --enable-neon", "", d)} \
"

BBCLASSEXTEND = "native"

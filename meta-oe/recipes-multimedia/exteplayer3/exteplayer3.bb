SUMMARY = "exteplayer3 - media player for E2"
DESCRIPTION = "Core of movie player for E2 based on the libeplayer using the ffmpeg solution"
SECTION = "multimedia"
LICENSE = "GPL-2.0-only"
LIC_FILES_CHKSUM = "file://${COMMON_LICENSE_DIR}/GPL-2.0-only;md5=801f80980d171dd6425610833a22dbe6"

inherit gitpkgv autotools pkgconfig upx-compress

# The shared player uses the image's FFmpeg. The shlib scanner adds the
# versioned dependencies for the libraries actually linked into the player.
DEPENDS = "ffmpeg"
SRC_URI = "git://github.com/oe-alliance/exteplayer3.git;branch=master;protocol=https"
SRCREV = "${AUTOREV}"
PV = "188+git"
PKGV = "${PV}${GITPKGV}"

# These two player forks still use the FFmpeg 6 API.
SRC_URI:openbh = "git://github.com/BlackHole/exteplayer3.git;branch=master;protocol=https"
SRC_URI:openvix = "git://github.com/OpenViX/exteplayer3.git;branch=master;protocol=https"
PV:openbh = "185+git"
PV:openvix = "185+git"
LEGACY_DEPENDS = "ffmpeg-ext zlib bzip2 libxml2 xz libbluray openssl librtmp libudfread"
LEGACY_RDEPENDS = "ffmpeg-ext-libs libxml2 zlib bzip2 liblzma libbluray openssl librtmp libudfread"
DEPENDS:openbh = "${LEGACY_DEPENDS}"
DEPENDS:openvix = "${LEGACY_DEPENDS}"
RDEPENDS:${PN}:append:openbh = " ${LEGACY_RDEPENDS}"
RDEPENDS:${PN}:append:openvix = " ${LEGACY_RDEPENDS}"

PACKAGECONFIG ??= ""
PACKAGECONFIG:append:dreamone = " dreamnextgen"
PACKAGECONFIG:append:dreamtwo = " dreamnextgen"
PACKAGECONFIG:append:gtmedia-combo = " dreamnextgen"
PACKAGECONFIG[dreamnextgen] = "--enable-dreamnextgen,--disable-dreamnextgen,alsa-lib"

FFMPEG_EXT_LDFLAGS = " \
    -L${STAGING_LIBDIR}/ffmpeg-ext \
    -Wl,-rpath,/usr/lib/ffmpeg-ext \
    -Wl,-rpath-link,${STAGING_LIBDIR}/ffmpeg-ext \
"
LDFLAGS:append:openbh = "${FFMPEG_EXT_LDFLAGS}"
LDFLAGS:append:openvix = "${FFMPEG_EXT_LDFLAGS}"

PKG_CONFIG_PATH:prepend:openbh = "${STAGING_LIBDIR}/ffmpeg-ext/pkgconfig:"
PKG_CONFIG_PATH:prepend:openvix = "${STAGING_LIBDIR}/ffmpeg-ext/pkgconfig:"

INSANE_SKIP:${PN} += "ldflags rpaths"

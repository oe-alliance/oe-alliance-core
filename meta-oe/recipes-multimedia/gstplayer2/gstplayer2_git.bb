SUMMARY = "gstplayer2 - GStreamer media player for E2iPlayer and ServiceApp"
DESCRIPTION = "Command line media player on top of GStreamer 1.x: the front end (E2iPlayer, ServiceApp) \
sends commands on stdin and reads JSON lines on stderr; picture and sound go to the receiver's decoders \
through the GStreamer sinks of the image."
HOMEPAGE = "https://github.com/oe-mirrors/gstplayer2"
SECTION = "multimedia"
LICENSE = "GPL-2.0-or-later"
LIC_FILES_CHKSUM = "file://LICENSE;md5=b234ee4d69f5fce4486a80fdaf4a4263"

DEPENDS = "gstreamer1.0 gstreamer1.0-plugins-base"
# ifd:// (files still being downloaded) and the subtitle sink of -e
RRECOMMENDS:${PN} = "gst-ifdsrc gstreamer1.0-plugin-subsink"

inherit gittag pkgconfig

SRCREV = "${AUTOREV}"

# The package version comes from the last tag: the release workflow tags every
# new gstplayer2 version (the "version" of GSTPLAYER_EXTENDED) as v<version>,
# gittag drops the "v" -> e.g. 10024-git52+aec317d
PV = "git"
PKGV = "${GITPKGVTAG}"

SRC_URI = "git://github.com/oe-mirrors/gstplayer2.git;protocol=https;branch=master"

# the Makefile takes CC, CFLAGS, LDFLAGS and PKG_CONFIG of the toolchain
EXTRA_OEMAKE = "-C ${S}/gstplayer2 prefix=${prefix} bindir=${bindir}"

do_compile() {
    oe_runmake
}

do_install() {
    oe_runmake install DESTDIR=${D}
}

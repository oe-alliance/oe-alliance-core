SUMMARY = "gst-ifdsrc - GStreamer source element ifd:// for growing files"
DESCRIPTION = "GStreamer source element ifd://<fd> that reads a file which is still being downloaded \
(E2iPlayer's buffering download): it waits for new data instead of ending. Used by gstplayer2."
HOMEPAGE = "https://github.com/oe-mirrors/gstplayer2"
SECTION = "multimedia"
LICENSE = "LGPL-2.0-or-later"
LIC_FILES_CHKSUM = "file://COPYING;md5=9ec28527f3d544b51ceb0e1907d0bf3f"

DEPENDS = "gstreamer1.0 gstreamer1.0-plugins-base"

inherit autotools pkgconfig gittag

SRCREV = "${AUTOREV}"
# own version (configure.ac); the v<n> tags of the repository are gstplayer2 versions
PV = "1.1.3+git"
PKGV = "1.1.3+git${GITPKGV}"

SRC_URI = "git://github.com/oe-mirrors/gstplayer2.git;protocol=https;branch=master"

S = "${UNPACKDIR}/${BP}/gst-ifdsrc"

FILES:${PN} += "${libdir}/gstreamer-1.0/*.so"
FILES:${PN}-dev += "${libdir}/gstreamer-1.0/*.la"

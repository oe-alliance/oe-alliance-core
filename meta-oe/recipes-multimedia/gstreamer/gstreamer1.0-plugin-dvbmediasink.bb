DESCRIPTION = "gstreamer dvbmediasink plugin"
SECTION = "multimedia"
PRIORITY = "optional"
LICENSE = "GPL-2.0-only"
PACKAGE_ARCH = "${MACHINE_ARCH}"
LIC_FILES_CHKSUM = "file://COPYING;md5=7fbc338309ac38fefcd64b04bb903e34"

DEPENDS = "glib-2.0-native gstreamer1.0 gstreamer1.0-plugins-base libdca"

GSTVERSION = "1.0"
PR = "r1"

SRC_URI = "git://github.com/oe-alliance/gstreamer1.0-plugin-dvbmediasink.git;branch=openatv-dev;protocol=https"

# Add AVC3 & multiple sps, fix dts core frames and driver playback issues, TrueHD passthrough.
DVBMEDIASINK_PATCHES = " \
    file://0002-dvbvideosink-h264-avc3-multiple-sps.patch \
    file://0003-dvbaudiosink-vuplus-pad-dts-core-frames.patch \
    file://0004-dvbaudiosink-dts-driver-fixes.patch \
    file://0005-dvbaudiosink-ddplus-switch-keep-decoder.patch \
    file://0006-dvbaudiosink-truehd-passthrough.patch \
"
SRC_URI:append:openbh = " ${DVBMEDIASINK_PATCHES}"
SRC_URI:append:openvix = " ${DVBMEDIASINK_PATCHES}"

PR:append:openbh = ".8"
PR:append:openvix = ".8"

inherit gitpkgv

PV = "${GSTVERSION}+git"
PKGV = "${GSTVERSION}+git${GITPKGV}"

# added to have al m4 macro's into build when using bitbake with -b option.
# Then proceeding to full image build or at least package build with recipes parsing is not needed.
do_configure:prepend() {
    ln -sf ${STAGING_DATADIR_NATIVE}/aclocal/*.m4 ${S}/m4/
}

do_configure:prepend() {
    sed -i 's/AC_INIT.*$/AC_INIT(gst-plugin-dvbmediasink, 1.0.0, @pli4)/' ${S}/configure.ac
    sed -i 's/AM_INIT_AUTOMAKE.*$/AM_INIT_AUTOMAKE([foreign])/' ${S}/configure.ac
    touch ${S}/NEWS
    touch ${S}/README
    touch ${S}/AUTHORS
    touch ${S}/ChangeLog
}

inherit autotools pkgconfig

FILES:${PN} = "${libdir}/gstreamer-${GSTVERSION}/*.so* ${sysconfdir}/gstreamer/aactranscode"
FILES:${PN}-dev += "${libdir}/gstreamer-${GSTVERSION}/*.la"
FILES:${PN}-staticdev += "${libdir}/gstreamer-${GSTVERSION}/*.a"
FILES:${PN}-dbg += "${libdir}/gstreamer-${GSTVERSION}/.debug"

EXTRA_OECONF = "${DVBMEDIASINK_CONFIG} --with-gstversion=${GSTVERSION} --with-machine=${MACHINE} --with-socfamily=${SOC_FAMILY}"

pkg_preinst:${PN}:prepend () {
	if [ -d "/.cache/gstreamer-1.0" ]
	then
		rm -rf "/.cache/gstreamer-1.0"
	fi
	if [ -d "/home/root/.cache/gstreamer-1.0" ]
	then
		rm -rf "/home/root/.cache/gstreamer-1.0"
	fi
}

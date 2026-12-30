DESCRIPTION = "gstreamer dvbmediasink plugin"
SECTION = "multimedia"
PRIORITY = "optional"
LICENSE = "GPL-2.0-only"
PACKAGE_ARCH = "${MACHINEBUILD}"
LIC_FILES_CHKSUM = "file://COPYING;md5=7fbc338309ac38fefcd64b04bb903e34"

DEPENDS = "gstreamer1.0 gstreamer1.0-plugins-base libdca"

GSTVERSION = "1.0"
PR = "r3"

SRC_URI = "git://github.com/oe-alliance/gstreamer1.0-plugin-dvbmediasink.git;branch=8.0-next;protocol=https"

# The AB-COM Two uses the software codec interface from openatv-dev.
DEPENDS:append:abcomtwo = " glib-2.0-native"
SRC_URI:abcomtwo = "git://github.com/oe-alliance/gstreamer1.0-plugin-dvbmediasink.git;branch=openatv-dev;protocol=https"

# 8.0-next already includes AVC3, DTS framing and the DD+ decoder fix.
DVBMEDIASINK_AUDIO_MACHINES = "vu7376 vu7376duo vuuno4k vuuno4kse vuzero4k vuduo4klite gb7252 gb72604"
DVBMEDIASINK_AUDIO_PATCHES = " \
    file://0004-dvbaudiosink-dts-driver-fixes.patch \
    file://0006-dvbaudiosink-truehd-passthrough.patch \
"
DVBMEDIASINK_PATCHES = "${@bb.utils.contains_any('MACHINE', d.getVar('DVBMEDIASINK_AUDIO_MACHINES'), d.getVar('DVBMEDIASINK_AUDIO_PATCHES'), '', d)}"
SRC_URI:append:openbh = " ${DVBMEDIASINK_PATCHES}"
SRC_URI:append:openvix = " ${DVBMEDIASINK_PATCHES}"

PR:append:openbh = ".8"
PR:append:openvix = ".8"

inherit gitpkgv

PV = "${GSTVERSION}+git"
PKGV = "${GSTVERSION}+git${GITPKGV}"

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

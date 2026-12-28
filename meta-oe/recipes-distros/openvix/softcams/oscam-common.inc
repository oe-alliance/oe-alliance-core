# Stuff applying to all oscams on image

require softcam.inc
inherit cmake

FILESEXTRAPATHS:prepend := "${THISDIR}/enigma2-plugin-softcams-oscam:"

SRC_URI += " \
            file://OSCAM-LICENSE \
            file://init.oscam-generic \
            file://${CAMNAME}/ \
"

LICENSE = "GPL-3.0-only"
LIC_FILES_CHKSUM = "file://${UNPACKDIR}/OSCAM-LICENSE;md5=d32239bcb673463ab874e80d47fae504"

CONFFILES:${PN} ?= "/etc/tuxbox/config/${CAMNAME}"

PACKAGE_ARCH = "${TUNE_PKGARCH}"

DEPENDS += "libusb openssl"
RDEPENDS:${PN} += "libusb1"

# The cam needs the dmxcsa module, and its loader in dmxcsa.
# The RRECOMMENDS on the module adds nothing to install, but keeps the cam out
# of the machine specific checksum of dmxcsa (see sstate_rundepfilter in
# oe/sstatesig.py), so it is not rebuilt for every box.
RDEPENDS:${PN} += "dmxcsa"
RRECOMMENDS:${PN} += "kernel-module-dmxcsa"

EXTRA_OECMAKE += "\
	-DWEBIF=1 \
	-DWEBIF_LIVELOG=1 \
	-DWEBIF_JQUERY=1 \
	-DTOUCH=1 \
	-DLCDSUPPORT=1 \
	-DLEDSUPPORT=1 \
	-DWITH_SSL=1 \
	-DWITH_STAPI=0 \
	-DHAVE_LIBUSB=1 \
	-DSTATIC_LIBUSB=0 \
	-DMODULE_CONSTCW=1 \
	-DMODULE_STREAMRELAY=0 \
	-DWITH_EXTENDED_CW=1 \
	${@bb.utils.contains_any("TUNE_FEATURES", "neon simd", "-DWITH_ARM_NEON=1", "", d)} \
"

do_configure:prepend () {
	cp ${UNPACKDIR}/init.oscam-generic ${S}/init.${CAMNAME}
	perl -i -pe 's:DEFAULT_HTTP_PORT[ \t]*?8888:DEFAULT_HTTP_PORT 83:g' ${S}/oscam-config-global.c
}

do_install () {
	install -d ${D}/${bindir}
	install -d ${D}/usr/softcams
	install -m 0755 ${WORKDIR}/build/oscam ${D}/usr/softcams/${CAMNAME}
	install -d ${D}/${sysconfdir}/tuxbox/config/${CAMNAME}
	[[ -e ${UNPACKDIR}/${CAMNAME} ]] && install -m 0644 ${UNPACKDIR}/${CAMNAME}/* ${D}/${sysconfdir}/tuxbox/config/${CAMNAME} 2>/dev/null || true
	[[ -e ${D}/${sysconfdir}/tuxbox/config/${CAMNAME}/Sample.configs ]] && rm ${D}/${sysconfdir}/tuxbox/config/${CAMNAME}/Sample.configs 2>/dev/null || true
}

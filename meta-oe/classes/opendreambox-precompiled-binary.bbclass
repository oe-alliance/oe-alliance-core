require conf/license/license-close.inc

SRC_URI += "https://source.mynonpublic.com/dreambox/${PN}_${PV}_${PACKAGE_ARCH}.tar.bz2;name=${PACKAGE_ARCH}"

S = "${UNPACKDIR}/${PN}_${PV}_${PACKAGE_ARCH}"

PACKAGES = "${PN}"

INHIBIT_PACKAGE_STRIP = True
INHIBIT_PACKAGE_DEBUG_SPLIT = True
INHIBIT_SYSROOT_STRIP = True

INSANE_SKIP:${PN}:append = " already-stripped"

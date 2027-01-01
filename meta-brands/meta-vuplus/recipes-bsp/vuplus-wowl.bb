SUMMARY = "WOWL"
MAINTAINER = "vuplus team"
require conf/license/license-close.inc

PV = "1.0"
PR = "r1"
SRC_REV = ""

SRC_URI = "\
   file://wowl.sh \
"

S = "${UNPACKDIR}"

do_install() {
    install -d ${D}/etc/init.d \
    ${D}/usr/bin \
    ${D}${sysconfdir}/rc0.d 
    install -m 0755 ${S}/wowl.sh ${D}/etc/init.d/wowl.sh
    ln -sf   ../init.d/wowl.sh ${D}${sysconfdir}/rc0.d/K32wowl.sh
}

INHIBIT_PACKAGE_STRIP = True
INHIBIT_PACKAGE_DEBUG_SPLIT = True
FILES:${PN} = "/"

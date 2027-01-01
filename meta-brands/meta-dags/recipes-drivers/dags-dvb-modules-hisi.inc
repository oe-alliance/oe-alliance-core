SUMMARY = "Hardware drivers for ${MACHINEBUILD}"
SECTION = "base"
PRIORITY = "required"
require conf/license/license-close.inc
PACKAGE_ARCH = "${MACHINE_ARCH}"

inherit hisi-hifb-wqhd

PV = "${KV}+${SRCDATE}"
PR = "r1"

SRC_URI = "https://source.mynonpublic.com/dags/${MACHINEBUILD}-hiko-${SRCDATE}.tar.gz \
	file://modules"

S = "${UNPACKDIR}/lib/modules/${KV}/extra"

INHIBIT_PACKAGE_STRIP = True
INHIBIT_PACKAGE_DEBUG_SPLIT = True

FILES:${PN} += "${sysconfdir}/modules-load.d/_${MACHINEBUILD}.conf"
FILES:${PN} += "/lib/modules/${KV}/extra"

do_compile() {
}
do_populate_sysroot() {
}

do_install() {
    install -d ${D}/lib/modules/${KV}/extra
    install -d ${D}/lib/modules/${KV}/extra/sata
    install -d ${D}/lib/modules/${KV}/extra/usb
    install -m 0644 ${S}/*.ko ${D}/lib/modules/${KV}/extra
    install -m 0755  ${S}/load ${D}/lib/modules/${KV}/extra
    hisi_hifb_wqhd_patch "${D}/lib/modules/${KV}/extra/hi_fb.ko" "${D}/lib/modules/${KV}/extra/load"
    install -d ${D}/${sysconfdir}/modules-load.d
    install -m 0644 ${UNPACKDIR}/modules ${D}${sysconfdir}/modules-load.d/_${MACHINEBUILD}.conf
}

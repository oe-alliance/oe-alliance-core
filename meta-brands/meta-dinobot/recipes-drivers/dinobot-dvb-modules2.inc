SUMMARY = "Hardware drivers for ${MACHINE}"
SECTION = "base"
PRIORITY = "required"
require conf/license/license-close.inc
PACKAGE_ARCH = "${MACHINE_ARCH}"

PV = "${KV}+${SRCDATE}"
PR = "r2"

SRC_URI = "https://source.mynonpublic.com/dinobot/${MACHINE}-drivers-${KV}-${SRCDATE}.tar.gz \
    file://loadmodules.sh \
"

S = "${UNPACKDIR}/hiko"

INITSCRIPT_NAME = "loadmodules"
INITSCRIPT_PARAMS = "start 05 S ."

inherit update-rc.d hisi-hifb-wqhd

INHIBIT_PACKAGE_STRIP = True
INHIBIT_PACKAGE_DEBUG_SPLIT = True

FILES:${PN} += "${nonarch_base_libdir}/modules/${KV}/extra"
FILES:${PN} += "/usr/bin/komession"
FILES:${PN} += "${sysconfdir}/init.d"
FILES:${PN} += "${sysconfdir}/modules-load.d"

do_compile() {
}
do_populate_sysroot() {
}

do_package_qa() {
}

do_install() {
    install -d ${D}${nonarch_base_libdir}/modules/${KV}/extra
    install -d ${D}/usr/bin
    install -m 0644 ${S}/*.ko ${D}${nonarch_base_libdir}/modules/${KV}/extra
    install -m 0644 ${S}/dvbmodule ${D}${nonarch_base_libdir}/modules/${KV}/extra
    install -m 0755 ${S}/komession ${D}/usr/bin
    install -m 0755  ${S}/load ${D}${nonarch_base_libdir}/modules/${KV}/extra
    hisi_hifb_wqhd_patch "${D}${nonarch_base_libdir}/modules/${KV}/extra/hi_fb.ko" "${D}${nonarch_base_libdir}/modules/${KV}/extra/load"
    install -d ${D}${sysconfdir}/init.d/
    install -m 0755 ${UNPACKDIR}/loadmodules.sh ${D}${sysconfdir}/init.d/loadmodules
}

INSANE_SKIP:${PN} += "already-stripped ldflags"

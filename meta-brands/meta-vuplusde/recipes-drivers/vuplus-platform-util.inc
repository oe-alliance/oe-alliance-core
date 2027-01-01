SUMMARY = "Platform Util drivers for ${MACHINE}"
SECTION = "base"
PRIORITY = "required"
PACKAGE_ARCH := "${MACHINE}"
require conf/license/license-close.inc

PV = "${KV}+${SRCDATE}"
PR = "r0"

INHIBIT_PACKAGE_STRIP = True
INHIBIT_PACKAGE_DEBUG_SPLIT = True

SRC_URI = " \
    https://source.mynonpublic.com/vuplus.de/drivers/platform-util-${MACHINE}-${SRCDATE}.zip \
    file://${INITSCRIPT_NAME}.sysvinit \
"
S = "${UNPACKDIR}/platform"

do_install() {
    install -d ${D}/home/root/platform
    install -m 0755 ${S}/* ${D}/home/root/platform
    install -d ${D}/etc/init.d
    install -m 0755 ${UNPACKDIR}/${INITSCRIPT_NAME}.sysvinit ${D}/etc/init.d/${INITSCRIPT_NAME}
}

do_package_qa() {
}
do_populate_sysroot() {
}

FILES:${PN} = "/home/root/platform /etc/init.d"

INITSCRIPT_NAME = "vuplus-platform-util"
require recipes-bsp/platform-startup/platform-startup.inc

INSANE_SKIP:${PN} += "already-stripped"

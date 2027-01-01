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
    https://source.mynonpublic.com/gigablue/drivers/platform-util-${MACHINE}pro-${KV}-${SRCDATE}.zip \
    file://${INITSCRIPT_NAME}.sysvinit \
"
S = "${UNPACKDIR}/platform"

do_install() {
    install -d ${D}/home/root/platform
    install -m 0755 ${S}/* ${D}/home/root/platform
}

do_package_qa() {
}
do_populate_sysroot() {
}

FILES:${PN} = "/home/root/platform /etc/init.d"

require gigablue-platform-init.inc

INSANE_SKIP:${PN} += "already-stripped"

SUMMARY = "${MACHINE} parameters files"
SECTION = "base"
PRIORITY = "required"
require conf/license/license-close.inc
PR = "${SRCDATE}"
PACKAGE_ARCH = "${MACHINE_ARCH}"

inherit deploy

SRC_URI = "https://source.mynonpublic.com/zgemma/zgemma-recovery-${HICHIPSET}-${SRCDATE}.zip"

S = "${UNPACKDIR}"

ALLOW_EMPTY:${PN} = "1"
do_configure[nostamp] = True

do_deploy() {
    install -d ${DEPLOY_DIR_IMAGE}/zgemma-partitions-${MACHINE_DRIVER}/${MACHINE_DRIVER}
    install -m 0755 ${S}/recovery-${MACHINE_DRIVER}.bin ${DEPLOY_DIR_IMAGE}/zgemma-partitions-${MACHINE_DRIVER}/${MACHINE_DRIVER}/recovery.bin
}

addtask deploy before do_package after do_install

INSANE_SKIP:${PN} += "already-stripped"

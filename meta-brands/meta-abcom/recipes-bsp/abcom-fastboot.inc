SUMMARY = "${MACHINEBUILD} fastboot files"
SECTION = "base"
PRIORITY = "required"
require conf/license/license-close.inc
PR = "${SRCDATE}"
PACKAGE_ARCH = "${MACHINEBUILD}"

inherit deploy

SRC_URI = "https://source.mynonpublic.com/abcom/${MACHINEBUILD}-fastboot-${SRCDATE}.zip"

S = "${UNPACKDIR}"

ALLOW_EMPTY:${PN} = "1"
do_configure[nostamp] = True

do_install() {
    install -d ${D}/usr/share
    install -m 0755 ${S}/fastboot.bin ${D}/usr/share/fastboot.bin
}

do_deploy() {
    install -d ${DEPLOY_DIR_IMAGE}/abcom-partitions-${MACHINEBUILD}/${MACHINEBUILD}
    install -m 0755 ${S}/fastboot.bin ${DEPLOY_DIR_IMAGE}/abcom-partitions-${MACHINEBUILD}/fastboot.bin
    install -m 0755 ${S}/${MACHINEBUILD}/fastboot.bin ${DEPLOY_DIR_IMAGE}/abcom-partitions-${MACHINEBUILD}/${MACHINEBUILD}/fastboot.bin
}

addtask deploy before do_package after do_install

INSANE_SKIP:${PN} += "already-stripped"

FILES:${PN} = "/usr/share"

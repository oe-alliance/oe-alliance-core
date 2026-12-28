SUMMARY = "Expose the running GTX raw-kernel system to OE-Alliance MultiBoot"
LICENSE = "MIT"
LIC_FILES_CHKSUM = "file://${COMMON_LICENSE_DIR}/MIT;md5=0835ade698e0bcf8506ecda2f7b4f302"
COMPATIBLE_MACHINE = "^(gtcombo|gtxcombo)$"
PACKAGE_ARCH = "${MACHINE_ARCH}"
PR = "r6"
SRC_URI = "file://gtx-multiboot file://flash-kernel"
S = "${UNPACKDIR}"
# resizerootfs: the SD card of the GT Combo, also brought to installed boxes by an online update
RDEPENDS:${PN} += "resizerootfs gtx-bootmenu ofgwrite util-linux-sfdisk util-linux-partx e2fsprogs-resize2fs python3-core python3-compression python3-crypt"
RDEPENDS:${PN}:append:gtxcombo = " gtx-uboot"
inherit update-rc.d
INITSCRIPT_NAME = "gtx-multiboot"
INITSCRIPT_PARAMS = "start 41 S ."

do_install() {
    install -D -m 0755 ${UNPACKDIR}/gtx-multiboot ${D}${sysconfdir}/init.d/gtx-multiboot
    install -D -m 0755 ${UNPACKDIR}/flash-kernel ${D}${sbindir}/flash-kernel
}

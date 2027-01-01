SUMMARY = "Grow the root file system of the SD card or USB stick on the first start"
DESCRIPTION = "The image has a small root partition. The first start grows it to the end of the card, and the ext4 file system with it, online and once. The eMMC and partitions of the boot menu stay as they are."
LICENSE = "MIT"
LIC_FILES_CHKSUM = "file://${COMMON_LICENSE_DIR}/MIT;md5=0835ade698e0bcf8506ecda2f7b4f302"

COMPATIBLE_MACHINE = "^(gtcombo|gtxcombo|amlx3sd|amlx4sd|amlgxlsd)$"
PACKAGE_ARCH = "${MACHINE_ARCH}"
INHIBIT_DEFAULT_DEPS = True

SRC_URI = "file://resizerootfs"
S = "${UNPACKDIR}"

inherit update-rc.d

# after checkroot (S05), before the volatile setup and the services
INITSCRIPT_NAME = "resizerootfs"
INITSCRIPT_PARAMS = "start 07 S ."

do_install() {
    install -Dm 0755 ${S}/resizerootfs ${D}${sysconfdir}/init.d/resizerootfs
}

RDEPENDS:${PN} = "util-linux-sfdisk util-linux-partx e2fsprogs-resize2fs"

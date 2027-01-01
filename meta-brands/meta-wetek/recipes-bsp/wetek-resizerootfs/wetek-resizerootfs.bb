SUMMARY = "Grow the root partition of the SD card on the first boot"
DESCRIPTION = "The SD card image has a 1 GiB root partition. On the first boot the init script grows the partition to the end of the card and the ext4 filesystem with it, online and once."
LICENSE = "MIT"
LIC_FILES_CHKSUM = "file://${COMMON_LICENSE_DIR}/MIT;md5=0835ade698e0bcf8506ecda2f7b4f302"

COMPATIBLE_MACHINE = "^(wetek-gxbb|wetek-linux310)$"
PACKAGE_ARCH = "${MACHINE_ARCH}"
INHIBIT_DEFAULT_DEPS = True

SRC_URI = "file://wetek-resizerootfs"
S = "${UNPACKDIR}"

inherit update-rc.d

# after checkroot (S05), before the volatile setup and the services
INITSCRIPT_NAME = "wetek-resizerootfs"
INITSCRIPT_PARAMS = "start 07 S ."

do_install() {
    install -Dm 0755 ${S}/wetek-resizerootfs ${D}${sysconfdir}/init.d/wetek-resizerootfs
}

RDEPENDS:${PN} = "util-linux-sfdisk util-linux-resizepart e2fsprogs-resize2fs"

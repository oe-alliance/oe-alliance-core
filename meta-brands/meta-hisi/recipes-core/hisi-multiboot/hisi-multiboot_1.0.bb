SUMMARY = "Name for the partition with the STARTUP files of the running MultiBoot storage"
LICENSE = "GPL-2.0-or-later"
LIC_FILES_CHKSUM = "file://${COMMON_LICENSE_DIR}/GPL-2.0-or-later;md5=fed54355545ffd980b814dab4a3b312c"

SRC_URI = "file://hisi-multiboot.init"
S = "${UNPACKDIR}"

inherit allarch update-rc.d

INITSCRIPT_NAME = "hisi-multiboot.sh"
# after udev, it creates /dev/block/by-name too
INITSCRIPT_PARAMS = "start 06 S ."

do_install() {
    install -D -m 0755 ${UNPACKDIR}/hisi-multiboot.init ${D}${sysconfdir}/init.d/hisi-multiboot.sh
}

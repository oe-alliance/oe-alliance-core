SUMMARY = "Boot menu and slot start of the generic Allwinner SD card"
LICENSE = "GPL-3.0-only"
LIC_FILES_CHKSUM = "file://${COMMON_LICENSE_DIR}/GPL-3.0-only;md5=c79ff39f19dfec6d293b95dea7b07891"
COMPATIBLE_MACHINE = "^allwinnersd$"
PACKAGE_ARCH = "${MACHINE_ARCH}"
# r1: stray IR noise (0x7fffffff) neither starts auto mode nor gets taught
PR = "r1"

SRC_URI = "file://init.sh file://allwinnersd.py"
S = "${UNPACKDIR}"

ALLWINNERSD_RECEIVER_NAME ?= "${MACHINE_NAME}"

do_install() {
    install -Dm0755 ${S}/init.sh ${D}/init
    install -Dm0755 ${S}/allwinnersd.py ${D}${libdir}/allwinnersd/allwinnersd.py
    sed -i 's/^RECEIVER = "@RECEIVER@"$/RECEIVER = "${ALLWINNERSD_RECEIVER_NAME}"/' ${D}${libdir}/allwinnersd/allwinnersd.py
    grep -qx 'RECEIVER = "${ALLWINNERSD_RECEIVER_NAME}"' ${D}${libdir}/allwinnersd/allwinnersd.py
}
FILES:${PN} = "/init ${libdir}/allwinnersd"
RDEPENDS:${PN} = "busybox python3-core python3-modules \
    util-linux-blkid util-linux-sfdisk util-linux-partx e2fsprogs-e2fsck e2fsprogs-resize2fs \
    kmod ir-keytable allwinnersd-boot-ui"

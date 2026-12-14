SUMMARY = "Boot menu, slot start and recovery of the generic S905X3 SD image"
LICENSE = "GPL-3.0-only"
LIC_FILES_CHKSUM = "file://${COMMON_LICENSE_DIR}/GPL-3.0-only;md5=c79ff39f19dfec6d293b95dea7b07891"
COMPATIBLE_MACHINE = "^amlx3sd$"
PACKAGE_ARCH = "${MACHINE_ARCH}"
PR = "r10"

SRC_URI = "file://init.sh file://amlx3sd.py file://amlx3sd-bootlog.py file://amlx3sd-network.sh"
S = "${UNPACKDIR}"

do_install() {
    install -Dm0755 ${S}/init.sh ${D}/init
    install -Dm0755 ${S}/amlx3sd.py ${D}${libdir}/amlx3sd/amlx3sd.py
    install -Dm0755 ${S}/amlx3sd-bootlog.py ${D}${libdir}/amlx3sd/amlx3sd-bootlog.py
    install -Dm0755 ${S}/amlx3sd-network.sh ${D}${base_sbindir}/amlx3sd-network
}
FILES:${PN} = "/init ${libdir}/amlx3sd ${base_sbindir}/amlx3sd-network"
RDEPENDS:${PN} = "busybox python3-core python3-modules \
    util-linux-blkid util-linux-sfdisk util-linux-partx e2fsprogs-e2fsck e2fsprogs-resize2fs dosfstools \
    kmod ir-keytable amlx3sd-recovery-ui gtx-hdmimode"

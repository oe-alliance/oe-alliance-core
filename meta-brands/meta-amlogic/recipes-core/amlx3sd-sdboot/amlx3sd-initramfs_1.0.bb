SUMMARY = "Boot menu, slot start and recovery of the generic SD images (amlx3sd, amlx4sd)"
LICENSE = "GPL-3.0-only"
LIC_FILES_CHKSUM = "file://${COMMON_LICENSE_DIR}/GPL-3.0-only;md5=c79ff39f19dfec6d293b95dea7b07891"
# SD images on the vendor kernel (amlsd) and on the mainline kernel (amlgx)
COMPATIBLE_MACHINE = "^(amlsd|amlgx)$"
PACKAGE_ARCH = "${MACHINE_ARCH}"
PR = "r34"

SRC_URI = "file://init.sh file://amlx3sd.py file://amlx3sd-bootlog.py file://amlx3sd-network.sh"
S = "${UNPACKDIR}"

do_install() {
    install -Dm0755 ${S}/init.sh ${D}/init
    install -Dm0755 ${S}/amlx3sd.py ${D}${libdir}/amlx3sd/amlx3sd.py
    # The flash ZIPs and the image list are per machine.
    sed -i 's/^MACHINE = "@MACHINE@"$/MACHINE = "${MACHINE}"/' ${D}${libdir}/amlx3sd/amlx3sd.py
    grep -qx 'MACHINE = "${MACHINE}"' ${D}${libdir}/amlx3sd/amlx3sd.py
    sed -i 's/^RECEIVER = "@RECEIVER@"$/RECEIVER = "${AMLSD_RECEIVER_NAME}"/' ${D}${libdir}/amlx3sd/amlx3sd.py
    grep -qx 'RECEIVER = "${AMLSD_RECEIVER_NAME}"' ${D}${libdir}/amlx3sd/amlx3sd.py
    sed -i 's/^LABEL = "@LABEL@"$/LABEL = "${AMLSD_LABEL}"/' ${D}${libdir}/amlx3sd/amlx3sd.py
    grep -qx 'LABEL = "${AMLSD_LABEL}"' ${D}${libdir}/amlx3sd/amlx3sd.py
    install -Dm0755 ${S}/amlx3sd-bootlog.py ${D}${libdir}/amlx3sd/amlx3sd-bootlog.py
    install -Dm0755 ${S}/amlx3sd-network.sh ${D}${base_sbindir}/amlx3sd-network
}
FILES:${PN} = "/init ${libdir}/amlx3sd ${base_sbindir}/amlx3sd-network"
RDEPENDS:${PN} = "busybox python3-core python3-modules \
    util-linux-blkid util-linux-sfdisk util-linux-partx e2fsprogs-e2fsck e2fsprogs-resize2fs e2fsprogs-mke2fs dosfstools \
    kmod ir-keytable amlx3sd-recovery-ui gtx-hdmimode"
# Mainline kernel: meson-drm drives HDMI, there is no vendor HDMI driver to set up.
RDEPENDS:${PN}:remove:amlgx = "gtx-hdmimode"

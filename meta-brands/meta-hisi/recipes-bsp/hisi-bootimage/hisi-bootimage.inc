# Boot image for the eMMC partition exrootfs. The recipe of the machine sets SUMMARY, COMPATIBLE_MACHINE, the checksum
# and BOOT_VERSION: it is in the name of the kernel image (31 characters), an update shows it next to its own one.
DESCRIPTION = "Kernel, device tree and initramfs in the container that the loader of the box reads."
LICENSE = "MIT"
LIC_FILES_CHKSUM = "file://${COMMON_LICENSE_DIR}/MIT;md5=0835ade698e0bcf8506ecda2f7b4f302"
PACKAGE_ARCH = "${MACHINE_ARCH}"
inherit deploy nopackages python3native

# boot-header.bin: ADVCA and Android header of the kernel partition of the box (its first 0x6000
# bytes), boot-signature.bin: the 256 bytes behind the ramdisk. The loader reads the sizes from
# there and does not check the signature.
SRC_URI = "${HISI_SOURCE_MIRROR}/${MACHINE}-boot-${PV}.tar.xz;name=boot \
    file://mkbootimage.py \
"
S = "${UNPACKDIR}"

do_configure[noexec] = True
do_install[noexec] = True
do_compile[depends] += "virtual/kernel:do_deploy hisi-initramfs:do_deploy"
do_compile() {
    ${PYTHON} ${S}/mkbootimage.py --header ${S}/boot-header.bin --signature ${S}/boot-signature.bin \
        --zimage ${DEPLOY_DIR_IMAGE}/zImage --dtb ${DEPLOY_DIR_IMAGE}/${KERNEL_DEVICETREE} \
        --ramdisk ${DEPLOY_DIR_IMAGE}/hisi-initramfs-${MACHINE}.cpio.xz \
        --name "${MACHINE} boot ${BOOT_VERSION}" --output ${B}/exrootfs-${MACHINE}.img
}
do_deploy() {
    install -m 0644 ${B}/exrootfs-${MACHINE}.img ${DEPLOYDIR}/
}
addtask deploy after do_compile before do_build

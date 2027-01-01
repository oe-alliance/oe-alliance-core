SUMMARY = "Multiboot kernel of WeTek receivers (kernel.bin)"
DESCRIPTION = "Legacy multi-file uImage for the vendor U-Boot: the gzip \
compressed kernel, the slot initramfs and the device tree. The boot script \
reads it raw from the kernel partition (p2) and starts it with bootm. \
ofgwrite and the recovery write it there as kernel.bin."
LICENSE = "MIT"
LIC_FILES_CHKSUM = "file://${COMMON_LICENSE_DIR}/MIT;md5=0835ade698e0bcf8506ecda2f7b4f302"
COMPATIBLE_MACHINE = "^wetek-gxbb$"
PACKAGE_ARCH = "${MACHINE_ARCH}"
PR = "r0"

inherit deploy nopackages

DEPENDS = "u-boot-tools-native"
do_compile[depends] += "virtual/kernel:do_deploy wetek-slot-initramfs:do_image_complete"

S = "${UNPACKDIR}"
B = "${WORKDIR}/build"
do_configure[noexec] = True

# The device tree with the tuner detection (3-wetek/0041)
WETEK_KERNEL_DTB ?= "${WETEK_DTB_BASE}-auto.dtb"

do_compile() {
    gzip -9 -n -c ${DEPLOY_DIR_IMAGE}/${KERNEL_IMAGETYPE} > Image.gz
    mkimage -A arm64 -O linux -T multi -C gzip \
        -a ${WETEK_KERNEL_LOADADDR} -e ${WETEK_KERNEL_LOADADDR} -n "Linux ${MACHINE}" \
        -d Image.gz:${DEPLOY_DIR_IMAGE}/wetek-slot-initramfs-${MACHINE}.cpio.gz:${DEPLOY_DIR_IMAGE}/${WETEK_KERNEL_DTB} \
        kernel.bin
    size=$(stat -c %s kernel.bin)
    partitionSize=$(expr ${WETEK_KERNEL_PART_MIB} \* 1048576)
    [ "$size" -le "$partitionSize" ] || bbfatal "kernel.bin ($size bytes) does not fit the kernel partition"
    # ofgwrite requires a full partition image for the kernel shared by all slots.
    truncate -s "$partitionSize" kernel.bin
}

do_deploy() {
    install -D -m 0644 ${B}/kernel.bin ${DEPLOYDIR}/wetek-kernel/kernel.bin
}
addtask deploy after do_compile before do_build

SUMMARY = "Kernel of the first WeTek Play and WeTek Core for the U-Boot (kernel.img)"
DESCRIPTION = "Play: legacy uImage of the compressed kernel with the slot \
initramfs and the device tree behind it. Core: Android boot image with the \
kernel as uImage and the device tree as second stage. LibreELEC built both \
this way. U-Boot loads it as kernel.img from the first FAT partition of the SD \
card."
LICENSE = "MIT"
LIC_FILES_CHKSUM = "file://${COMMON_LICENSE_DIR}/MIT;md5=0835ade698e0bcf8506ecda2f7b4f302"
COMPATIBLE_MACHINE = "^wetek-linux310$"
PACKAGE_ARCH = "${MACHINE_ARCH}"
PR = "r1"

inherit deploy nopackages python3native

SRC_URI = "file://make-bootimg.py"

DEPENDS = "u-boot-tools-native"
do_compile[depends] += "virtual/kernel:do_deploy"

S = "${UNPACKDIR}"
B = "${WORKDIR}/build"
do_configure[noexec] = True

do_compile() {
    dtb="${DEPLOY_DIR_IMAGE}/${WETEK_DTS}.dtb"
    if [ "${WETEK_KERNEL_FORMAT}" = "bootimg" ]; then
        gzip -9nc ${DEPLOY_DIR_IMAGE}/Image-initramfs-${MACHINE}.bin > Image.gz
        mkimage -A arm -O linux -T kernel -C gzip \
            -a ${WETEKPLAY_KERNEL_LOADADDR} -e ${WETEKPLAY_KERNEL_LOADADDR} -n "openATV ${MACHINE}" \
            -d Image.gz uImage
        ${PYTHON} ${S}/make-bootimg.py uImage "$dtb" kernel.img
    else
        cat ${DEPLOY_DIR_IMAGE}/zImage-initramfs-${MACHINE}.bin "$dtb" > zImage-dtb
        mkimage -A arm -O linux -T kernel -C none \
            -a ${WETEKPLAY_KERNEL_LOADADDR} -e ${WETEKPLAY_KERNEL_LOADADDR} -n "openATV ${MACHINE}" \
            -d zImage-dtb kernel.img
    fi
    # The Play: U-Boot has it at 0x82000000 and moves it to 0x80008000, the
    # kernel unpacks itself below 0x84100000, where the boot logo lies. The
    # Core: 0x12000000, the boot logo at 0x15100000.
    size=$(stat -c %s kernel.img)
    [ "$size" -le 16777216 ] || bbfatal "kernel.img ($size bytes) is too large for the U-Boot"
}

do_deploy() {
    install -D -m 0644 ${B}/kernel.img ${DEPLOYDIR}/wetek-kernel/kernel.img
}
addtask deploy after do_compile before do_build

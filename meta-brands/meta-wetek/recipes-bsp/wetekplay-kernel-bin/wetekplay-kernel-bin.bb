SUMMARY = "Kernel of the WeTek Play for its U-Boot (kernel.img)"
DESCRIPTION = "Legacy uImage of the compressed kernel with the slot \
initramfs and the device tree behind it, as LibreELEC built it for this box. \
U-Boot loads it as kernel.img from the first FAT partition of the SD card."
LICENSE = "MIT"
LIC_FILES_CHKSUM = "file://${COMMON_LICENSE_DIR}/MIT;md5=0835ade698e0bcf8506ecda2f7b4f302"
COMPATIBLE_MACHINE = "^wetekplay$"
PACKAGE_ARCH = "${MACHINE_ARCH}"
PR = "r0"

inherit deploy nopackages

DEPENDS = "u-boot-tools-native"
do_compile[depends] += "virtual/kernel:do_deploy"

S = "${UNPACKDIR}"
B = "${WORKDIR}/build"
do_configure[noexec] = "1"

do_compile() {
    cat ${DEPLOY_DIR_IMAGE}/zImage-initramfs-${MACHINE}.bin ${DEPLOY_DIR_IMAGE}/wetekplay.dtb > zImage-dtb
    mkimage -A arm -O linux -T kernel -C none \
        -a ${WETEKPLAY_KERNEL_LOADADDR} -e ${WETEKPLAY_KERNEL_LOADADDR} -n "openATV ${MACHINE}" \
        -d zImage-dtb kernel.img
    # U-Boot has it at 0x82000000 and moves it to 0x80008000, the kernel
    # unpacks itself below 0x84100000, where the boot logo lies
    size=$(stat -c %s kernel.img)
    [ "$size" -le 16777216 ] || bbfatal "kernel.img ($size bytes) is too large for the U-Boot"
}

do_deploy() {
    install -D -m 0644 ${B}/kernel.img ${DEPLOYDIR}/wetek-kernel/kernel.img
}
addtask deploy after do_compile before do_build

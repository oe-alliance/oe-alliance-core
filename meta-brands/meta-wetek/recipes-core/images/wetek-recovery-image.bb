SUMMARY = "Recovery image of the WeTek Play2 and Hub (recovery.img on p4 of the SD card and the eMMC)"
DESCRIPTION = "Initramfs with the recovery (wetek-recovery), packed with the \
kernel and the device tree into recovery.img, a multi uImage like kernel.bin. \
The boot script starts it for STARTUP_ONCE, without a kernel or without a \
system. docs/RECOVERY.md"
LICENSE = "MIT"
COMPATIBLE_MACHINE = "^wetek-gxbb$"
inherit image

IMAGE_ROOTFS = "${WORKDIR}/rootfs"
IMAGE_NAME = "wetek-recovery-image-${MACHINE}"
IMAGE_LINK_NAME = ""
IMAGE_FEATURES = ""
IMAGE_LINGUAS = ""
IMAGE_FSTYPES = "cpio.gz"
PACKAGE_INSTALL = "base-files base-passwd busybox busybox-udhcpc wetek-recovery \
    kernel-module-meson-ir kernel-module-ir-nec-decoder kernel-module-${WETEK_RC_KEYMAP} kernel-module-exfat \
    ${WETEK_IR_DECODERS}"
NO_RECOMMENDATIONS = "1"
IMAGE_ROOTFS_SIZE = "8192"
IMAGE_ROOTFS_EXTRA_SPACE = "0"
IMAGE_OVERHEAD_FACTOR = "1.0"

DEPENDS += "u-boot-tools-native"
do_rootfs[depends] += "wetek-bootini:do_deploy wetek-bootmenu:do_deploy"

ROOTFS_POSTPROCESS_COMMAND += "wetek_recovery_rootfs"
wetek_recovery_rootfs() {
    install -d -m 1777 ${IMAGE_ROOTFS}/tmp
    install -d ${IMAGE_ROOTFS}/run ${IMAGE_ROOTFS}/root
    ln -sf ${base_sbindir}/wetek-recovery-init ${IMAGE_ROOTFS}/init
    rm -f ${IMAGE_ROOTFS}${sysconfdir}/resolv.conf
    : > ${IMAGE_ROOTFS}${sysconfdir}/resolv.conf
    # boot files of an eMMC installation: boot.scr for the raw eMMC boot area
    # (make-bootscript.py, SD card kernel partition at its default 68 MiB),
    # settings.txt, bootmenu.bin, splash.bmp
    install -d ${IMAGE_ROOTFS}/usr/share/wetek-recovery/emmc
    python3 ${DEPLOY_DIR_IMAGE}/wetek-boot/make-bootscript.py ${DEPLOY_DIR_IMAGE}/wetek-boot/boot-emmc.cmd.in \
        ${DEPLOY_DIR_IMAGE}/wetek-boot/bootmenu.bin ${WORKDIR}/boot-emmc.cmd
    ! grep -q "@[A-Z_]*@" ${WORKDIR}/boot-emmc.cmd
    # wetek_scriptimage of wetek-sdimage.bbclass
    if [ "${WETEK_UBOOT_2016}" = "1" ]; then
        python3 ${DEPLOY_DIR_IMAGE}/wetek-boot/make-shortscript.py ${WORKDIR}/boot-emmc.cmd \
            ${IMAGE_ROOTFS}/usr/share/wetek-recovery/emmc/boot.scr "WeTek eMMC boot" 0x22100000
    else
        mkimage -A arm64 -O linux -T script -C none -n "WeTek eMMC boot" -d ${WORKDIR}/boot-emmc.cmd \
            ${IMAGE_ROOTFS}/usr/share/wetek-recovery/emmc/boot.scr
    fi
    install -m 0644 ${DEPLOY_DIR_IMAGE}/wetek-boot/settings.txt ${DEPLOY_DIR_IMAGE}/wetek-boot/bootmenu.bin ${DEPLOY_DIR_IMAGE}/wetek-boot/splash.bmp \
        ${IMAGE_ROOTFS}/usr/share/wetek-recovery/emmc/
}

# recovery.img: kernel, this initramfs and the device tree
WETEK_KERNEL_DTB ?= "${WETEK_DTB_BASE}-auto.dtb"
do_recovery_img[depends] += "virtual/kernel:do_deploy"
do_recovery_img() {
    gzip -9 -n -c ${DEPLOY_DIR_IMAGE}/${KERNEL_IMAGETYPE} > ${WORKDIR}/recovery-Image.gz
    mkimage -A arm64 -O linux -T multi -C gzip \
        -a ${WETEK_KERNEL_LOADADDR} -e ${WETEK_KERNEL_LOADADDR} -n "WeTek recovery" \
        -d ${WORKDIR}/recovery-Image.gz:${IMGDEPLOYDIR}/${IMAGE_NAME}.cpio.gz:${DEPLOY_DIR_IMAGE}/${WETEK_KERNEL_DTB} \
        ${IMGDEPLOYDIR}/wetek-recovery-${MACHINE}.img
}
addtask recovery_img after do_image_cpio before do_image_complete

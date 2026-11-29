SUMMARY = "SD and internal multiboot recovery for GTMedia GT Combo C20"
LICENSE = "MIT"
COMPATIBLE_MACHINE = "^gtcombo$"
inherit image gtcombo-sdimage python3native
IMAGE_FEATURES = ""
IMAGE_LINGUAS = ""
IMAGE_FSTYPES = "ext4 cpio.gz"
IMAGE_ROOTFS = "${WORKDIR}/rootfs"
IMAGE_NAME = "gtcombo-c20-recovery-${DATETIME}"
IMAGE_NAME[vardepsexclude] += "DATETIME"
IMAGE_LINK_NAME = ""
PACKAGE_INSTALL = "base-files base-passwd busybox gtx-recovery gtx-hdmimode gtcombo-rc-keymap kmod python3-modules util-linux-blkid util-linux-sfdisk util-linux-partx dosfstools"
PACKAGE_INSTALL += "ca-certificates"
NO_RECOMMENDATIONS = "1"
IMAGE_ROOTFS_SIZE = "196608"
IMAGE_ROOTFS_EXTRA_SPACE = "0"
ROOTFS_POSTPROCESS_COMMAND += "gtcombo_recovery_init"
gtcombo_recovery_init() {
    install -d -m 1777 ${IMAGE_ROOTFS}/tmp
    ln -snf /run/gtx-network/resolv.conf ${IMAGE_ROOTFS}${sysconfdir}/resolv.conf
    ln -sf gtcombo-recovery-init ${IMAGE_ROOTFS}${base_sbindir}/init
    ln -sf sbin/gtcombo-recovery-init ${IMAGE_ROOTFS}/init
}
GTCOMBO_SD_HELPER = "${DEPLOY_DIR_IMAGE}/gtcombo-sd-helper"
GTCOMBO_SD_BOOT_MIB = "256"
do_gtcombo_sdimage[depends] += "gtcombo-sd-helper:do_deploy"

do_gtcombo_orm_assets[depends] += "gtx-recovery:do_deploy virtual/kernel:do_deploy"
do_gtcombo_orm_assets() {
    PYTHONPATH="${DEPLOY_DIR_IMAGE}/gtx-recovery" ${PYTHON} "${DEPLOY_DIR_IMAGE}/gtx-recovery/c20images.py" recovery \
        "${IMAGE_ROOTFS}" "${DEPLOY_DIR_IMAGE}/${KERNEL_IMAGETYPE}" "${IMGDEPLOYDIR}/${IMAGE_NAME}.cpio.gz" "${IMGDEPLOYDIR}"
    ln -sf "${IMAGE_NAME}-sdcard.img.zip" "${IMGDEPLOYDIR}/gtcombo-base-recovery.zip"
}
addtask gtcombo_orm_assets after do_image_cpio do_gtcombo_sdimage before do_image_complete

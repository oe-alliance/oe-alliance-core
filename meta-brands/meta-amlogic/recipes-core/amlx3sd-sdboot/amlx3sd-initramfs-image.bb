SUMMARY = "Initramfs of the generic S905X3 SD kernel: boot menu, slot start and recovery"
LICENSE = "MIT"
# SD images on the vendor kernel (amlsd) and on the mainline kernel (amlgx)
COMPATIBLE_MACHINE = "^(amlsd|amlgx)$"
inherit image

# Runs next to the Enigma2 image of the same machine: keep its own rootfs directory.
IMAGE_ROOTFS = "${WORKDIR}/rootfs"
IMAGE_NAME = "amlx3sd-initramfs-${MACHINE}"
IMAGE_LINK_NAME = ""
IMAGE_FEATURES = ""
IMAGE_LINGUAS = ""
IMAGE_FSTYPES = "cpio.gz"
NO_RECOMMENDATIONS = "1"
# ca-certificates: HTTPS for the image download in the recovery.
PACKAGE_INSTALL = "base-files base-passwd busybox busybox-udhcpc amlx3sd-initramfs ca-certificates \
    kernel-module-meson-ir kernel-module-ir-nec-decoder kernel-module-ir-rc5-decoder \
    kernel-module-ir-rc6-decoder kernel-module-ir-sony-decoder kernel-module-ir-jvc-decoder \
    kernel-module-ir-sanyo-decoder kernel-module-ir-sharp-decoder kernel-module-ir-rcmm-decoder \
    kernel-module-ir-xmp-decoder amlx3sd-ir-wakeup amlx3sd-fp-led"
# S905X5M / S905A: reads Android's vendor partition, see init.sh
PACKAGE_INSTALL:append:amlx4sd = " kernel-module-aml-erofs"
# Mainline kernel (amlgx): the standby firmware and front panel modules are built for the
# vendor kernel.
PACKAGE_INSTALL:remove:amlgx = "amlx3sd-ir-wakeup amlx3sd-fp-led"
IMAGE_ROOTFS_EXTRA_SPACE = "0"

ROOTFS_POSTPROCESS_COMMAND += "amlx3sd_initramfs_trim"
amlx3sd_initramfs_trim() {
    install -d -m 1777 ${IMAGE_ROOTFS}/tmp
    install -d ${IMAGE_ROOTFS}/dev ${IMAGE_ROOTFS}/proc ${IMAGE_ROOTFS}/sys ${IMAGE_ROOTFS}/run
    # Python parts the menu never uses.
    for dir in ensurepip idlelib lib2to3 pydoc_data tkinter turtledemo test unittest/test sqlite3/test \
        config-*-linux-gnu site-packages/pip; do
        rm -rf ${IMAGE_ROOTFS}${libdir}/python3*/$dir
    done
    rm -rf ${IMAGE_ROOTFS}${datadir}/doc ${IMAGE_ROOTFS}${datadir}/man ${IMAGE_ROOTFS}${datadir}/locale
}

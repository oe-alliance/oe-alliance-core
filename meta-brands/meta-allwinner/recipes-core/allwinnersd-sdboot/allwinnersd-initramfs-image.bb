SUMMARY = "Initramfs of the generic Allwinner SD kernel: boot menu and slot start"
LICENSE = "MIT"
COMPATIBLE_MACHINE = "^allwinnersd$"
inherit image

# Built next to the Enigma2 image of the same machine: keep its own rootfs directory.
IMAGE_ROOTFS = "${WORKDIR}/rootfs"
IMAGE_NAME = "allwinnersd-initramfs-${MACHINE}"
IMAGE_LINK_NAME = ""
IMAGE_FEATURES = ""
IMAGE_LINGUAS = ""
# The kernel unpacks LZ4 and zstd, not gzip (allwinnersd.cfg).
IMAGE_FSTYPES = "cpio.zst"
NO_RECOMMENDATIONS = "1"
# sunxi-cir: the IR receiver (the protocol decoders are built in); allwinnersd_wakeup takes
# the power keys of a taught remote control for crust (H6) or BL31 (H616, A523); the menu goes
# on without it.
PACKAGE_INSTALL = "base-files base-passwd busybox allwinnersd-initramfs \
    kernel-module-sunxi-cir"
PACKAGE_INSTALL:append:allwinnerh6 = " allwinnersd-wakeup"
PACKAGE_INSTALL:append:allwinnerh616 = " allwinnersd-wakeup"
PACKAGE_INSTALL:append:allwinnera523 = " allwinnersd-wakeup"
IMAGE_ROOTFS_EXTRA_SPACE = "0"

ROOTFS_POSTPROCESS_COMMAND += "allwinnersd_initramfs_trim"
allwinnersd_initramfs_trim() {
    install -d -m 1777 ${IMAGE_ROOTFS}/tmp
    install -d ${IMAGE_ROOTFS}/dev ${IMAGE_ROOTFS}/proc ${IMAGE_ROOTFS}/sys ${IMAGE_ROOTFS}/run
    # Python parts the menu never uses.
    for dir in ensurepip idlelib lib2to3 pydoc_data tkinter turtledemo test unittest/test sqlite3/test \
        config-*-linux-gnu site-packages/pip; do
        rm -rf ${IMAGE_ROOTFS}${libdir}/python3*/$dir
    done
    rm -rf ${IMAGE_ROOTFS}${datadir}/doc ${IMAGE_ROOTFS}${datadir}/man ${IMAGE_ROOTFS}${datadir}/locale
}

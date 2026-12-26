SUMMARY = "Initramfs in the kernel image of the first WeTek Play and WeTek Core (kernel.img)"
LICENSE = "MIT"
COMPATIBLE_MACHINE = "^wetek-linux310$"
inherit image

# The distro uses one rootfs directory per machine; this image is built
# alongside the Enigma2 image.
IMAGE_ROOTFS = "${WORKDIR}/rootfs"
IMAGE_NAME = "wetekplay-slot-initramfs-${MACHINE}"
IMAGE_NAME[vardepsexclude] += "DATETIME"
IMAGE_LINK_NAME = ""
IMAGE_FEATURES = ""
IMAGE_LINGUAS = ""
IMAGE_FSTYPES = "cpio.gz"
PACKAGE_INSTALL = "wetekplay-slot-init busybox"
NO_RECOMMENDATIONS = "1"
IMAGE_ROOTFS_SIZE = "8192"
IMAGE_ROOTFS_EXTRA_SPACE = "0"

ROOTFS_POSTPROCESS_COMMAND += "wetekplay_slot_initramfs_dirs"
wetekplay_slot_initramfs_dirs() {
    install -d ${IMAGE_ROOTFS}/proc ${IMAGE_ROOTFS}/sys ${IMAGE_ROOTFS}/dev ${IMAGE_ROOTFS}/boot ${IMAGE_ROOTFS}/rootfs ${IMAGE_ROOTFS}/newroot
    # the kernel opens the console before /init mounts devtmpfs
    mknod -m 0600 ${IMAGE_ROOTFS}/dev/console c 5 1
}

# rm_work empties the root filesystem after the image is done but keeps the
# stamp of do_rootfs: when only do_image runs again, it packs an empty one. The
# kernel with that does not start, so keep it, and better no image than that.
RM_WORK_EXCLUDE += "${PN}"
IMAGE_PREPROCESS_COMMAND += "wetekplay_slot_initramfs_check"
wetekplay_slot_initramfs_check() {
    for file in init bin/busybox splash.bgra usr/bin/bootmenu usr/bin/remoteload; do
        [ -s ${IMAGE_ROOTFS}/$file ] || [ -L ${IMAGE_ROOTFS}/$file ] || bbfatal "no $file in the initramfs"
    done
}

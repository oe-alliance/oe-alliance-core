SUMMARY = "Slot initramfs of the WeTek multiboot kernel (kernel.bin)"
LICENSE = "MIT"
COMPATIBLE_MACHINE = "^wetek-gxbb$"
inherit image

# The distro uses one rootfs directory per machine; this image is built
# alongside the Enigma2 image.
IMAGE_ROOTFS = "${WORKDIR}/rootfs"
IMAGE_NAME = "wetek-slot-initramfs-${MACHINE}"
IMAGE_NAME[vardepsexclude] += "DATETIME"
IMAGE_LINK_NAME = ""
IMAGE_FEATURES = ""
IMAGE_LINGUAS = ""
IMAGE_FSTYPES = "cpio.gz"
PACKAGE_INSTALL = "wetek-slot-init busybox"
NO_RECOMMENDATIONS = "1"
IMAGE_ROOTFS_SIZE = "8192"
IMAGE_ROOTFS_EXTRA_SPACE = "0"

ROOTFS_POSTPROCESS_COMMAND += "wetek_slot_initramfs_dirs"
wetek_slot_initramfs_dirs() {
    install -d ${IMAGE_ROOTFS}/proc ${IMAGE_ROOTFS}/sys ${IMAGE_ROOTFS}/dev ${IMAGE_ROOTFS}/rootfs ${IMAGE_ROOTFS}/newroot
    # the kernel opens the console before /init mounts devtmpfs
    mknod -m 0600 ${IMAGE_ROOTFS}/dev/console c 5 1
}

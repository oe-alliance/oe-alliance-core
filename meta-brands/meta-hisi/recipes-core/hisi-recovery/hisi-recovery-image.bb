SUMMARY = "Recovery of the HiSilicon receivers as an image for the eMMC partition behind the boot image"
DESCRIPTION = "A header of 4 KiB, then a squashfs. The init of hisi-initramfs finds it at 64 MiB of the partition \
exrootfs, checks the SHA-256 of the header and starts it from the RAM."
LICENSE = "MIT"
COMPATIBLE_MACHINE = "^(abcomtwo|xsariusq8)$"
inherit image

IMAGE_ROOTFS = "${WORKDIR}/rootfs"
IMAGE_NAME = "hisi-recovery-image-${MACHINE}"
IMAGE_LINK_NAME = ""
# SSH as in the receiver images: root without a password in the LAN at home
IMAGE_FEATURES = "allow-empty-password empty-root-password"
IMAGE_LINGUAS = ""
IMAGE_FSTYPES = "squashfs"
EXTRA_IMAGECMD:squashfs = "-b 256K -no-xattrs"
PACKAGE_INSTALL = "base-files base-passwd hisi-recovery"
NO_RECOMMENDATIONS = "1"
IMAGE_ROOTFS_SIZE = "8192"
IMAGE_ROOTFS_EXTRA_SPACE = "0"
IMAGE_OVERHEAD_FACTOR = "1.0"
# no SD card image of this one
do_hisi_sdimage[noexec] = True

ROOTFS_POSTPROCESS_COMMAND += "hisi_recovery_rootfs"
hisi_recovery_rootfs() {
    r=${IMAGE_ROOTFS}
    [ -x "$r${base_sbindir}/hisi-recovery-init" ] || bbfatal "hisi-recovery is missing"
    # everything is read-only, recovery-init.sh mounts /run, /tmp and /var
    rm -rf "${r:?}"/run "${r:?}"/tmp "${r:?}"/media "${r:?}"/mnt
    rm -rf "${r:?}"/etc/dropbear "${r:?}"/etc/opkg
    # the drivers come from the boot menu
    rm -rf "${r:?}"/lib/modules
    rm -f "${r:?}"/etc/resolv.conf "${r:?}"/etc/mtab
    install -d $r/run $r/tmp $r/proc $r/sys $r/dev $r/root
    ln -s run/media $r/media
    ln -s /run/dropbear $r/etc/dropbear
    ln -s /run/resolv.conf $r/etc/resolv.conf
    ln -s /proc/self/mounts $r/etc/mtab
    # there is no bash
    sed -i 's,^\(root:.*\):[^:]*:[^:]*$,\1:/root:/bin/sh,' $r/etc/passwd
    echo "/bin/sh" > $r/etc/shells
}

fakeroot do_recovery_header() {
    image=${IMGDEPLOYDIR}/${IMAGE_NAME}.squashfs
    out=${IMGDEPLOYDIR}/recovery-${MACHINE}.img
    printf 'HISIRECOVERY 1 %s %s %s\n' "$(stat -c %s $image)" "$(sha256sum $image | cut -d ' ' -f 1)" \
        "$(cat ${IMAGE_ROOTFS}/etc/hisi-recovery-version)" > $out
    truncate -s 4096 $out
    cat $image >> $out
    # the partition has 200 MiB, the first 64 MiB belong to the boot image
    [ $(stat -c %s $out) -le 142606336 ] || bbfatal "The recovery is too large"
}
addtask recovery_header after do_image_squashfs before do_image_complete

# SD card image and multiboot ZIP for the first WeTek Play and WeTek Core.
#
#   0 .. 4 MiB    MBR, the rest stays free
#   p1 FAT16      WETEKBOOT: kernel.img, which the vendor U-Boot loads and
#                 starts by itself when it is there, recovery.img (the same,
#                 for a start with the reset button), STARTUP*
#   p2 raw        kernel.bin (kernel.img, padded): where ofgwrite and the
#                 FlashManager write a new kernel; the initramfs takes it
#                 over to kernel.img
#   p3 ext4       WETEKROOT: data partition with one folder per slot
#                 (linuxrootfs1 .. linuxrootfsN), grows to the card size
#
# The partition numbers and the STARTUP records are those of the Play2.
# <image>_multiboot.zip holds <machine>/kernel.bin, rootfs.tar.bz2 and
# imageversion for the Enigma2 FlashManager.

WETEKPLAY_SD_BOOT_START_MIB ?= "4"
WETEKPLAY_SD_BOOT_MIB ?= "128"
WETEKPLAY_KERNEL_PART_MIB ?= "32"
# Size of the root partition in the image; it grows on the first boot
WETEKPLAY_SD_ROOT_MIB ?= "1280"
# The SD card is the only MMC medium of the box
WETEKPLAY_SD_LINUX_DISK ?= "mmcblk0"
WETEKPLAY_SD_SLOTS ?= "4"
# More for the boot partition, below DEPLOY_DIR_IMAGE, and the tasks that make it
WETEKPLAY_SD_BOOT_FILES ?= ""
WETEKPLAY_SD_BOOT_DEPENDS ?= ""

IMAGE_FSTYPES += "tar.bz2"
OPENATV_IMAGE_INFO_EXCLUDE:remove:openatv = "${IMAGE_NAME}_multiboot.zip"
# tar and mke2fs have to see the owners and device nodes of the slot
PSEUDO_INCLUDE_PATHS .= ",${WORKDIR}/wetekplay-sdimage/slots"

do_wetekplay_sdimage[depends] += "wetekplay-kernel-bin:do_deploy \
    util-linux-native:do_populate_sysroot mtools-native:do_populate_sysroot \
    dosfstools-native:do_populate_sysroot e2fsprogs-native:do_populate_sysroot \
    zip-native:do_populate_sysroot ${WETEKPLAY_SD_BOOT_DEPENDS}"
do_wetekplay_sdimage[cleandirs] = "${WORKDIR}/wetekplay-sdimage"
do_wetekplay_sdimage[dirs] = "${WORKDIR}/wetekplay-sdimage"

fakeroot do_wetekplay_sdimage() {
    export LC_ALL=C MTOOLS_SKIP_CHECK=1
    rootTar="${IMGDEPLOYDIR}/${IMAGE_NAME}.tar.bz2"
    kernel="${DEPLOY_DIR_IMAGE}/wetek-kernel/kernel.img"
    name="${IMAGE_NAME}"

    # slot 1 filesystem. The kernel is from 2013: no ext4 feature that came
    # after it (metadata checksums are in 3.10, 64 bit block numbers and
    # their checksum seed are not wanted)
    mkdir -p slots/linuxrootfs1
    tar --numeric-owner --xattrs --xattrs-include='*' -xjpf "$rootTar" -C slots/linuxrootfs1
    test -x slots/linuxrootfs1/sbin/init || test -L slots/linuxrootfs1/sbin/init || bbfatal "slot 1 has no init"
    truncate -s ${WETEKPLAY_SD_ROOT_MIB}M root.ext4
    mkfs.ext4 -q -b 4096 -m 0 -L WETEKROOT -O ^orphan_file,^metadata_csum,^metadata_csum_seed,^64bit -d slots root.ext4
    e2fsck -fn root.ext4 >/dev/null
    uuid=$(blkid -p -s UUID -o value root.ext4)
    test -n "$uuid" || bbfatal "root filesystem without UUID"

    # boot partition
    mkdir -p bootfs
    cp "$kernel" bootfs/kernel.img
    # with the reset button held the U-Boot loads this name instead
    cp "$kernel" bootfs/recovery.img
    for file in ${WETEKPLAY_SD_BOOT_FILES}; do
        cp "${DEPLOY_DIR_IMAGE}/$file" bootfs/
    done
    for slot in $(seq 1 ${WETEKPLAY_SD_SLOTS}); do
        echo "root=UUID=$uuid rootsubdir=linuxrootfs$slot kernel=/dev/${WETEKPLAY_SD_LINUX_DISK}p2 kernelpolicy=slot1 rootfstype=ext4 rw rootwait" > bootfs/STARTUP_$slot
    done
    cp bootfs/STARTUP_1 bootfs/STARTUP
    printf '%s\n' "${IMAGE_NAME}" > bootfs/image-version-info
    truncate -s ${WETEKPLAY_SD_BOOT_MIB}M boot.fat
    mkfs.vfat -F 16 -n WETEKBOOT boot.fat >/dev/null
    mcopy -spi boot.fat bootfs/* ::/
    fsck.fat -n boot.fat >/dev/null

    # raw kernel partition, the size ofgwrite expects
    cp "$kernel" kernel.bin
    truncate -s ${WETEKPLAY_KERNEL_PART_MIB}M kernel.bin

    # disk
    bootStart=$(expr ${WETEKPLAY_SD_BOOT_START_MIB} \* 2048)
    kernelStart=$(expr $bootStart + ${WETEKPLAY_SD_BOOT_MIB} \* 2048)
    rootStart=$(expr $kernelStart + ${WETEKPLAY_KERNEL_PART_MIB} \* 2048)
    rootSectors=$(expr ${WETEKPLAY_SD_ROOT_MIB} \* 2048)
    disk="${name}_sdcard.img"
    truncate -s $(expr \( $rootStart + $rootSectors \) \* 512) "$disk"
    sfdisk -q "$disk" <<END
label: dos
unit: sectors

1 : start=$bootStart, size=$(expr ${WETEKPLAY_SD_BOOT_MIB} \* 2048), type=e, bootable
2 : start=$kernelStart, size=$(expr ${WETEKPLAY_KERNEL_PART_MIB} \* 2048), type=da
3 : start=$rootStart, size=$rootSectors, type=83
END
    dd if=boot.fat of="$disk" bs=512 seek=$bootStart conv=notrunc,sparse status=none
    dd if=kernel.bin of="$disk" bs=512 seek=$kernelStart conv=notrunc,sparse status=none
    dd if=root.ext4 of="$disk" bs=512 seek=$rootStart conv=notrunc,sparse status=none
    sfdisk --verify "$disk" >/dev/null

    mkdir -p "${IMAGEDIR}"
    mv "$disk" "${IMAGEDIR}/"
    printf '%s\n' "${IMAGE_VER_STRING}" > "${IMAGEDIR}/imageversion"
    zip -q -6 "${name}_sdcard.zip" "${IMAGEDIR}/$disk" "${IMAGEDIR}/imageversion"
    rm "${IMAGEDIR}/$disk"

    # multiboot ZIP for the FlashManager
    mv kernel.bin "${IMAGEDIR}/kernel.bin"
    cp --reflink=auto "$rootTar" "${IMAGEDIR}/${ROOTFS_FILE}"
    zip -q -6 "${name}_multiboot.zip" "${IMAGEDIR}/kernel.bin" "${IMAGEDIR}/${ROOTFS_FILE}" "${IMAGEDIR}/imageversion"

    install -m 0644 "${name}_sdcard.zip" "${name}_multiboot.zip" "${IMGDEPLOYDIR}/"
}
addtask wetekplay_sdimage after do_image_tar before do_image_complete

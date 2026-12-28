# SD card image and multiboot ZIP for WeTek GXBB receivers with the vendor
# U-Boot. Layout and boot flow: docs/RECOVERY.md
#
#   0 .. 4 MiB    MBR, the rest stays free
#   p1 FAT16      WETEKBOOT: boot.ini (run by cfgload), aml_autoscript, bootmenu.bin,
#                 settings.txt, STARTUP*, bootconfig.txt (slot names)
#   p2 raw        kernel.bin (multi uImage), read by block number
#   p4 FAT32      WETEKORM: recovery.img
#   p3 ext4       WETEKROOT: data partition with one folder per slot
#                 (linuxrootfs1 .. linuxrootfsN), grows to the card size
#
# The same partition numbers are used on the eMMC, so the boot script, the
# STARTUP records and ofgwrite (-k p2, -r p3) work alike on both.
#
# <image>_multiboot.zip holds wetekplay2/kernel.bin, rootfs.tar.bz2 and
# imageversion for the Enigma2 FlashManager and slot installs in the recovery.
# <image>_emmc.zip adds wetekplay2/emmc/ with the boot files of the eMMC
# (boot.scr, settings.txt, bootmenu.bin, splash.bmp) and recovery.img, for
# the eMMC installation in the recovery, like the -emmc.zip of the GT Combo.

WETEK_SD_BOOT_START_MIB ?= "4"
WETEK_SD_BOOT_MIB ?= "64"
WETEK_SD_RECOVERY_MIB ?= "128"
# Size of the slot 1 filesystem in the image; it grows on the first boot
WETEK_SD_ROOT_MIB ?= "1280"
# The SD card is mmcblk1 for Linux (mmc aliases, 3-wetek/0001) and mmc 0 for
# U-Boot
WETEK_SD_LINUX_DISK ?= "mmcblk1"
# Multiboot slots on the SD card: STARTUP_1 .. STARTUP_N, slot 1 holds the
# image, the others are empty until FlashManager or the recovery fills them
WETEK_SD_SLOTS ?= "4"
WETEK_SD_UBOOT_DEV ?= "0"
# recovery.img on p4 (wetek-recovery-image)
WETEK_RECOVERY_IMG ?= "${DEPLOY_DIR_IMAGE}/wetek-recovery-${MACHINE}.img"

IMAGE_FSTYPES += "tar.bz2"
OPENATV_IMAGE_INFO_EXCLUDE:remove:openatv = "${IMAGE_NAME}_multiboot.zip"
# tar and mke2fs have to see the owners and device nodes of the slot
PSEUDO_INCLUDE_PATHS .= ",${WORKDIR}/wetek-sdimage/slots"

do_wetek_sdimage[depends] += "wetek-bootini:do_deploy wetek-bootmenu:do_deploy wetek-kernel-bin:do_deploy wetek-recovery-image:do_image_complete \
    util-linux-native:do_populate_sysroot mtools-native:do_populate_sysroot \
    dosfstools-native:do_populate_sysroot e2fsprogs-native:do_populate_sysroot \
    zip-native:do_populate_sysroot u-boot-tools-native:do_populate_sysroot"
do_wetek_sdimage[cleandirs] = "${WORKDIR}/wetek-sdimage"
do_wetek_sdimage[dirs] = "${WORKDIR}/wetek-sdimage"

# STARTUP record of a slot: wetek_startup <uuid> <kernel device> <slot>
wetek_startup() {
    echo "root=UUID=$1 rootsubdir=linuxrootfs$3 kernel=$2 kernelpolicy=slot1 rootfstype=ext4 rw rootwait"
}

# FAT image from a directory: wetek_fat <image> <MiB> <bits> <label> <dir>
wetek_fat() {
    truncate -s "$2"M "$1"
    mkfs.vfat -F "$3" -n "$4" "$1" >/dev/null
    if [ -n "$(ls -A "$5")" ]; then
        mcopy -spi "$1" "$5"/* ::/
    fi
    fsck.fat -n "$1" >/dev/null
}

# Boot scripts filled in by make-bootscript.py (wetek-bootini), which holds
# the eMMC layout: boot.cmd.in for the SD card (mmc 0), boot-emmc.cmd.in for
# the raw eMMC boot area. The SD card kernel partition (p2) follows p1.
# wetek_bootscript <template> <output>
wetek_bootscript() {
    test "${WETEK_SD_UBOOT_DEV}" = "0" -a "${WETEK_KERNEL_PART_MIB}" = "32" || bbfatal "make-bootscript.py expects mmc 0 and a 32 MiB kernel partition"
    python3 "${DEPLOY_DIR_IMAGE}/wetek-boot/make-bootscript.py" \
        --sd-kernel-start-mib $(expr ${WETEK_SD_BOOT_START_MIB} + ${WETEK_SD_BOOT_MIB}) \
        "${DEPLOY_DIR_IMAGE}/wetek-boot/$1" "${DEPLOY_DIR_IMAGE}/wetek-boot/bootmenu.bin" "$2"
}

# Script image for autoscr, for the U-Boot of 2016 in the short form
# (make-shortscript.py): wetek_scriptimage <script> <output> <name> <address>
wetek_scriptimage() {
    if [ "${WETEK_UBOOT_2016}" = "1" ]; then
        python3 "${DEPLOY_DIR_IMAGE}/wetek-boot/make-shortscript.py" "$1" "$2" "$3" "$4"
    else
        mkimage -A arm64 -O linux -T script -C none -n "$3" -d "$1" "$2"
    fi
}

fakeroot do_wetek_sdimage() {
    export LC_ALL=C MTOOLS_SKIP_CHECK=1
    rootTar="${IMGDEPLOYDIR}/${IMAGE_NAME}.tar.bz2"
    kernel="${DEPLOY_DIR_IMAGE}/wetek-kernel/kernel.bin"
    boot="${DEPLOY_DIR_IMAGE}/wetek-boot"
    name="${IMAGE_NAME}"

    # slot 1 filesystem
    mkdir -p slots/linuxrootfs1
    tar --numeric-owner --xattrs --xattrs-include='*' -xjpf "$rootTar" -C slots/linuxrootfs1
    test -x slots/linuxrootfs1/sbin/init || test -L slots/linuxrootfs1/sbin/init || bbfatal "slot 1 has no init"
    truncate -s ${WETEK_SD_ROOT_MIB}M root.ext4
    mkfs.ext4 -q -b 4096 -m 0 -L WETEKROOT -O ^orphan_file -d slots root.ext4
    e2fsck -fn root.ext4 >/dev/null
    uuid=$(blkid -p -s UUID -o value root.ext4)
    test -n "$uuid" || bbfatal "root filesystem without UUID"

    # boot partition
    mkdir -p bootfs
    wetek_bootscript boot.cmd.in boot-sd.cmd
    { echo "WETEK-UBOOT-CONFIG"; cat boot-sd.cmd; } > bootfs/boot.ini
    ! grep -q "@[A-Z_]*@" bootfs/boot.ini
    # aml_autoscript: the reset button (U-Boot "update", recovery_from_sdcard)
    # and a failed eMMC start run it from the SD card, it starts the recovery
    sed -e 's/^setenv wetekboot ""$/setenv wetekboot "orm"/' -e '/ STARTUP_ONCE; then /d' boot-sd.cmd > aml_autoscript.cmd
    grep -q '^setenv wetekboot "orm"$' aml_autoscript.cmd
    # loaded to loadaddr of the U-Boot environment
    wetek_scriptimage aml_autoscript.cmd bootfs/aml_autoscript "WeTek recovery" 0x1080000
    # the U-Boot of 2016 has no cfgload for boot.ini, it runs the same script
    # as boot.scr once the recovery has activated it (wetek_sd)
    if [ "${WETEK_UBOOT_2016}" = "1" ]; then
        wetek_scriptimage boot-sd.cmd bootfs/boot.scr "WeTek SD boot" 0x22100000
    fi
    cp "$boot/settings.txt" "$boot/bootmenu.bin" "$boot/splash.bmp" bootfs/
    for slot in $(seq 1 ${WETEK_SD_SLOTS}); do
        wetek_startup "$uuid" /dev/${WETEK_SD_LINUX_DISK}p2 $slot > bootfs/STARTUP_$slot
    done
    cp bootfs/STARTUP_1 bootfs/STARTUP
    echo "wetekboot=orm recovery" > bootfs/STARTUP_RECOVERY
    printf '%s\n' "${IMAGE_NAME}" > bootfs/image-version-info
    wetek_fat boot.fat ${WETEK_SD_BOOT_MIB} 16 WETEKBOOT bootfs

    # recovery partition
    mkdir -p ormfs
    if [ -n "${WETEK_RECOVERY_IMG}" ]; then
        cp "${WETEK_RECOVERY_IMG}" ormfs/recovery.img
    fi
    wetek_fat orm.fat ${WETEK_SD_RECOVERY_MIB} 32 WETEKORM ormfs

    # disk: p1 boot, p2 kernel, p4 recovery, p3 root (last, so it can grow)
    bootStart=$(expr ${WETEK_SD_BOOT_START_MIB} \* 2048)
    kernelStart=$(expr $bootStart + ${WETEK_SD_BOOT_MIB} \* 2048)
    ormStart=$(expr $kernelStart + ${WETEK_KERNEL_PART_MIB} \* 2048)
    rootStart=$(expr $ormStart + ${WETEK_SD_RECOVERY_MIB} \* 2048)
    rootSectors=$(expr ${WETEK_SD_ROOT_MIB} \* 2048)
    disk="${name}_sdcard.img"
    truncate -s $(expr \( $rootStart + $rootSectors \) \* 512) "$disk"
    sfdisk -q "$disk" <<END
label: dos
unit: sectors

1 : start=$bootStart, size=$(expr ${WETEK_SD_BOOT_MIB} \* 2048), type=e, bootable
2 : start=$kernelStart, size=$(expr ${WETEK_KERNEL_PART_MIB} \* 2048), type=da
3 : start=$rootStart, size=$rootSectors, type=83
4 : start=$ormStart, size=$(expr ${WETEK_SD_RECOVERY_MIB} \* 2048), type=c
END
    dd if=boot.fat of="$disk" bs=512 seek=$bootStart conv=notrunc,sparse status=none
    dd if="$kernel" of="$disk" bs=512 seek=$kernelStart conv=notrunc status=none
    dd if=orm.fat of="$disk" bs=512 seek=$ormStart conv=notrunc,sparse status=none
    dd if=root.ext4 of="$disk" bs=512 seek=$rootStart conv=notrunc,sparse status=none
    sfdisk --verify "$disk" >/dev/null

    mkdir -p "${IMAGEDIR}"
    mv "$disk" "${IMAGEDIR}/"
    printf '%s\n' "${IMAGE_VER_STRING}" > "${IMAGEDIR}/imageversion"
    zip -q -6 "${name}_sdcard.zip" "${IMAGEDIR}/$disk" "${IMAGEDIR}/imageversion"
    rm "${IMAGEDIR}/$disk"

    # multiboot ZIP for FlashManager and the recovery
    cp "$kernel" "${IMAGEDIR}/${KERNEL_FILE}"
    cp --reflink=auto "$rootTar" "${IMAGEDIR}/${ROOTFS_FILE}"
    zip -q -6 "${name}_multiboot.zip" "${IMAGEDIR}/${KERNEL_FILE}" "${IMAGEDIR}/${ROOTFS_FILE}" "${IMAGEDIR}/imageversion"

    # eMMC ZIP for the eMMC installation in the recovery: the multiboot files
    # and the boot files of the eMMC, boot.scr for the raw eMMC boot area
    mkdir -p "${IMAGEDIR}/emmc"
    wetek_bootscript boot-emmc.cmd.in boot-emmc.cmd
    ! grep -q "@[A-Z_]*@" boot-emmc.cmd
    wetek_scriptimage boot-emmc.cmd "${IMAGEDIR}/emmc/boot.scr" "WeTek eMMC boot" 0x22100000
    cp "$boot/settings.txt" "$boot/bootmenu.bin" "$boot/splash.bmp" "${IMAGEDIR}/emmc/"
    cp ormfs/recovery.img "${IMAGEDIR}/emmc/"
    zip -q -6 "${name}_emmc.zip" "${IMAGEDIR}/${KERNEL_FILE}" "${IMAGEDIR}/${ROOTFS_FILE}" "${IMAGEDIR}/imageversion" "${IMAGEDIR}"/emmc/*

    install -m 0644 "${name}_sdcard.zip" "${name}_multiboot.zip" "${name}_emmc.zip" "${IMGDEPLOYDIR}/"
}
addtask wetek_sdimage after do_image_tar before do_image_complete

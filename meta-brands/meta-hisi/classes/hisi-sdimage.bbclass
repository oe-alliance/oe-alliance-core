# SD card image with four slots.
#
#   p1  FAT32 HISIBOOT     STARTUP (selected slot), STARTUP_1..4
#   p2  ext4  linuxrootfs  linuxrootfs1 (this image), linuxrootfs2..4 (empty)
#
# The start files are read by the initramfs (rootsubdir) and by Enigma2 (all of it). "extra=true":
# Enigma2 flashes the file system of a slot only, not the kernel, which all slots share.
#
# Next to it <image>_mmc.zip for the image manager of Enigma2.
#
# MBR, not GPT: when a GPT image is written to a larger card, Windows changes the header
# and the kernel rejects the partition table.
HISI_SD_BOOT_MIB ?= "64"
# partitions as seen by the receiver
HISI_SD_ROOT ?= "/dev/mmcblk1p2"
HISI_KERNEL_DEVICE ?= "/dev/mmcblk0p19"
# file of HISI_BOOTIMAGE in the deploy directory
HISI_BOOTIMAGE_FILE ?= "exrootfs-${MACHINE}.img"
# free space for the slots in MiB
HISI_SD_FREE_MIB ?= "512"

do_hisi_sdimage[depends] += "util-linux-native:do_populate_sysroot mtools-native:do_populate_sysroot \
    dosfstools-native:do_populate_sysroot e2fsprogs-native:do_populate_sysroot zip-native:do_populate_sysroot \
    virtual/fakeroot-native:do_populate_sysroot"
do_hisi_sdimage[depends] += "${@'%s:do_deploy' % d.getVar('HISI_BOOTIMAGE') if d.getVar('HISI_BOOTIMAGE') else ''}"
do_hisi_sdimage[cleandirs] = "${WORKDIR}/hisi-sdimage"
do_hisi_sdimage[dirs] = "${WORKDIR}/hisi-sdimage"
do_hisi_sdimage[fakeroot] = True
do_hisi_sdimage[umask] = "022"
PSEUDO_INCLUDE_PATHS .= ",${WORKDIR}/hisi-sdimage/slots"

do_hisi_sdimage() {
    img="${IMAGE_NAME}-sdcard.img"
    install -d slots boot
    cp -a ${IMAGE_ROOTFS} slots/linuxrootfs1
    install -d slots/linuxrootfs2 slots/linuxrootfs3 slots/linuxrootfs4
    chown 0:0 slots slots/linuxrootfs*

    for n in 1 2 3 4; do
        echo "root=${HISI_SD_ROOT} rootsubdir=linuxrootfs$n rootfstype=ext4 kernel=${HISI_KERNEL_DEVICE} extra=true" > boot/STARTUP_$n
    done
    cp boot/STARTUP_1 boot/STARTUP

    used=$(du -sm --apparent-size slots | cut -f1)
    root=$(expr $used + $used / 4 + ${HISI_SD_FREE_MIB})
    truncate -s $(expr ${HISI_SD_BOOT_MIB} + $root + 1)M "$img"
    printf 'label: dos\nstart=2048, size=%sM, type=c\nsize=%sM, type=83\n' ${HISI_SD_BOOT_MIB} $root | sfdisk -q "$img"

    truncate -s ${HISI_SD_BOOT_MIB}M boot.fat
    mkfs.vfat -F 32 -n HISIBOOT boot.fat
    mcopy -i boot.fat boot/STARTUP* ::
    # Features that the 4.4 kernel can mount.
    truncate -s ${root}M root.ext4
    mkfs.ext4 -q -L linuxrootfs -O ^metadata_csum,^64bit,^orphan_file,^metadata_csum_seed -d slots root.ext4
    e2fsck -fn root.ext4

    dd if=boot.fat of="$img" bs=1M seek=1 conv=notrunc,sparse status=none
    dd if=root.ext4 of="$img" bs=1M seek=$(expr 1 + ${HISI_SD_BOOT_MIB}) conv=notrunc,sparse status=none
    sfdisk --verify "$img"

    zip -q "${IMAGE_NAME}-sdcard.zip" "$img"
    install -m 0644 "${IMAGE_NAME}-sdcard.zip" ${DEPLOY_DIR_IMAGE}/

    if [ -n "${HISI_BOOTIMAGE}" ]; then
        install -d mmc/${IMAGEDIR}
        ln -s ${DEPLOY_DIR_IMAGE}/${IMAGE_NAME}.tar.bz2 mmc/${IMAGEDIR}/rootfs.tar.bz2
        ln -s ${DEPLOY_DIR_IMAGE}/${HISI_BOOTIMAGE_FILE} mmc/${IMAGEDIR}/${KERNEL_FILE}
        echo "${IMAGE_NAME}" > mmc/${IMAGEDIR}/imageversion
        (cd mmc && zip -q -0 -r "${IMAGE_NAME}_mmc.zip" ${IMAGEDIR})
        install -m 0644 "mmc/${IMAGE_NAME}_mmc.zip" ${DEPLOY_DIR_IMAGE}/
    fi
    rm -rf slots boot.fat root.ext4 "$img" mmc
}
addtask do_hisi_sdimage after do_image_complete before do_build

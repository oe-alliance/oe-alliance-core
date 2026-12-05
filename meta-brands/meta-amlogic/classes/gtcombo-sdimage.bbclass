# GT Combo C20 removable SD image for the vendor U-Boot.
GTCOMBO_SD_HELPER ?= ""
GTCOMBO_SD_BOOT_MIB ?= "64"
# Factory BL33 without 'part uuid' remembers this released SD MBR identifier.
GTCOMBO_SD_DISK_ID ?= "45fb165f"
do_gtcombo_sdimage[depends] += "gtcombo-sdboot:do_deploy virtual/kernel:do_deploy \
    u-boot-tools-native:do_populate_sysroot util-linux-native:do_populate_sysroot \
    mtools-native:do_populate_sysroot dosfstools-native:do_populate_sysroot zip-native:do_populate_sysroot"
do_gtcombo_sdimage[cleandirs] = "${WORKDIR}/gtcombo-sdimage"
do_gtcombo_sdimage[dirs] = "${WORKDIR}/gtcombo-sdimage"
do_gtcombo_sdimage() {
    rootfs="${IMGDEPLOYDIR}/${IMAGE_NAME}.ext4"
    dtb="${DEPLOY_DIR_IMAGE}/${@os.path.basename(d.getVar('KERNEL_DEVICETREE'))}"
    bootfiles="${DEPLOY_DIR_IMAGE}/gtcombo-sdboot"
    disk="${IMAGE_NAME}-sdcard.img"
    bootMiB=${GTCOMBO_SD_BOOT_MIB}
    rootStartMiB=$(expr 1 + "$bootMiB")
    rootBytes=$(stat -c %s "$rootfs")
    test "$rootBytes" -gt 0 && test "$(expr "$rootBytes" % 512)" -eq 0 || bbfatal "Invalid ext4 image size"
    bootSectors=$(expr "$bootMiB" \* 2048)
    rootStart=$(expr "$rootStartMiB" \* 2048)
    rootSectors=$(expr "$rootBytes" / 512)
    diskBytes=$(expr "$rootStart" \* 512 + "$rootBytes")
    truncate -s "$diskBytes" "$disk"

    # Use the same on-disk ID for Linux root= and the MBR. It is independent
    # of whether Linux probed the eMMC or the removable MMC host first.
    diskId="${GTCOMBO_SD_DISK_ID}"
    printf '%s\n' "$diskId" | grep -Eq '^[0-9a-f]{8}$' || bbfatal "Invalid C20 SD disk identifier"
    sfdisk "$disk" <<END
label: dos
label-id: 0x$diskId
unit: sectors

start=2048, size=$bootSectors, type=e, bootable
start=$rootStart, size=$rootSectors, type=83
END
    sed "s/@ROOT_PARTUUID@/$diskId-02/g" "$bootfiles/sdboot.cmd.in" > sdboot.cmd
    mkimage -A arm64 -O linux -T script -C none -n "GT Combo SD boot" -d sdboot.cmd aml_autoscript
    truncate -s "$bootMiB"M boot.fat
    mkfs.vfat -F 16 -n GTBOOT boot.fat
    mcopy -i boot.fat aml_autoscript ::/aml_autoscript
    mcopy -i boot.fat aml_autoscript ::/cfgload
    mcopy -i boot.fat "$bootfiles/kernel.img" ::/kernel.img
    mcopy -i boot.fat "$dtb" ::/dtb.img
    # Identify a C20 SD image even on BL33 versions without 'part uuid'.
    printf '%s-02\n' "$diskId" > GTC20SD.ID
    mmd -i boot.fat ::/gtc20
    mcopy -i boot.fat GTC20SD.ID ::/GTC20SD.ID
    mcopy -i boot.fat GTC20SD.ID "::/gtc20/$diskId.id"
    if [ -n "${GTCOMBO_SD_HELPER}" ]; then
        ln -s aml_autoscript cfgload
        ln -s "$bootfiles/kernel.img" kernel.img
        ln -s "$dtb" dtb.img
        sha256sum aml_autoscript cfgload kernel.img dtb.img > C20-ORM.ID
        mcopy -i boot.fat C20-ORM.ID "${GTCOMBO_SD_HELPER}/Start-SD-Recovery.cmd" "${GTCOMBO_SD_HELPER}/Copy-Helper.ps1" "${GTCOMBO_SD_HELPER}/SD-FIRST.txt" ::/
        mcopy -si boot.fat "${GTCOMBO_SD_HELPER}/C20-Helper" ::/
        mcopy -i boot.fat C20-ORM.ID ::/C20-Helper/C20-ORM.ID
    fi
    fsck.fat -n boot.fat
    dd if=boot.fat of="$disk" bs=1M seek=1 conv=notrunc,sparse status=none
    dd if="$rootfs" of="$disk" bs=1M seek="$rootStartMiB" conv=notrunc,sparse status=none
    sfdisk --verify "$disk"
    zip -q -6 "$disk.zip" "$disk"
    install -m 0644 "$disk.zip" "${IMGDEPLOYDIR}/"
}
addtask gtcombo_sdimage after do_image_ext4 before do_image_complete

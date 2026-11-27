# GT Combo C20 SD runtime, internal installer, slot ZIP and recovery SD.
inherit gtcombo-sdimage gtmedia-emmc-slots python3native
IMAGE_FSTYPES += "tar.bz2"
OPENATV_IMAGE_INFO_EXCLUDE:remove:openatv = "${IMAGE_NAME}_multiboot.zip"
PSEUDO_INCLUDE_PATHS .= ",${WORKDIR}/gtcombo-emmc/slots"

do_gtcombo_emmc[depends] += "gtcombo-recovery-image:do_image_complete gtx-bootmenu:do_deploy gtx-recovery:do_deploy virtual/kernel:do_deploy \
    mtools-native:do_populate_sysroot dosfstools-native:do_populate_sysroot e2fsprogs-native:do_populate_sysroot \
    util-linux-native:do_populate_sysroot zip-native:do_populate_sysroot unzip-native:do_populate_sysroot"
do_gtcombo_emmc[cleandirs] = "${WORKDIR}/gtcombo-emmc"
do_gtcombo_emmc[dirs] = "${WORKDIR}/gtcombo-emmc"
fakeroot do_gtcombo_emmc() {
    export LC_ALL=C MTOOLS_SKIP_CHECK=1 PYTHONDONTWRITEBYTECODE=1
    src="${DEPLOY_DIR_IMAGE}/gtx-recovery"
    export PYTHONPATH="$src"
    name="${IMAGE_NAME}"
    title="${DISTRO_NAME} ${IMAGE_VERSION}"
    output="${IMGDEPLOYDIR}"
    rootTar="$output/$name.tar.bz2"
    menu="${DEPLOY_DIR_IMAGE}/gtx-bootmenu"
    dtb="${DEPLOY_DIR_IMAGE}/${@os.path.basename(d.getVar('KERNEL_DEVICETREE'))}"
    mkdir -p startup/gtx orm/gtx release/gtcombo
    for slot in 1 2 3 4 5 6 7 8; do mkdir -p "slots/linuxrootfs$slot"; done
    ${PYTHON} "$src/imageparts.py" kernel "${DEPLOY_DIR_IMAGE}/${KERNEL_IMAGETYPE}" "$dtb" "${DEPLOY_DIR_IMAGE}/gtcombo-slot.cpio.gz"
    ln kernel.bin release/gtcombo/kernel.bin
    cp --reflink=auto "$rootTar" release/gtcombo/rootfs.tar.bz2
    printf '%s\n' "${IMAGE_VER_STRING}" > release/gtcombo/imageversion
    (cd release && zip -q -6 "$name"_multiboot.zip gtcombo/*)

    tar --numeric-owner --xattrs -xjpf "$rootTar" -C slots/linuxrootfs1
    test -x slots/linuxrootfs1/usr/bin/enigma2
    test -L slots/linuxrootfs1/etc/rcS.d/S41gtx-multiboot
    grep -Eq "^machinebuild=['\"]?gtcombo['\"]?$" slots/linuxrootfs1/usr/lib/enigma.info
    truncate -s 800M internal.ext4
    mkfs.ext4 -q -b 4096 -m 0 -L GTXDATA -O ^orphan_file -d slots internal.ext4
    e2fsck -fn internal.ext4
    uuid=$(blkid -p -s UUID -o value internal.ext4)
    test -n "$uuid"
    gtx_image_slots startup "$uuid" /dev/mmcblk0p9 8 "$title" ""
    echo "$uuid" > startup/gtx/grow-internal-rootfs
    gtx_image_fat startup.fat 32M 16 GTXSTARTUP startup
    cp "${DEPLOY_DIR_IMAGE}/gtcombo-internal-orm.img" orm/gtx/recovery.img
    cp "$dtb" orm/gtx/gtx.dtb
    gtx_image_fat internal-orm.fat 64M 32 GTXORM orm

    disk="$name-emmc.img"
    truncate -s 1921M "$disk"
    sed 's/^start=2293760, type=/start=2293760, size=1640415, type=/' "$src/emmc-layout.sfdisk" | sfdisk "$disk"
    gtx_image_write_partition "$disk" startup.fat 4
    gtx_image_write_partition "$disk" internal-orm.fat 960
    gtx_image_write_partition "$disk" kernel.bin 1056
    gtx_image_write_partition "$disk" internal.ext4 1120
    sfdisk --verify "$disk"
    sha256sum "$disk" > "$disk.sha256"
    zip -q -6 "release/$name-emmc.zip" "$disk" "$disk.sha256"

    recovery="$name-recovery-sdcard.img"
    unzip -p "${DEPLOY_DIR_IMAGE}/gtcombo-base-recovery.zip" '*.img' > "$recovery"
    zip -q -6 "release/$name-recovery.zip" "$recovery"
    install -m 0644 release/*.zip "$output/"
}
addtask gtcombo_emmc after do_image_tar before do_image_complete

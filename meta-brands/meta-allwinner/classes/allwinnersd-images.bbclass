# SPDX-License-Identifier: GPL-3.0-only
# Generic Allwinner SD card (allwinnersd): the SD card with boot menu and four slots, plus the
# ofgwrite/OE-Alliance multiboot ZIP. The boot loader holds the DRAM and PMIC setup of one box
# and names its device tree, so every box profile gets an SD card image of its own, with the
# profile in the file name: <image>-<profile>-sdcard.img.zip. All else on the card, and the
# multiboot ZIP, is the same for every box. Android stays in the eMMC and is never written to.
#
# SD layout (MBR, 512-byte sectors):
#   8 KiB                 u-boot-sunxi-with-spl.bin of the box profile: the boot ROM
#                         loads the SPL from there (SPL, TF-A BL31, crust, U-Boot; up to 4 MiB)
#   p1  FAT32 AWSDBOOT    4 MiB .. 260 MiB  boot.scr, device_trees/, profiles/, STARTUP*,
#                                           bootconfig.txt, rc_keymap.toml (remote control
#                                           taught in the boot menu), dtb.img and uEnv.txt
#                                           (optional, by the user)
#   p2  raw (0xda)      260 MiB .. 324 MiB  shared kernel: Android v0 boot image with the
#                                           kernel and the boot menu initramfs (kernel.bin)
#   p3  ext4  AWSDDATA  324 MiB ..          linuxrootfs1..4, slot 1 holds this image; the boot
#                                           menu grows it to the end of the card
inherit python3native
IMAGE_FSTYPES += "tar.bz2"
OPENATV_IMAGE_INFO_EXCLUDE:remove:openatv = "${IMAGE_NAME}_multiboot.zip"
PSEUDO_INCLUDE_PATHS .= ",${WORKDIR}/allwinnersd-image/slots"

ALLWINNERSD_BOOT_MIB ?= "256"
ALLWINNERSD_KERNEL_MIB = "64"
ALLWINNERSD_SLOTS = "1 2 3 4"
# Free space in the slot partition on top of its contents (MiB); the boot menu grows it.
ALLWINNERSD_DATA_FREE_MIB ?= "256"
# MBR disk identifier. Cards from before the boot menu had their root file system on
# partition 2, which boot.scr still starts by root=PARTUUID=<id>-02.
ALLWINNERSD_DISK_ID ?= "0x41575344"
ALLWINNERSD_CONSOLE ?= "ttyS0,115200n8"
ALLWINNERSD_KERNEL_CMDLINE ?= ""
# kernel= of the STARTUP records: ofgwrite writes the kernel of slot 1 there. mmc0 is the SD
# card in the device trees of the Allwinner SoCs.
ALLWINNERSD_KERNEL_DEVICE ?= "/dev/mmcblk0p2"

do_allwinnersd_image[depends] += "virtual/kernel:do_deploy u-boot-allwinnersd:do_deploy allwinnersd-bootfiles:do_deploy \
    allwinnersd-initramfs-image:do_image_complete \
    u-boot-tools-native:do_populate_sysroot util-linux-native:do_populate_sysroot mtools-native:do_populate_sysroot \
    dosfstools-native:do_populate_sysroot e2fsprogs-native:do_populate_sysroot zip-native:do_populate_sysroot \
    python3-native:do_populate_sysroot bzip2-native:do_populate_sysroot unzip-native:do_populate_sysroot"
do_allwinnersd_image[cleandirs] = "${WORKDIR}/allwinnersd-image"
do_allwinnersd_image[dirs] = "${WORKDIR}/allwinnersd-image"

allwinnersd_boot_image() {
    # Android v0 boot image, pages of 2048 bytes (boot.scr reads the kernel and ramdisk
    # sizes from its header). $1 kernel Image, $2 ramdisk, $3 output.
    ${PYTHON} - "$1" "$2" "$3" "${ALLWINNERSD_KERNEL_MIB}" <<'PY'
from hashlib import sha1
from struct import pack, pack_into
from sys import argv
PAGE = 2048
image, ramdisk, output, mib = argv[1], argv[2], argv[3], int(argv[4])
kernel = open(image, "rb").read()
if kernel[56:60] != b"ARM\x64":
    raise SystemExit("Expected an uncompressed arm64 Image")
ram = open(ramdisk, "rb").read()
if ram[:4] != b"\x28\xb5\x2f\xfd":
    raise SystemExit("Expected a zstd initramfs")
header = bytearray(PAGE)
header[:8] = b"ANDROID!"
# Load addresses are information only: boot.scr places kernel and ramdisk itself.
pack_into("<10I", header, 8, len(kernel), 0x40080000, len(ram), 0x4ff00000, 0, 0, 0x100, PAGE, 0, 0)
digest = sha1()
for data in (kernel, ram, b""):
    digest.update(data)
    digest.update(pack("<I", len(data)))
header[576:596] = digest.digest()
data = bytes(header) + b"".join(x.ljust((len(x) + PAGE - 1) // PAGE * PAGE, b"\0") for x in (kernel, ram))
if len(data) > mib * 1024 * 1024:
    raise SystemExit(f"Kernel and initramfs exceed the {mib} MiB kernel partition")
open(output, "wb").write(data)
PY
}

allwinnersd_startup_files() {
    local dir=$1 uuid=$2 s
    for s in ${ALLWINNERSD_SLOTS}; do
        echo "root=UUID=$uuid rootsubdir=linuxrootfs$s kernel=${ALLWINNERSD_KERNEL_DEVICE} kernelpolicy=slot1 rootfstype=ext4 rw rootwait" > "$dir/STARTUP_$s"
    done
    cp "$dir/STARTUP_1" "$dir/STARTUP"
    echo "bootcmd=allwinnersd menu" > "$dir/STARTUP_RECOVERY"
    printf '# Boot menu of the allwinnersd SD card. timeout=0 starts the default slot without menu.\ntimeout=5\n' > "$dir/bootconfig.txt"
}

fakeroot do_allwinnersd_image() {
    export LC_ALL=C MTOOLS_SKIP_CHECK=1 PYTHONDONTWRITEBYTECODE=1
    name="${IMAGE_NAME}"
    output="${IMGDEPLOYDIR}"
    rootTar="$output/$name.tar.bz2"
    files="${DEPLOY_DIR_IMAGE}/allwinnersd-boot"
    uboot="${DEPLOY_DIR_IMAGE}/allwinnersd-u-boot"
    ramdisk="${DEPLOY_DIR_IMAGE}/allwinnersd-initramfs-${MACHINE}.cpio.zst"
    partuuid=$(printf '%08x' ${ALLWINNERSD_DISK_ID})-02
    bootStart=8192
    kernelStart=$(expr $bootStart + ${ALLWINNERSD_BOOT_MIB} \* 2048)
    kernelCount=$(expr ${ALLWINNERSD_KERNEL_MIB} \* 2048)
    dataStart=$(expr $kernelStart + $kernelCount)

    # Shared kernel with the boot menu initramfs, and the multiboot ZIP for ofgwrite.
    allwinnersd_boot_image "${DEPLOY_DIR_IMAGE}/${KERNEL_IMAGETYPE}" "$ramdisk" kernel.bin
    mkdir -p release/${IMAGEDIR}
    ln kernel.bin release/${IMAGEDIR}/${KERNEL_FILE}
    cp --reflink=auto "$rootTar" release/${IMAGEDIR}/${ROOTFS_FILE}
    printf '%s\n' "${IMAGE_VER_STRING}" > release/${IMAGEDIR}/imageversion
    (cd release && zip -q -6 "${name}_multiboot.zip" ${IMAGEDIR}/${KERNEL_FILE} ${IMAGEDIR}/${ROOTFS_FILE} ${IMAGEDIR}/imageversion)

    # Slot partition: slot 1 holds this image, slots 2-4 are empty.
    for s in ${ALLWINNERSD_SLOTS}; do mkdir -p "slots/linuxrootfs$s"; done
    tar --numeric-owner --xattrs -xjpf "$rootTar" -C slots/linuxrootfs1
    test -x slots/linuxrootfs1/usr/bin/enigma2
    test -e slots/linuxrootfs1/sbin/init.sysvinit
    test -x slots/linuxrootfs1/etc/init.d/allwinnersd-multiboot
    used=$(du -sm --apparent-size slots | cut -f1)
    dataMiB=$(expr \( "$used" \* 12 / 10 + ${ALLWINNERSD_DATA_FREE_MIB} + 63 \) / 64 \* 64)
    truncate -s "${dataMiB}M" data.ext4
    mkfs.ext4 -q -b 4096 -m 0 -L AWSDDATA -O ^orphan_file -d slots data.ext4
    e2fsck -fn data.ext4
    uuid=$(blkid -p -s UUID -o value data.ext4)
    test -n "$uuid"

    # FAT boot partition.
    mkdir -p boot/device_trees boot/profiles boot/allwinnersd
    sed -e "s/@PARTUUID@/$partuuid/g" -e "s|@CONSOLE@|${ALLWINNERSD_CONSOLE}|g" \
        -e "s|@CMDLINE@|${ALLWINNERSD_KERNEL_CMDLINE}|g" -e "s|@DEFAULT_DTB@|${ALLWINNERSD_DEFAULT_DTB}|g" \
        -e "s/@KERNEL_START@/0x$(printf '%x' $kernelStart)/g" -e "s/@KERNEL_COUNT@/0x$(printf '%x' $kernelCount)/g" \
        "$files/boot.cmd.in" > boot/boot.cmd
    if grep -n '@[A-Z_]*@' boot/boot.cmd; then
        bbfatal "boot.cmd: placeholder left"
    fi
    mkimage -A arm64 -O linux -T script -C none -n "allwinnersd SD boot" -d boot/boot.cmd boot/boot.scr
    for dtb in ${KERNEL_DEVICETREE}; do
        cp "${DEPLOY_DIR_IMAGE}/$(basename "$dtb")" boot/device_trees/
    done
    test -e "boot/device_trees/${ALLWINNERSD_DEFAULT_DTB}"
    for profile in ${ALLWINNERSD_PROFILES}; do
        install -D -m 0644 "$uboot/$profile/u-boot-sunxi-with-spl.bin" "boot/profiles/$profile/u-boot-sunxi-with-spl.bin"
    done
    allwinnersd_startup_files boot "$uuid"
    # The boot menu grows the slot partition at the first start and removes the marker.
    : > boot/allwinnersd/grow-data
    cp "$files/README.txt" boot/README.txt
    printf '%s\n' "${IMAGE_VER_STRING}" > boot/imageversion
    truncate -s ${ALLWINNERSD_BOOT_MIB}M boot.fat
    mkfs.vfat -F 32 -n AWSDBOOT boot.fat
    mcopy -spi boot.fat boot/* ::/
    fsck.fat -n boot.fat

    # Disk: the partitions, the same for every box.
    disk="$name.img"
    dataSectors=$(expr $(stat -c %s data.ext4) / 512)
    truncate -s $(expr \( $dataStart + $dataSectors \) \* 512) "$disk"
    sfdisk "$disk" <<END
label: dos
label-id: ${ALLWINNERSD_DISK_ID}
unit: sectors

start=$bootStart, size=$(expr ${ALLWINNERSD_BOOT_MIB} \* 2048), type=c, bootable
start=$kernelStart, size=$kernelCount, type=da
start=$dataStart, size=$dataSectors, type=83
END
    dd if=boot.fat of="$disk" bs=1M seek=$(expr $bootStart / 2048) conv=notrunc,sparse status=none
    dd if=kernel.bin of="$disk" bs=1M seek=$(expr $kernelStart / 2048) conv=notrunc,sparse status=none
    dd if=data.ext4 of="$disk" bs=1M seek=$(expr $dataStart / 2048) conv=notrunc,sparse status=none
    sfdisk --verify "$disk"
    test "$(sfdisk --disk-id "$disk")" = "$(printf '0x%08x' ${ALLWINNERSD_DISK_ID})"

    # The boot loader of a box profile at 8 KiB, in front of the partitions, makes it the card
    # of that box; first clear the one of the profile before.
    test -n "${ALLWINNERSD_PROFILES}"
    for profile in ${ALLWINNERSD_PROFILES}; do
        spl="$uboot/$profile/u-boot-sunxi-with-spl.bin"
        test $(stat -c %s "$spl") -le $(expr \( $bootStart - 16 \) \* 512)
        mv "$disk" "$name-$profile-sdcard.img"
        disk="$name-$profile-sdcard.img"
        dd if=/dev/zero of="$disk" bs=512 seek=16 count=$(expr $bootStart - 16) conv=notrunc status=none
        dd if="$spl" of="$disk" bs=1024 seek=8 conv=notrunc status=none
        zip -q -6 "release/$disk.zip" "$disk"
    done
    install -m 0644 release/*.zip "$output/"
}
addtask allwinnersd_image after do_image_tar before do_image_complete

allwinnersd_image_finalize() {
    cd "${IMGDEPLOYDIR}"
    files="${IMAGE_NAME}_multiboot.zip"
    for profile in ${ALLWINNERSD_PROFILES}; do
        files="$files ${IMAGE_NAME}-$profile-sdcard.img.zip"
    done
    for file in $files; do
        unzip -tq "$file"
    done
    sha256sum $files > "${IMAGE_NAME}.sha256"
}
IMAGE_POSTPROCESS_COMMAND:append = " allwinnersd_image_finalize"

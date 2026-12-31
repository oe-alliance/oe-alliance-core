# SPDX-License-Identifier: GPL-3.0-only
# Generic SD card (amlx3sd S905X3, amlx4sd S905X4): SD image with boot menu, four slots and
# recovery, plus the ofgwrite/OE-Alliance multiboot ZIP.
#
# SD layout (MBR, 512-byte sectors):
#   p1  FAT32 AMLXnBOOT   1 MiB .. 257 MiB  aml_autoscript, device_trees/, STARTUP* (dtb.img: the user
#                                              copies the file for the box, as with CoreELEC),
#                                              recovery.img: for a U-Boot that does not run
#                                              aml_autoscript, ignored where it does
#   p2  raw (0xda)      257 MiB .. 321 MiB  shared kernel: Android v0 boot image + initramfs
#   p3  ext4 AMLXnDATA  321 MiB ..          linuxrootfs1..4, grown to 8 GiB at first start
#   p4  (created by the recovery on demand) FAT32 AMLXnBACK backup space
#   AMLXn is AMLSD_LABEL of the machine (AMLX3, AMLX4).
inherit python3native
IMAGE_FSTYPES += "tar.bz2"
OPENATV_IMAGE_INFO_EXCLUDE:remove:openatv = "${IMAGE_NAME}_multiboot.zip"
PSEUDO_INCLUDE_PATHS .= ",${WORKDIR}/amlx3sd-image/slots"

AMLX3SD_BOOT_MIB ?= "256"
AMLX3SD_KERNEL_MIB = "64"
# Slot partition size at first start in MiB, 0 = whole card. The rest stays free for backups.
AMLX3SD_GROW_MIB ?= "8192"
AMLX3SD_SLOTS = "1 2 3 4"
# Serial console of the boot script: ttyS0 on the vendor kernels, ttyAML0 on mainline (amlgx).
AMLSD_CONSOLE ?= "ttyS0,115200n8"
# kernel= of the STARTUP records as the kernel names the card in the SD slot; the boot menu
# sets it to the running card at every start. The mainline GX device trees name the SD card
# mmc0, the vendor kernels mmc1.
AMLSD_KERNEL_DEVICE ?= "/dev/mmcblk1p2"
# Kernel in the boot images: gzip (the vendor U-Boots unpack it) or none (an uncompressed Image,
# for U-Boots that do not unpack the kernel of an Android boot image).
AMLSD_KERNEL_COMPRESS ?= "gzip"
# Cards for boards that need their own U-Boot: <board>=<file in device_trees/>, see amlx3sd.conf.
AMLSD_BOARD_CARDS ?= ""
# command line in the header of the boot image
AMLSD_KERNEL_CMDLINE ?= "fbcon=map:9 amlx3sd.sd=1"

# For a board card with boot.cmd.in (U-Boot without Android boot images): the address the card loads
# the kernel image to. Then its header has a text for "env import" at byte 1792 with the addresses of
# the kernel and the ramdisk, the size of the ramdisk and the kernel arguments.
AMLSD_KERNEL_ENV ?= ""

do_amlx3sd_image[depends] += "amlx3sd-initramfs-image:do_image_complete amlx3sd-bootscript:do_deploy virtual/kernel:do_deploy \
    u-boot-tools-native:do_populate_sysroot util-linux-native:do_populate_sysroot mtools-native:do_populate_sysroot \
    dosfstools-native:do_populate_sysroot e2fsprogs-native:do_populate_sysroot zip-native:do_populate_sysroot \
    python3-native:do_populate_sysroot bzip2-native:do_populate_sysroot unzip-native:do_populate_sysroot"
do_amlx3sd_image[depends] += "${@' '.join('amlx3sd-%s:do_deploy' % x.split('=')[0] for x in (d.getVar('AMLSD_BOARD_CARDS') or '').split())}"
do_amlx3sd_image[cleandirs] = "${WORKDIR}/amlx3sd-image"
do_amlx3sd_image[dirs] = "${WORKDIR}/amlx3sd-image"

amlx3sd_boot_image() {
    # Android v0 boot image as the vendor BL33 expects it (layout of gtx-recovery's bootimage.py).
    # $4, $5: load addresses of the kernel and the ramdisk. $6: see AMLSD_KERNEL_ENV.
    ${PYTHON} - "$1" "$2" "$3" "$4" "$5" "${AMLSD_KERNEL_COMPRESS}" "${AMLSD_KERNEL_CMDLINE}" "$6" <<'PY'
from gzip import compress
from hashlib import sha1
from struct import pack, pack_into
from sys import argv
PAGE = 2048
image, ramdisk, output = argv[1:4]
kernelAddr, ramAddr = (int(x, 16) for x in argv[4:6])
kernel = open(image, "rb").read()
if kernel[56:60] != b"ARM\x64":
    raise SystemExit("Expected an uncompressed arm64 Image")
if argv[6] == "gzip":
    kernel = compress(kernel, compresslevel=9, mtime=0)
elif argv[6] != "none":
    raise SystemExit(f"AMLSD_KERNEL_COMPRESS: unknown {argv[6]}")
ram = open(ramdisk, "rb").read()
cmdline = argv[7].encode()
if len(cmdline) >= 512:
    raise SystemExit("AMLSD_KERNEL_CMDLINE: longer than the 512 bytes of the header")
header = bytearray(PAGE)
header[:8] = b"ANDROID!"
header[64:64 + len(cmdline)] = cmdline
pack_into("<10I", header, 8, len(kernel), kernelAddr, len(ram), ramAddr, 0, 0x00F00000, 0x10000, PAGE, 0, 0)
digest = sha1()
for data in (kernel, ram, b""):
    digest.update(data)
    digest.update(pack("<I", len(data)))
header[576:596] = digest.digest()
if argv[8]:
    # behind the fields of all versions of the header
    kernelPos = int(argv[8], 16) + PAGE
    ramPos = kernelPos + (len(kernel) + PAGE - 1) // PAGE * PAGE
    text = f"block_kernel={kernelPos:#x}\nblock_ramdisk={ramPos:#x}\nblock_size={len(ram):#x}\nblock_args={argv[7]}\n".encode()
    if len(text) >= 256:
        raise SystemExit("AMLSD_KERNEL_ENV: longer than the 256 bytes of its place")
    header[1792:1792 + len(text)] = text
data = bytes(header) + b"".join(x.ljust((len(x) + PAGE - 1) // PAGE * PAGE, b"\0") for x in (kernel, ram))
if len(data) > 64 * 1024 * 1024:
    raise SystemExit("Kernel and initramfs exceed the 64 MiB kernel partition")
open(output, "wb").write(data)
PY
}

amlx3sd_startup_files() {
    local dir=$1 uuid=$2 s
    for s in ${AMLX3SD_SLOTS}; do
        echo "root=UUID=$uuid rootsubdir=linuxrootfs$s kernel=${AMLSD_KERNEL_DEVICE} kernelpolicy=slot1 rootfstype=ext4 rw rootwait" > "$dir/STARTUP_$s"
    done
    cp "$dir/STARTUP_1" "$dir/STARTUP"
    echo "bootcmd=amlx3sd android" > "$dir/STARTUP_ANDROID"
    echo "bootcmd=amlx3sd recovery" > "$dir/STARTUP_RECOVERY"
    printf '# Boot menu of the amlx3sd SD card. timeout=0 starts the default slot without menu.\ntimeout=5\n' > "$dir/bootconfig.txt"
}

# The card of a board with its own U-Boot: that of $disk plus U-Boot (from sector 1 on, before the
# first partition), its start file and dtb.img. $1: board, $2: device tree
# Files of the board: u-boot.bin, bootcode.bin (S905: code in the first sector, in front of the
# partition table) and boot.ini.in (U-Boot of Hardkernel) or boot.cmd.in (U-Boot from source).
# first-mib: start of the first partition when U-Boot needs more than the first MiB; the start scripts
# of the Android boxes name the usual place of the kernel and are left out then. card/: more files for
# the first partition.
amlx3sd_board_card() {
    local board=$1 dtb=$2 card="$name-$1-sdcard.img" boardFiles="${DEPLOY_DIR_IMAGE}/amlx3sd-boot-$1" file first=1 moved=0 fat
    if [ -e "$boardFiles/first-mib" ]; then first=$(cat "$boardFiles/first-mib"); fi
    test "$(stat -L -c %s "$boardFiles/u-boot.bin")" -le $(expr $first \* 1048576 - 512)
    fat="$card@@$(expr $first \* 1048576)"
    if [ "$first" -gt 1 ]; then
        moved=$(expr \( $first - 1 \) \* 2048)
        truncate -s $(expr $(stat -c %s "$disk") + $moved \* 512) "$card"
        dd if="$disk" of="$card" bs=1M skip=1 seek=$first conv=notrunc,sparse status=none
        amlx3sd_partition_table "$card" $moved
        mdel -i "$fat" ::/aml_autoscript ::/cfgload
    else
        cp --reflink=auto --sparse=always "$disk" "$card"
    fi
    dd if="$boardFiles/u-boot.bin" of="$card" bs=512 seek=1 conv=notrunc status=none
    if [ -e "$boardFiles/bootcode.bin" ]; then
        test "$(stat -L -c %s "$boardFiles/bootcode.bin")" -le 440
        dd if="$boardFiles/bootcode.bin" of="$card" bs=440 count=1 conv=notrunc status=none
    fi
    for file in boot.ini boot.cmd; do
        [ -e "$boardFiles/$file.in" ] || continue
        sed -e "s/@KERNEL_START@/$(printf '%x' $(expr $kernelStart + $moved))/g" -e "s/@KERNEL_COUNT@/$(printf '%x' $kernelCount)/g" \
            -e "s/@KERNEL_LAST@/$(printf '%x' $(expr $kernelStart + $moved + $kernelCount - 8))/g" \
            -e "s/@LOADADDR@/${AMLSD_BOOT_LOADADDR}/g" -e "s/@CONSOLE@/${AMLSD_CONSOLE}/g" \
            -e "s/@ENVADDR@/$(printf '0x%x' $(expr $(printf '%d' ${AMLSD_BOOT_LOADADDR}) + 1792))/g" \
            "$boardFiles/$file.in" > "$file.$board"
        if [ $file = boot.cmd ]; then
            test -n "${AMLSD_KERNEL_ENV}"
            mkimage -A arm64 -O linux -T script -C none -n "$board" -d "$file.$board" "boot.scr.$board"
            mcopy -oi "$fat" "boot.scr.$board" ::/boot.scr
        else
            mcopy -oi "$fat" "$file.$board" "::/$file"
        fi
    done
    mcopy -oi "$fat" "boot/device_trees/$dtb" ::/dtb.img
    if [ -d "$boardFiles/card" ]; then mcopy -soi "$fat" "$boardFiles/card"/* ::/; fi
    sfdisk --verify "$card"
    zip -q -6 "release/$card.zip" "$card"
    rm "$card"
}

# Type da for the data partition too: some Android boxes (Amiko A5 Combo, Android 7) mount a
# Linux partition (83) on their start and give all its files to their own user.
# $1: disk, $2: sectors to move the partitions back
amlx3sd_partition_table() {
    sfdisk "$1" <<END
label: dos
unit: sectors

start=$(expr 2048 + $2), size=$(expr ${AMLX3SD_BOOT_MIB} \* 2048), type=c, bootable
start=$(expr $kernelStart + $2), size=$kernelCount, type=da
start=$(expr $dataStart + $2), size=$dataSectors, type=da
END
}

fakeroot do_amlx3sd_image() {
    export LC_ALL=C MTOOLS_SKIP_CHECK=1 PYTHONDONTWRITEBYTECODE=1
    name="${IMAGE_NAME}"
    output="${IMGDEPLOYDIR}"
    rootTar="$output/$name.tar.bz2"
    files="${DEPLOY_DIR_IMAGE}/amlx3sd-boot"
    ramdisk="${DEPLOY_DIR_IMAGE}/amlx3sd-initramfs-${MACHINE}.cpio.gz"

    # Shared kernel with the boot menu initramfs.
    amlx3sd_boot_image "${DEPLOY_DIR_IMAGE}/${KERNEL_IMAGETYPE}" "$ramdisk" kernel.bin 0x02000000 0x01000000 "${AMLSD_KERNEL_ENV}"
    # recovery.img: some U-Boots (S905Y5, HS86 Pro 16) do not run aml_autoscript, but start a
    # recovery.img with dtb.img from the card. They load it to their own address (0x03000000
    # there, 0x01080000 elsewhere), so the unpacked kernel must go to other free RAM.
    amlx3sd_boot_image "${DEPLOY_DIR_IMAGE}/${KERNEL_IMAGETYPE}" "$ramdisk" recovery.img ${AMLSD_BOOT_LOADADDR} 0x18000000
    mkdir -p release/${IMAGEDIR}
    ln kernel.bin release/${IMAGEDIR}/kernel.bin
    cp --reflink=auto "$rootTar" release/${IMAGEDIR}/rootfs.tar.bz2
    printf '%s\n' "${IMAGE_VER_STRING}" > release/${IMAGEDIR}/imageversion
    (cd release && zip -q -6 "${name}_multiboot.zip" ${IMAGEDIR}/kernel.bin ${IMAGEDIR}/rootfs.tar.bz2 ${IMAGEDIR}/imageversion)

    # Slot partition: slot 1 holds this image, slots 2-4 are empty.
    for s in ${AMLX3SD_SLOTS}; do mkdir -p "slots/linuxrootfs$s"; done
    tar --numeric-owner --xattrs -xjpf "$rootTar" -C slots/linuxrootfs1
    test -x slots/linuxrootfs1/usr/bin/enigma2
    test -e slots/linuxrootfs1/sbin/init.sysvinit
    test -x slots/linuxrootfs1/etc/init.d/amlx3sd-multiboot
    used=$(du -sm --apparent-size slots | cut -f1)
    dataMiB=$(expr \( "$used" \* 12 / 10 + 256 + 63 \) / 64 \* 64)
    truncate -s "${dataMiB}M" data.ext4
    mkfs.ext4 -q -b 4096 -m 0 -L ${AMLSD_LABEL}DATA -O ^orphan_file -d slots data.ext4
    e2fsck -fn data.ext4
    uuid=$(blkid -p -s UUID -o value data.ext4)
    test -n "$uuid"

    # FAT boot partition.
    mkdir -p boot/device_trees boot/amlx3sd
    kernelStart=$(expr \( 1 + ${AMLX3SD_BOOT_MIB} \) \* 2048)
    kernelCount=$(expr ${AMLX3SD_KERNEL_MIB} \* 2048)
    sed -e "s/@KERNEL_START@/$(printf '%x' $kernelStart)/g" -e "s/@KERNEL_COUNT@/$(printf '%x' $kernelCount)/g" \
        -e "s/@LOADADDR@/${AMLSD_BOOT_LOADADDR}/g" -e "s/@CONSOLE@/${AMLSD_CONSOLE}/g" \
        "$files/aml_autoscript.cmd.in" > aml_autoscript.cmd
    mkimage -A arm64 -O linux -T script -C none -n "amlx3sd SD boot" -d aml_autoscript.cmd boot/aml_autoscript
    cp boot/aml_autoscript boot/cfgload
    for dtb in ${KERNEL_DEVICETREE}; do
        base=$(basename "$dtb")
        cp "${DEPLOY_DIR_IMAGE}/$base" "boot/device_trees/$(echo "$base" | sed 's/_${MACHINE}\.dtb$/.dtb/')"
    done
    amlx3sd_startup_files boot "$uuid"
    echo 'amlx3sd SD boot v1' > boot/amlx3sd/amlx3sd-boot
    echo '${AMLX3SD_GROW_MIB}' > boot/amlx3sd/grow-data
    cp kernel.bin boot/amlx3sd/kernel.img
    mv recovery.img boot/recovery.img
    cp "$files/README.txt" boot/README.txt
    printf '%s\n' "${IMAGE_VER_STRING}" > boot/amlx3sd/imageversion
    truncate -s ${AMLX3SD_BOOT_MIB}M boot.fat
    mkfs.vfat -F 32 -n ${AMLSD_LABEL}BOOT boot.fat
    mcopy -spi boot.fat boot/* ::/
    fsck.fat -n boot.fat

    # Disk.
    disk="$name-sdcard.img"
    dataStart=$(expr $kernelStart + $kernelCount)
    dataSectors=$(expr $(stat -c %s data.ext4) / 512)
    truncate -s $(expr \( $dataStart + $dataSectors \) \* 512) "$disk"
    amlx3sd_partition_table "$disk" 0
    dd if=boot.fat of="$disk" bs=1M seek=1 conv=notrunc,sparse status=none
    dd if=kernel.bin of="$disk" bs=1M seek=$(expr $kernelStart / 2048) conv=notrunc,sparse status=none
    dd if=data.ext4 of="$disk" bs=1M seek=$(expr $dataStart / 2048) conv=notrunc,sparse status=none
    sfdisk --verify "$disk"
    zip -q -6 "release/$disk.zip" "$disk"
    for card in ${AMLSD_BOARD_CARDS}; do
        amlx3sd_board_card "${card%%=*}" "${card#*=}"
    done
    install -m 0644 release/*.zip "$output/"
}
addtask amlx3sd_image after do_image_tar before do_image_complete

amlx3sd_image_finalize() {
    cd "${IMGDEPLOYDIR}"
    for file in "${IMAGE_NAME}_multiboot.zip" "${IMAGE_NAME}"-*sdcard.img.zip; do
        unzip -tq "$file"
    done
    sha256sum "${IMAGE_NAME}_multiboot.zip" "${IMAGE_NAME}"-*sdcard.img.zip > "${IMAGE_NAME}.sha256"
}
IMAGE_POSTPROCESS_COMMAND:append = " amlx3sd_image_finalize"

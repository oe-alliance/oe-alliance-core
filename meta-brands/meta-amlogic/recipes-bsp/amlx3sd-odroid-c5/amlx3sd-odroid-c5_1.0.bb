SUMMARY = "Boot loader, boot.ini and firmware for the ODROID-C5 card of amlx4sd"
DESCRIPTION = "The ODROID-C5 has no Android: the card brings its own U-Boot, and the firmware that the boot \
menu copies from the Android of the other boxes (video decoder with its trusted application, Mali-G310). \
All of it is from CoreELEC 22.0 (rc2) for this board: U-Boot 2023.01 (sources: github.com/CoreELEC/u-boot, \
GPL-2.0) with the boot firmware of Amlogic in front of it. boot.ini starts the boot menu."
LICENSE = "GPL-2.0-only"
LIC_FILES_CHKSUM = "file://${COMMON_LICENSE_DIR}/GPL-2.0-only;md5=801f80980d171dd6425610833a22dbe6"
COMPATIBLE_MACHINE = "^amlsd$"
PACKAGE_ARCH = "${MACHINE_ARCH}"
inherit deploy nopackages

SRC_URI = "${AMLOGIC_SOURCE_MIRROR}/odroid-c5-boot-coreelec-22.0rc2.tar.gz;name=firmware file://boot.ini.in"
SRC_URI[firmware.sha256sum] = "cfc22227030372bc570ad789527c6702723ccfa6be8ccaa867731356b0447926"
S = "${UNPACKDIR}/odroid-c5-boot-coreelec-22.0rc2"

do_configure[noexec] = True
do_compile[noexec] = True
# bootcode.bin: into the first sector, in front of the partition table. u-boot.bin: from sector 1 on,
# 3.2 MiB, so the first partition starts at 8 MiB (first-mib). card/: files for the first partition.
do_deploy() {
    boot=${DEPLOYDIR}/amlx3sd-boot-odroid-c5
    install -d $boot/card/amlx3sd/tee
    dd if=${S}/bootloader.bin of=$boot/bootcode.bin bs=440 count=1 status=none
    dd if=${S}/bootloader.bin of=$boot/u-boot.bin bs=512 skip=1 status=none
    echo 8 > $boot/first-mib
    install -m 0644 ${UNPACKDIR}/boot.ini.in $boot/boot.ini.in
    install -m 0644 ${S}/video_ucode.bin ${S}/mali_csffw.bin ${S}/*.ta $boot/card/amlx3sd/tee/
}
addtask deploy after do_install before do_build

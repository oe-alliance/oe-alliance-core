SUMMARY = "Boot loader and boot.scr for the ODROID-C2 card of amlgxlsd"
DESCRIPTION = "The ODROID-C2 has no Android U-Boot that could start the SD card: the card brings its own. \
It is the unchanged boot loader of LibreELEC ${PV} for this board: U-Boot 2025.07 (sources: \
u-boot-project.org and github.com/LibreELEC, GPL-2.0) with the boot firmware of Amlogic and Hardkernel \
in front of it (github.com/LibreELEC/amlogic-boot-fip). U-Boot 2026.10 built here did not start the \
board. It shows nothing on HDMI. boot.scr starts the boot menu."
LICENSE = "GPL-2.0-only"
LIC_FILES_CHKSUM = "file://${COMMON_LICENSE_DIR}/GPL-2.0-only;md5=801f80980d171dd6425610833a22dbe6"
COMPATIBLE_MACHINE = "^amlgx$"
PACKAGE_ARCH = "${MACHINE_ARCH}"
inherit deploy nopackages

# from sector 0 of the disk on, less than 1 MiB
SRC_URI = "${AMLOGIC_SOURCE_MIRROR}/odroid-c2-bootloader-libreelec-${PV}.bin;name=firmware file://boot.cmd.in"
SRC_URI[firmware.sha256sum] = "c5f3033f124803fce39f38dcda8b0d7ea2269adeaf64a84f96693e58d7e59e33"
S = "${UNPACKDIR}"

do_configure[noexec] = True
do_compile[noexec] = True
# bootcode.bin: into the first sector, in front of the partition table. u-boot.bin: from sector 1 on.
do_deploy() {
    install -d ${DEPLOYDIR}/amlx3sd-boot-odroid-c2
    dd if=${UNPACKDIR}/odroid-c2-bootloader-libreelec-${PV}.bin of=${DEPLOYDIR}/amlx3sd-boot-odroid-c2/bootcode.bin bs=440 count=1 status=none
    dd if=${UNPACKDIR}/odroid-c2-bootloader-libreelec-${PV}.bin of=${DEPLOYDIR}/amlx3sd-boot-odroid-c2/u-boot.bin bs=512 skip=1 status=none
    install -m 0644 ${UNPACKDIR}/boot.cmd.in ${DEPLOYDIR}/amlx3sd-boot-odroid-c2/boot.cmd.in
}
addtask deploy after do_install before do_build

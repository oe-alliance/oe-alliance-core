SUMMARY = "U-Boot and boot.ini for the ODROID-N2 card of amlx3sd"
DESCRIPTION = "The ODROID-N2 has no Android U-Boot that could start the SD card: the card brings its own. \
It is the U-Boot of CoreELEC 22.0 (rc2) for this board (sources: github.com/CoreELEC/u-boot, GPL-2.0), \
with the boot firmware of Amlogic in front of it. boot.ini starts the boot menu."
LICENSE = "GPL-2.0-only"
LIC_FILES_CHKSUM = "file://${COMMON_LICENSE_DIR}/GPL-2.0-only;md5=801f80980d171dd6425610833a22dbe6"
COMPATIBLE_MACHINE = "^amlsd$"
PACKAGE_ARCH = "${MACHINE_ARCH}"
inherit deploy nopackages

# from sector 1 of the disk on, less than 1 MiB
SRC_URI = "${AMLOGIC_SOURCE_MIRROR}/odroid-n2-u-boot-coreelec-22.0rc2.bin file://boot.ini.in"
SRC_URI[sha256sum] = "1692e41ba5bda17429b33211a6d74a9eba50b9caee6c5d655a6a6a76f8cbdde8"
S = "${UNPACKDIR}"

do_configure[noexec] = True
do_compile[noexec] = True
do_deploy() {
    install -d ${DEPLOYDIR}/amlx3sd-boot-odroid-n2
    install -m 0644 ${UNPACKDIR}/odroid-n2-u-boot-coreelec-22.0rc2.bin ${DEPLOYDIR}/amlx3sd-boot-odroid-n2/u-boot.bin
    install -m 0644 ${UNPACKDIR}/boot.ini.in ${DEPLOYDIR}/amlx3sd-boot-odroid-n2/boot.ini.in
}
addtask deploy after do_install before do_build

SUMMARY = "U-Boot script and notes for the generic S905X3 SD card"
LICENSE = "MIT"
LIC_FILES_CHKSUM = "file://${COMMON_LICENSE_DIR}/MIT;md5=0835ade698e0bcf8506ecda2f7b4f302"
# SD images on the vendor kernel (amlsd) and on the mainline kernel (amlgx)
COMPATIBLE_MACHINE = "^(amlsd|amlgx)$"
PACKAGE_ARCH = "${MACHINE_ARCH}"
PR = "r12"
inherit deploy nopackages

SRC_URI = "file://aml_autoscript.cmd.in file://README.txt"
S = "${UNPACKDIR}"

do_configure[noexec] = True
do_compile[noexec] = True
do_deploy() {
    install -d ${DEPLOYDIR}/amlx3sd-boot
    install -m 0644 ${S}/aml_autoscript.cmd.in ${S}/README.txt ${DEPLOYDIR}/amlx3sd-boot/
}
addtask deploy after do_install before do_build

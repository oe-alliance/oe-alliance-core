SUMMARY = "U-Boot script and notes for the generic Allwinner SD card"
LICENSE = "MIT"
LIC_FILES_CHKSUM = "file://${COMMON_LICENSE_DIR}/MIT;md5=0835ade698e0bcf8506ecda2f7b4f302"
COMPATIBLE_MACHINE = "^allwinnersd$"
PACKAGE_ARCH = "${MACHINE_ARCH}"
inherit deploy nopackages

# README-profiles.txt: the box profiles of the machine (files/<machine>/), for README.txt.
SRC_URI = "file://boot.cmd.in file://README.txt file://README-profiles.txt"
S = "${UNPACKDIR}"

# SoC of the machine for README.txt (machine conf)
ALLWINNERSD_SOC ??= ""

do_configure[noexec] = True
do_compile[noexec] = True
do_deploy() {
    install -d ${DEPLOYDIR}/allwinnersd-boot
    install -m 0644 ${S}/boot.cmd.in ${DEPLOYDIR}/allwinnersd-boot/
    sed -e 's|@MACHINE@|${MACHINE}|' -e 's|@SOC@|${ALLWINNERSD_SOC}|' \
        -e '/^@PROFILES@$/{r ${S}/README-profiles.txt' -e 'd}' \
        ${S}/README.txt > ${DEPLOYDIR}/allwinnersd-boot/README.txt
    chmod 0644 ${DEPLOYDIR}/allwinnersd-boot/README.txt
    if grep -q '@[A-Z]*@' ${DEPLOYDIR}/allwinnersd-boot/README.txt; then
        bbfatal "README.txt: placeholder left"
    fi
}
addtask deploy after do_install before do_build

SUMMARY = "Boot script and splash for the WeTek vendor U-Boot (SD boot.ini, eMMC boot.scr)"
LICENSE = "MIT"
LIC_FILES_CHKSUM = "file://${COMMON_LICENSE_DIR}/MIT;md5=0835ade698e0bcf8506ecda2f7b4f302"
COMPATIBLE_MACHINE = "^wetek-gxbb$"
PACKAGE_ARCH = "${MACHINE_ARCH}"
PR = "r10"

inherit deploy nopackages python3native

DEPENDS += "python3-pillow-native"
SRC_URI = "file://boot.cmd.in file://boot-emmc.cmd.in file://make-bootscript.py file://make-shortscript.py file://settings.txt file://make-splash.py"
S = "${UNPACKDIR}"

do_configure[noexec] = True
do_compile[noexec] = True

# splash.bmp from the splash artwork of the distribution's bootlogo recipe
# (openatv-bootlogo deploys splash576.bmp when BOOTLOGO_FILENAME is unset)
WETEK_SPLASH_ART ?= "${DEPLOY_DIR_IMAGE}/${@d.getVar('BOOTLOGO_FILENAME') or 'splash576.bmp'}"
do_deploy[depends] += "${DISTRO_NAME}-bootlogo:do_deploy"

# The images fill the templates in with make-bootscript.py
# (wetek-sdimage.bbclass, the recovery for the eMMC); a test run here.
do_deploy[depends] += "wetek-bootmenu:do_deploy"
do_deploy() {
    install -d ${DEPLOYDIR}/wetek-boot
    install -m 0644 ${S}/boot.cmd.in ${S}/boot-emmc.cmd.in ${S}/make-bootscript.py ${S}/make-shortscript.py ${S}/settings.txt ${DEPLOYDIR}/wetek-boot/
    sed -i -e "s/@CMA@/${WETEK_CMA}/" -e "s/^@BOX_SETUP@$/${WETEK_BOOT_SETUP}/" ${DEPLOYDIR}/wetek-boot/boot.cmd.in ${DEPLOYDIR}/wetek-boot/boot-emmc.cmd.in ${DEPLOYDIR}/wetek-boot/settings.txt
    for t in boot.cmd.in boot-emmc.cmd.in; do
        ${PYTHON} ${S}/make-bootscript.py ${DEPLOYDIR}/wetek-boot/$t ${DEPLOY_DIR_IMAGE}/wetek-boot/bootmenu.bin ${WORKDIR}/$t.test
    done
    ${PYTHON} ${S}/make-splash.py "${WETEK_SPLASH_ART}" ${DEPLOYDIR}/wetek-boot/splash.bmp
}
addtask deploy after do_install do_prepare_recipe_sysroot before do_build

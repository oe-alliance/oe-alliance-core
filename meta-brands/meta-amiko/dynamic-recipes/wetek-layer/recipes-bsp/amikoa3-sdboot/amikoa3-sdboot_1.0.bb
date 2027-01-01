SUMMARY = "Start of the Amiko A3 from the SD card"
DESCRIPTION = "openatv.scr is the script with which the U-Boot of the box starts \
kernel.img from the first partition of the SD card. sdboot, a program for the \
initramfs, puts the command for it into the environment of the U-Boot, so that \
the box starts from the card after every power on, and takes it out again. \
Without a card the start command of the vendor runs."
LICENSE = "GPL-2.0-only"
LIC_FILES_CHKSUM = "file://${COMMON_LICENSE_DIR}/GPL-2.0-only;md5=801f80980d171dd6425610833a22dbe6"

COMPATIBLE_MACHINE = "^amikoa3$"
PACKAGE_ARCH = "${MACHINE_ARCH}"

SRC_URI = "file://sdboot.c file://openatv.cmd"
S = "${UNPACKDIR}"
B = "${WORKDIR}/build"

inherit deploy
DEPENDS = "u-boot-tools-native"
do_configure[noexec] = True

do_compile() {
    ${CC} ${CFLAGS} -Wall ${LDFLAGS} -o sdboot ${S}/sdboot.c
    mkimage -A arm -O linux -T script -C none -n "${WETEK_NAME}" -d ${S}/openatv.cmd openatv.scr
}

do_install() {
    install -D -m 0755 ${B}/sdboot ${D}${bindir}/sdboot
}

# aml_autoscript is what the U-Boot runs with the update button held
do_deploy() {
    install -D -m 0644 ${B}/openatv.scr ${DEPLOYDIR}/amikoa3-sdboot/openatv.scr
    install -m 0644 ${B}/openatv.scr ${DEPLOYDIR}/amikoa3-sdboot/aml_autoscript
}
addtask deploy after do_compile before do_build

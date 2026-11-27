SUMMARY = "Prepare the GT Combo for Enigma2 deep standby and timed wake-up"
LICENSE = "MIT"
LIC_FILES_CHKSUM = "file://${COMMON_LICENSE_DIR}/MIT;md5=0835ade698e0bcf8506ecda2f7b4f302"
COMPATIBLE_MACHINE = "^gtcombo$"
PACKAGE_ARCH = "${MACHINE_ARCH}"
PR = "r2"
SRC_URI = "file://gtcombo-rtc-wakeup file://gtcombo-standby-cpus"
S = "${UNPACKDIR}"

inherit update-rc.d
INITSCRIPT_NAME = "gtcombo-rtc-wakeup"
INITSCRIPT_PARAMS = "start 35 0 ."

do_install() {
    install -Dm0755 ${S}/gtcombo-rtc-wakeup ${D}${sysconfdir}/init.d/gtcombo-rtc-wakeup
    install -Dm0755 ${S}/gtcombo-standby-cpus ${D}${sysconfdir}/init.d/gtcombo-standby-cpus
    install -d ${D}${sysconfdir}/rc0.d
    ln -s ../init.d/gtcombo-standby-cpus ${D}${sysconfdir}/rc0.d/S36gtcombo-standby-cpus
}

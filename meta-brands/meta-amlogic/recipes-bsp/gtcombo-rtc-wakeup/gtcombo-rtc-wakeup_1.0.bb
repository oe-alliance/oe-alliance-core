SUMMARY = "Prepare the GT Combo and GTX Combo for Enigma2 deep standby and timed wake-up"
LICENSE = "MIT"
LIC_FILES_CHKSUM = "file://${COMMON_LICENSE_DIR}/MIT;md5=0835ade698e0bcf8506ecda2f7b4f302"
# amlx3sd: the same BL30 behaviour (KM1, Octagon Spirit: the older BL30 hangs in
# deep standby while secondary cores are only parked).
# GTX Combo: the same SM1 firmware; without it the box hung at power-off unless the
# CPU governor was performance, and a timer set the alarm in the wrong epoch.
COMPATIBLE_MACHINE = "^(gtcombo|gtxcombo|amlsd)$"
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

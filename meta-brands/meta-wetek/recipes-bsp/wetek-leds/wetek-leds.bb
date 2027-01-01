SUMMARY = "Ethernet and WLAN LEDs of the WeTek Play2"
DESCRIPTION = "udev rule that puts the netdev trigger on the ethernet and WLAN LEDs of the front, so each lights while eth0 or wlan0 has a link."
LICENSE = "MIT"
LIC_FILES_CHKSUM = "file://${COMMON_LICENSE_DIR}/MIT;md5=0835ade698e0bcf8506ecda2f7b4f302"

COMPATIBLE_MACHINE = "^wetekplay2$"
PACKAGE_ARCH = "${MACHINE_ARCH}"
INHIBIT_DEFAULT_DEPS = True

SRC_URI = "file://70-wetek-leds.rules"
S = "${UNPACKDIR}"

do_install() {
    install -Dm 0644 ${S}/70-wetek-leds.rules ${D}${nonarch_base_libdir}/udev/rules.d/70-wetek-leds.rules
}

FILES:${PN} = "${nonarch_base_libdir}/udev/rules.d"

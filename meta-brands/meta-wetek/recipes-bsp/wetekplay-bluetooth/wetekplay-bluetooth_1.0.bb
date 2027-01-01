SUMMARY = "Bluetooth of the first WeTek Play and WeTek Core"
DESCRIPTION = "Switches the Bluetooth part of the AP6210 or AP6330 on, loads its patch \
file over the UART and gives it an address of its own: the factory MAC of \
eth0 plus one, as on the Play2."
LICENSE = "MIT"
LIC_FILES_CHKSUM = "file://${COMMON_LICENSE_DIR}/MIT;md5=0835ade698e0bcf8506ecda2f7b4f302"

COMPATIBLE_MACHINE = "^wetek-linux310$"
PACKAGE_ARCH = "${MACHINE_ARCH}"

SRC_URI = "file://wetekplay-bluetooth.init"
S = "${UNPACKDIR}"

inherit update-rc.d

# before bluetoothd (20)
INITSCRIPT_NAME = "wetekplay-bluetooth"
INITSCRIPT_PARAMS = "start 19 2 3 4 5 . stop 21 0 1 6 ."

do_configure[noexec] = True
do_compile[noexec] = True

do_install() {
    install -D -m 0755 ${S}/wetekplay-bluetooth.init ${D}${sysconfdir}/init.d/wetekplay-bluetooth
}

# hciattach is part of bluez5, the patch file comes with the firmware
RDEPENDS:${PN} = "bluez5 kernel-module-hci-uart wetekplay-wlan-firmware"

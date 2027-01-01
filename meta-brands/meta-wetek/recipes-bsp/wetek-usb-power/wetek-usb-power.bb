SUMMARY = "Keep the USB hubs of the WeTek Play2 awake"
DESCRIPTION = "udev rule that disables runtime suspend for USB hubs. dwc2 misses device connects on a suspended root hub or hub, so USB card readers and tuners plugged in later were not detected."
LICENSE = "MIT"
LIC_FILES_CHKSUM = "file://${COMMON_LICENSE_DIR}/MIT;md5=0835ade698e0bcf8506ecda2f7b4f302"

COMPATIBLE_MACHINE = "^wetek-gxbb$"
PACKAGE_ARCH = "${MACHINE_ARCH}"
INHIBIT_DEFAULT_DEPS = True

SRC_URI = "file://70-wetek-usb-hub-power.rules"
S = "${UNPACKDIR}"

do_install() {
    install -Dm 0644 ${S}/70-wetek-usb-hub-power.rules ${D}${nonarch_base_libdir}/udev/rules.d/70-wetek-usb-hub-power.rules
}

FILES:${PN} = "${nonarch_base_libdir}/udev/rules.d"

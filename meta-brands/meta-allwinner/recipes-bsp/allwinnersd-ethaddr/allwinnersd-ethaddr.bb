SUMMARY = "Stable MAC addresses of eth0 and wlan0 on the generic Allwinner SD image"
DESCRIPTION = "Sets the factory MAC addresses Android keeps in its U-Boot environment \
(read only from the eMMC), else addresses made from the SoC ID, on eth0 and wlan0, \
which the mainline drivers would give a random or a shared address. Made after \
amlgx-ethaddr (meta-amlogic)."
LICENSE = "MIT"
LIC_FILES_CHKSUM = "file://${COMMON_LICENSE_DIR}/MIT;md5=0835ade698e0bcf8506ecda2f7b4f302"

COMPATIBLE_MACHINE = "^allwinnersd$"
PACKAGE_ARCH = "${MACHINE_ARCH}"
INHIBIT_DEFAULT_DEPS = True
# r1: -n prints the address (for allwinnersd-xr819)
PR = "r1"

SRC_URI = " \
    file://allwinnersd-ethaddr \
    file://70-allwinnersd-ethaddr.rules \
"
S = "${UNPACKDIR}"

do_install() {
    install -d ${D}${sbindir} ${D}${sysconfdir}/udev/rules.d
    install -m 0755 ${S}/allwinnersd-ethaddr ${D}${sbindir}/allwinnersd-ethaddr
    install -m 0644 ${S}/70-allwinnersd-ethaddr.rules ${D}${sysconfdir}/udev/rules.d/
}

FILES:${PN} = "${sbindir}/allwinnersd-ethaddr ${sysconfdir}/udev/rules.d/70-allwinnersd-ethaddr.rules"

SUMMARY = "Factory MAC address of eth0 on the generic GXL SD image"
DESCRIPTION = "Sets the MAC address the vendor U-Boot reads from its key storage (ethaddr) and the SD boot script passes as mac= on eth0, which the mainline stmmac driver would otherwise give a random address, or a fixed one made from the eMMC number where there is none. A copy of wetek-ethaddr (meta-wetek)."
LICENSE = "MIT"
LIC_FILES_CHKSUM = "file://${COMMON_LICENSE_DIR}/MIT;md5=0835ade698e0bcf8506ecda2f7b4f302"

COMPATIBLE_MACHINE = "^amlgx$"
PR = "r1"
PACKAGE_ARCH = "${MACHINE_ARCH}"
INHIBIT_DEFAULT_DEPS = True

SRC_URI = " \
    file://amlgx-ethaddr \
    file://70-amlgx-ethaddr.rules \
"
S = "${UNPACKDIR}"

# A udev rule sets the address when eth0 appears, before the network hotplug
# brings it up. The init script of earlier versions (rcS S38) took eth0 down
# after the hotplug had started DHCP on it, and the network stayed down.
do_install() {
    install -d ${D}${sbindir} ${D}${sysconfdir}/udev/rules.d
    install -m 0755 ${S}/amlgx-ethaddr ${D}${sbindir}/amlgx-ethaddr
    install -m 0644 ${S}/70-amlgx-ethaddr.rules ${D}${sysconfdir}/udev/rules.d/
}

FILES:${PN} = "${sbindir}/amlgx-ethaddr ${sysconfdir}/udev/rules.d/70-amlgx-ethaddr.rules"

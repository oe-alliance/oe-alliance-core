SUMMARY = "Factory MAC address of eth0 on WeTek boxes"
DESCRIPTION = "Sets the MAC address boot.ini reads from the WeTek key storage (keyman) and passes as mac= on eth0, which the mainline stmmac driver would otherwise give a random address."
LICENSE = "MIT"
LIC_FILES_CHKSUM = "file://${COMMON_LICENSE_DIR}/MIT;md5=0835ade698e0bcf8506ecda2f7b4f302"

COMPATIBLE_MACHINE = "^wetek-gxbb$"
PACKAGE_ARCH = "${MACHINE_ARCH}"
INHIBIT_DEFAULT_DEPS = True

SRC_URI = " \
    file://wetek-ethaddr \
    file://70-wetek-ethaddr.rules \
"
S = "${UNPACKDIR}"

# A udev rule sets the address when eth0 appears, before the network hotplug
# brings it up. The init script of earlier versions (rcS S38) took eth0 down
# after the hotplug had started DHCP on it, and the network stayed down.
do_install() {
    install -d ${D}${sbindir} ${D}${sysconfdir}/udev/rules.d
    install -m 0755 ${S}/wetek-ethaddr ${D}${sbindir}/wetek-ethaddr
    install -m 0644 ${S}/70-wetek-ethaddr.rules ${D}${sysconfdir}/udev/rules.d/
}

FILES:${PN} = "${sbindir}/wetek-ethaddr ${sysconfdir}/udev/rules.d/70-wetek-ethaddr.rules"

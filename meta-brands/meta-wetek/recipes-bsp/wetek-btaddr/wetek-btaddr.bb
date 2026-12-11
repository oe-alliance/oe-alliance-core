SUMMARY = "Bluetooth address of the WeTek Play 2"
DESCRIPTION = "The BCM4330 of the box has no Bluetooth address of its own, so the kernel keeps hci0 unconfigured. Sets the factory MAC of eth0 plus one through the Bluetooth management interface when hci0 appears."
LICENSE = "MIT"
LIC_FILES_CHKSUM = "file://${COMMON_LICENSE_DIR}/MIT;md5=0835ade698e0bcf8506ecda2f7b4f302"

COMPATIBLE_MACHINE = "^wetekplay2$"
PACKAGE_ARCH = "${MACHINE_ARCH}"

SRC_URI = " \
    file://wetek-btaddr.c \
    file://71-wetek-btaddr.rules \
"
S = "${UNPACKDIR}"

do_compile() {
    ${CC} ${CFLAGS} ${LDFLAGS} -o wetek-btaddr ${S}/wetek-btaddr.c
}

do_install() {
    install -d ${D}${sbindir} ${D}${sysconfdir}/udev/rules.d
    install -m 0755 ${B}/wetek-btaddr ${D}${sbindir}/wetek-btaddr
    install -m 0644 ${S}/71-wetek-btaddr.rules ${D}${sysconfdir}/udev/rules.d/
}

FILES:${PN} = "${sbindir}/wetek-btaddr ${sysconfdir}/udev/rules.d/71-wetek-btaddr.rules"

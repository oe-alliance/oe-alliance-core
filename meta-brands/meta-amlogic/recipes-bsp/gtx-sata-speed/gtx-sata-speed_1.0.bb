SUMMARY = "GTX Combo: run the internal SATA bay at 3 Gb/s"
LICENSE = "GPL-2.0-only"
LIC_FILES_CHKSUM = "file://${COMMON_LICENSE_DIR}/GPL-2.0-only;md5=801f80980d171dd6425610833a22dbe6"
COMPATIBLE_MACHINE = "^gtxcombo$"
PACKAGE_ARCH = "${MACHINE_ARCH}"

PR = "r1"

SRC_URI = "file://gtx-sata-speed file://59-gtx-sata-speed.rules"
S = "${UNPACKDIR}"

RDEPENDS:${PN} = "sg3-utils"

do_install() {
	install -Dm0755 ${S}/gtx-sata-speed ${D}${sbindir}/gtx-sata-speed
	install -Dm0644 ${S}/59-gtx-sata-speed.rules ${D}${sysconfdir}/udev/rules.d/59-gtx-sata-speed.rules
}

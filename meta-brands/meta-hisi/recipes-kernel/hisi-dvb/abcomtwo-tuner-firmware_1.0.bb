SUMMARY = "Firmware for the demodulators of the AB-COM Two"
# Si2166: table of the kernel in the Android system of the box. AVL6762: tables of the gtx-dvb-frontends driver.
SECTION = "kernel"
require conf/license/license-close.inc
COMPATIBLE_MACHINE = "^abcomtwo$"
PACKAGE_ARCH = "${MACHINE_ARCH}"

SRC_URI = "${HISI_SOURCE_MIRROR}/abcomtwo-tuner-firmware-${PV}.tar.xz"
SRC_URI[sha256sum] = "ea111ee618f3ca4465f2b2fa0171361e0a138415b24cd3a6993f8c314ac151d6"
S = "${UNPACKDIR}"

do_install() {
    install -d ${D}${nonarch_base_libdir}/firmware
    install -m 0644 ${UNPACKDIR}/*.fw ${D}${nonarch_base_libdir}/firmware/
}

FILES:${PN} = "${nonarch_base_libdir}/firmware"

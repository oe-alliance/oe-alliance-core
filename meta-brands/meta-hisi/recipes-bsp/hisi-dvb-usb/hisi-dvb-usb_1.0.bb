SUMMARY = "Kernel drivers and firmware for USB tuners on receivers with HiSilicon chip"
DESCRIPTION = "DVBSky S960/S960CI, T330 and others: the dvb-usb-v2 drivers of the kernel, their demodulators and \
tuners, and the DS3103 firmware under the name that the m88ds3103 driver of the kernel asks for."
LICENSE = "MIT"
LIC_FILES_CHKSUM = "file://${COMMON_LICENSE_DIR}/MIT;md5=0835ade698e0bcf8506ecda2f7b4f302"

COMPATIBLE_MACHINE = "^(abcomtwo|xsariusq8)$"
PACKAGE_ARCH = "${MACHINE_ARCH}"

INHIBIT_DEFAULT_DEPS = True

do_configure[noexec] = True
do_compile[noexec] = True

do_install() {
    # the same firmware as dvb-fe-ds3103.fw of firmware-dvb-fe-ds3xxx, version 3.7
    install -d ${D}${nonarch_base_libdir}/firmware
    ln -s dvb-fe-ds3103.fw ${D}${nonarch_base_libdir}/firmware/dvb-demod-m88ds3103.fw
}

FILES:${PN} = "${nonarch_base_libdir}/firmware/dvb-demod-m88ds3103.fw"
RDEPENDS:${PN} = "firmware-dvb-fe-ds3xxx"
# dvbsky loads its i2c drivers by name, not by symbol: list them all. sp2 is the CI of the S960CI.
RRECOMMENDS:${PN} = "kernel-module-dvb-usb-dvbsky kernel-module-m88ds3103 kernel-module-ts2020 kernel-module-sp2 \
    kernel-module-si2168 kernel-module-si2157 firmware-dvb-fe-si2168"

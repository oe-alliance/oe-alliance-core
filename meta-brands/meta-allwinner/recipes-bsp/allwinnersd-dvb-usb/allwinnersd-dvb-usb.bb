SUMMARY = "Mainline kernel drivers and firmware for USB DVB tuners on the Allwinner SD image"
DESCRIPTION = "DVBSky S960/S960CI, S952, T330 and others: the mainline dvb-usb-v2 drivers, their i2c demodulators and tuners, and the DS3103 firmware under the name of the mainline m88ds3103 driver. As amlgx-dvb-usb."
LICENSE = "MIT"
LIC_FILES_CHKSUM = "file://${COMMON_LICENSE_DIR}/MIT;md5=0835ade698e0bcf8506ecda2f7b4f302"

COMPATIBLE_MACHINE = "^allwinnersd$"
PACKAGE_ARCH = "${MACHINE_ARCH}"

INHIBIT_DEFAULT_DEPS = "1"
PV = "1.0"

do_configure[noexec] = "1"
do_compile[noexec] = "1"

do_install() {
    # The mainline m88ds3103 asks for dvb-demod-m88ds3103.fw: the same DS3103
    # firmware as dvb-fe-ds3103.fw of firmware-dvb-fe-ds3xxx (DVBSky S960CI,
    # Mutant Legend, 17.12.2026: firmware version 3.7, lock on Astra 19.2E).
    install -d ${D}${nonarch_base_libdir}/firmware
    ln -sf dvb-fe-ds3103.fw ${D}${nonarch_base_libdir}/firmware/dvb-demod-m88ds3103.fw
}

FILES:${PN} = "${nonarch_base_libdir}/firmware/dvb-demod-m88ds3103.fw"
RDEPENDS:${PN} = "firmware-dvb-fe-ds3xxx"
# dvbsky loads its i2c drivers by name (dvb_module_probe), not by symbol: list them all.
# sp2 is the CI of the S960CI/T680CI (see amlx3sd-dvb-usb in meta-amlogic).
RRECOMMENDS:${PN} = "kernel-module-dvb-usb-dvbsky kernel-module-m88ds3103 kernel-module-ts2020 \
    kernel-module-si2168 kernel-module-si2157 kernel-module-sp2"

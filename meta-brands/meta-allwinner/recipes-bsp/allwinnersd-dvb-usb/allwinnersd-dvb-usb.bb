SUMMARY = "Mainline kernel drivers and firmware for USB DVB tuners on the Allwinner SD image"
DESCRIPTION = "DVBSky S960/S960CI, S952, T330 and others: the mainline dvb-usb-v2 drivers, their i2c demodulators and tuners, and the DS3103 firmware under the name of the mainline m88ds3103 driver. As amlgx-dvb-usb."
LICENSE = "MIT"
LIC_FILES_CHKSUM = "file://${COMMON_LICENSE_DIR}/MIT;md5=0835ade698e0bcf8506ecda2f7b4f302"

COMPATIBLE_MACHINE = "^allwinnersd$"
PACKAGE_ARCH = "${MACHINE_ARCH}"

INHIBIT_DEFAULT_DEPS = True
PV = "1.0"
PR = "r1"

# DS3103: firmware 3.B, the one of the LibreELEC dvb-firmware collection
M88DS3103_FIRMWARE_REV = "90261ae2934329f6ca84dd6c72d10d0777bf4b0e"
SRC_URI = "https://raw.githubusercontent.com/LibreELEC/dvb-firmware/${M88DS3103_FIRMWARE_REV}/firmware/dvb-demod-m88ds3103.fw;name=ds3103;downloadfilename=dvb-demod-m88ds3103-3.B.fw"
SRC_URI[ds3103.sha256sum] = "4767ab80ceba4a66315cbec2a07ae1f7ebbd19c5758fd098b932e02c9108eff9"

S = "${UNPACKDIR}"

do_configure[noexec] = True
do_compile[noexec] = True

do_install() {
    # The mainline m88ds3103 asks for dvb-demod-m88ds3103.fw (DS3103) or
    # dvb-demod-m88ds3103b.fw (DS3103B). dvb-fe-ds3103.fw of firmware-dvb-fe-ds3xxx is the
    # one of the DS3103B: some DS3103 run with it (DVBSky S960CI), others do not
    # ("firmware did not run", TeVii S662).
    install -d ${D}${nonarch_base_libdir}/firmware
    install -m 0644 ${UNPACKDIR}/dvb-demod-m88ds3103-3.B.fw ${D}${nonarch_base_libdir}/firmware/dvb-demod-m88ds3103.fw
    ln -sf dvb-fe-ds3103.fw ${D}${nonarch_base_libdir}/firmware/dvb-demod-m88ds3103b.fw
}

FILES:${PN} = "${nonarch_base_libdir}/firmware/dvb-demod-m88ds3103*.fw"
RDEPENDS:${PN} = "firmware-dvb-fe-ds3xxx"
# dvbsky loads its i2c drivers by name (dvb_module_probe), not by symbol: list them all.
# sp2 is the CI of the S960CI/T680CI (see amlx3sd-dvb-usb in meta-amlogic).
RRECOMMENDS:${PN} = "kernel-module-dvb-usb-dvbsky kernel-module-m88ds3103 kernel-module-ts2020 \
    kernel-module-si2168 kernel-module-si2157 kernel-module-sp2"

SUMMARY = "Firmware of the tuners of the first WeTek Play and WeTek Core"
DESCRIPTION = "Demodulator firmware the frontend drivers of the WeTek Play \
load: AVL6211 (DVB-S/S2) and MN88436 (ATSC). The CXD2837 (DVB-T/T2/C) needs \
none. For USB tuners of DVBSky: M88DS3103, Si2168 and Si2158. Taken from the LibreELEC dvb-firmware collection."
# vendor blobs; the collection carries no licence text for them, only its README
LICENSE = "LicenseRef-Proprietary"
LIC_FILES_CHKSUM = "file://README.md;md5=2a5d052244c90ea2d771f038bbd58fcf"
NO_GENERIC_LICENSE[LicenseRef-Proprietary] = "README.md"

COMPATIBLE_MACHINE = "^wetek-linux310$"
PACKAGE_ARCH = "${MACHINE_ARCH}"
INHIBIT_DEFAULT_DEPS = True
PR = "r1"

SRCREV = "90261ae2934329f6ca84dd6c72d10d0777bf4b0e"
SRC_URI = "git://github.com/LibreELEC/dvb-firmware.git;protocol=https;branch=master"
S = "${UNPACKDIR}/${BP}"

WETEK_TUNER_FIRMWARE = "dvb-demod-m88ds3103.fw dvb-demod-si2168-a20-01.fw \
    dvb-demod-si2168-a30-01.fw dvb-demod-si2168-b40-01.fw dvb-tuner-si2158-a20-01.fw"
WETEK_TUNER_FIRMWARE:append:wetek-meson6 = " dvb-fe-avl6211.fw dvb-fe-mn88436-atsc.fw dvb-fe-mn88436-pseq.fw"

do_configure[noexec] = True
do_compile[noexec] = True

do_install() {
    install -d ${D}${nonarch_base_libdir}/firmware
    for fw in ${WETEK_TUNER_FIRMWARE}; do
        install -m 0644 ${S}/firmware/$fw ${D}${nonarch_base_libdir}/firmware/
    done
}

FILES:${PN} = "${nonarch_base_libdir}/firmware"

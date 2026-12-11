SUMMARY = "Firmware of the WeTek Play2 tuner modules"
DESCRIPTION = "Demodulator firmware the mainline frontend drivers of the LibreELEC dvb series load: AVL6211 (DVB-S/S2 module) and MN88436 (ATSC module). The CXD2837/Ascot3 module (DVB-T/T2/C) needs none. Taken from the LibreELEC dvb-firmware collection."
# vendor blobs; the collection carries no licence text for them, only its README
LICENSE = "LicenseRef-Proprietary"
LIC_FILES_CHKSUM = "file://README.md;md5=2a5d052244c90ea2d771f038bbd58fcf"
NO_GENERIC_LICENSE[LicenseRef-Proprietary] = "README.md"

COMPATIBLE_MACHINE = "^wetekplay2$"
PACKAGE_ARCH = "${MACHINE_ARCH}"
INHIBIT_DEFAULT_DEPS = "1"

SRCREV = "90261ae2934329f6ca84dd6c72d10d0777bf4b0e"
SRC_URI = "git://github.com/LibreELEC/dvb-firmware.git;protocol=https;branch=master"
S = "${UNPACKDIR}/${BP}"

do_configure[noexec] = "1"
do_compile[noexec] = "1"

do_install() {
    install -d ${D}${nonarch_base_libdir}/firmware
    for fw in dvb-fe-avl6211.fw dvb-fe-mn88436-atsc.fw dvb-fe-mn88436-pseq.fw; do
        install -m 0644 ${S}/firmware/$fw ${D}${nonarch_base_libdir}/firmware/
    done
}

FILES:${PN} = "${nonarch_base_libdir}/firmware"

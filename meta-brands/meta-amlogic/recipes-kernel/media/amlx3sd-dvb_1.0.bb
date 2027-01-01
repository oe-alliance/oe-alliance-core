SUMMARY = "Tuner drivers for S905X3 boxes with an internal DVB frontend (e.g. Mecool K5)"
DESCRIPTION = "Builds dvb_meson.ko (AVL6862/AVL6762, R848, R912, MxL603/608, AV201x, \
M88RS6060, CXD2878, MxL248, GX1137 and more) from gtx-dvb-frontends. The module plugs into the \
built-in aml_dvb_extern driver and is loaded only on boxes whose device tree \
enables dvb-extern. Boxes without a tuner (e.g. Mecool KM1) never load it."
LICENSE = "GPL-2.0-or-later"
LIC_FILES_CHKSUM = "file://aml_dvb_extern_wrappers.c;beginline=1;endline=18;md5=b2e4d2e73c369838850f2319bfccb22f"
COMPATIBLE_MACHINE = "^amlsd$"

SRC_URI = "git://github.com/oe-alliance-kernels/gtx-dvb-frontends.git;protocol=https;branch=${GTMEDIA_KERNEL_BRANCH} \
    file://0001-aml_dvb_extern_wrappers-add-the-mxl248.patch \
    file://0002-aml_dvb_extern_wrappers-attach-the-m88rs6060.patch \
    file://0003-aml_dvb_extern_wrappers-attach-the-gx1137.patch \
    file://mxl248.c \
    file://mxl248.h \
    file://gx1137_core.c \
    file://gx1137_init.h \
    file://gx1137.h \
    file://a3500c.c \
    file://a3500c.h \
    file://rda5815m_sat.c \
    file://rda5815m_sat.h \
    file://Kbuild.amlx3sd \
    file://82-amlx3sd-dvb.rules \
    file://amlx3sd-dvb.conf \
"
# DS3103: firmware 3.B, the one of the LibreELEC dvb-firmware collection
M88DS3103_FIRMWARE_REV = "90261ae2934329f6ca84dd6c72d10d0777bf4b0e"
SRC_URI:append = " https://raw.githubusercontent.com/LibreELEC/dvb-firmware/${M88DS3103_FIRMWARE_REV}/firmware/dvb-demod-m88ds3103.fw;name=ds3103;downloadfilename=dvb-demod-m88ds3103-3.B.fw"
SRC_URI[ds3103.sha256sum] = "4767ab80ceba4a66315cbec2a07ae1f7ebbd19c5758fd098b932e02c9108eff9"
SRCREV = "${AUTOREV}"
PV = "git"
PKGV = "git${GITPKGV}"
PR = "r6"
S = "${UNPACKDIR}/${BB_GIT_DEFAULT_DESTSUFFIX}"

inherit gitpkgv module

# The upstream Kbuild only builds the GT Combo tuner module; build dvb_meson instead.
do_configure:prepend() {
    install -m 0644 ${UNPACKDIR}/Kbuild.amlx3sd ${S}/Kbuild
    install -m 0644 ${UNPACKDIR}/mxl248.c ${UNPACKDIR}/mxl248.h ${S}/
    install -m 0644 ${UNPACKDIR}/gx1137_core.c ${UNPACKDIR}/gx1137_init.h ${UNPACKDIR}/gx1137.h \
        ${UNPACKDIR}/a3500c.c ${UNPACKDIR}/a3500c.h \
        ${UNPACKDIR}/rda5815m_sat.c ${UNPACKDIR}/rda5815m_sat.h ${S}/
}

MAKE_TARGETS = "modules"
EXTRA_OEMAKE += "-C ${STAGING_KERNEL_DIR} M=${S}"

do_compile:append() {
    test -s "${S}/dvb_meson.ko" || bbfatal "Kbuild did not produce dvb_meson.ko"
}

do_install:append() {
    install -Dm0644 ${UNPACKDIR}/82-amlx3sd-dvb.rules ${D}${sysconfdir}/udev/rules.d/82-amlx3sd-dvb.rules
    install -Dm0644 ${UNPACKDIR}/amlx3sd-dvb.conf ${D}${sysconfdir}/modprobe.d/amlx3sd-dvb.conf
    # ${PN}-usb: the mainline m88ds3103 asks for dvb-demod-m88ds3103.fw (DS3103) or
    # dvb-demod-m88ds3103b.fw (DS3103B). dvb-fe-ds3103.fw of firmware-dvb-fe-ds3xxx is the
    # one of the DS3103B: some DS3103 run with it (DVBSky S960CI), others do not
    # ("firmware did not run", TeVii S662).
    install -d ${D}${nonarch_base_libdir}/firmware
    install -m 0644 ${UNPACKDIR}/dvb-demod-m88ds3103-3.B.fw ${D}${nonarch_base_libdir}/firmware/dvb-demod-m88ds3103.fw
    ln -sf dvb-fe-ds3103.fw ${D}${nonarch_base_libdir}/firmware/dvb-demod-m88ds3103b.fw
    # MxL248 (Beacon UCA-BI60R): the boot menu reads its firmware from Android (read only)
    # to amlx3sd/tee/, amlx3sd-vdec-tee copies it from there.
    ln -sf /run/amlx3sd-tee/dvb-demod-mxl248.fw ${D}${nonarch_base_libdir}/firmware/dvb-demod-mxl248.fw
    # AVL6261 (Mecool KT1 S2X): without this file its driver gives up.
    install -m 0644 ${S}/firmware/avl6261.patch ${D}${nonarch_base_libdir}/firmware/avl6261.patch
}

# ${PN}: built-in tuners only (goes into the image).
FILES:${PN} += "${sysconfdir}/udev/rules.d ${sysconfdir}/modprobe.d \
    ${nonarch_base_libdir}/firmware/avl6261.patch \
    ${nonarch_base_libdir}/firmware/dvb-demod-mxl248.fw \
    ${nonarch_base_libdir}/modules/${KERNEL_VERSION}/extra/modules.order.*"
RDEPENDS:${PN} += "kernel-module-dvb-meson"

# ${PN}-usb: USB tuners (DVBSky S960/T330 etc.). Meant for the feed; amlx3sd.conf
# pulls it into the image only for the first USB tuner tests.
PACKAGES =+ "${PN}-usb"
ALLOW_EMPTY:${PN}-usb = "1"
FILES:${PN}-usb = "${nonarch_base_libdir}/firmware/dvb-demod-m88ds3103*.fw"
RDEPENDS:${PN}-usb = "firmware-dvb-fe-ds3xxx"
# dvbsky loads its i2c drivers by name (dvb_module_probe), not by symbol: list them all.
# sp2 is the CI of the S960CI/T680CI: without it, the 5.15 error path of
# dvbsky_s960c_attach detaches the freed frontend, an oops, and PANIC_ON_OOPS resets
# the box into Android (KM1, 12.12.2026).
RRECOMMENDS:${PN}-usb = "kernel-module-dvb-usb-dvbsky kernel-module-m88ds3103 kernel-module-ts2020 \
    kernel-module-si2168 kernel-module-si2157 kernel-module-sp2"

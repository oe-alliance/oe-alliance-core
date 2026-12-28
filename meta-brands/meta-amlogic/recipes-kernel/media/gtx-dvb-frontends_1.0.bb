SUMMARY = "GTMedia Combo DVB frontend drivers and Amlogic attachment callbacks"
require conf/license/license-close.inc
GTX_TUNER_FIRMWARE_LICENSE := "${LICENSE}"
GTX_TUNER_FIRMWARE_LIC_FILES := "${LIC_FILES_CHKSUM}"
GTX_MODULE_LICENSE = "GPL-2.0-or-later"
LICENSE = "${GTX_MODULE_LICENSE}"
LICENSE:gtcombo = "${GTX_MODULE_LICENSE} AND ${GTX_TUNER_FIRMWARE_LICENSE}"
LICENSE:${PN}-m88tc6800-firmware = "${GTX_TUNER_FIRMWARE_LICENSE}"
LIC_FILES_CHKSUM = "file://aml_dvb_extern_wrappers.c;beginline=1;endline=18;md5=b2e4d2e73c369838850f2319bfccb22f"
LIC_FILES_CHKSUM:append:gtcombo = " ${GTX_TUNER_FIRMWARE_LIC_FILES}"
COMPATIBLE_MACHINE = "^gtmedia-combo$"

GTMEDIA_KERNEL_BRANCH ?= "5.15.196"
SRC_URI = "git://github.com/oe-alliance-kernels/gtx-dvb-frontends.git;protocol=https;branch=${GTMEDIA_KERNEL_BRANCH} \
    file://0001-m88rs6060-add-hardware-fft-spectrum-scan.patch \
    "
SRCREV = "${AUTOREV}"
PV = "git"
PKGV = "git${GITPKGV}"
# r2 (gtcombo r6): FFT spectrum of the M88RS6060 for blindscan-s2 (/proc/gtx_spectrum)
PR = "r2"
PR:gtcombo = "r6"
S = "${UNPACKDIR}/${BB_GIT_DEFAULT_DESTSUFFIX}"

inherit gitpkgv module
FILES:${PN} += "${nonarch_base_libdir}/modules/${KERNEL_VERSION}/extra/modules.order.*"

MAKE_TARGETS = "modules"
EXTRA_OEMAKE += "-C ${STAGING_KERNEL_DIR} M=${S}"
KERNEL_MODULE_AUTOLOAD += "gtx_frontends"
KERNEL_MODULE_AUTOLOAD:append:gtxcombo = " gtx_antenna_power"
RDEPENDS:${PN} += "gtx-sat-firmware"
RDEPENDS:${PN}:append:gtxcombo = " kernel-module-gtx-antenna-power"
do_compile:append() {
    test -s "${S}/gtx_frontends.ko" || bbfatal "Kbuild did not produce gtx_frontends.ko"
}

# The C20 tuner requests the firmware by its basename from the firmware root.
PACKAGES:prepend:gtcombo = "${PN}-m88tc6800-firmware "
FILES:${PN}-m88tc6800-firmware = "${nonarch_base_libdir}/firmware/dvb-tuner-m88tc6800.fw"
do_install:append:gtcombo() {
    install -Dm0644 "${S}/firmware/dvb-tuner-m88tc6800.fw" "${D}${nonarch_base_libdir}/firmware/dvb-tuner-m88tc6800.fw"
}

RDEPENDS:${PN}:append:gtcombo = " ${PN}-m88tc6800-firmware"
python populate_packages:prepend:gtcombo() {
    module = "kernel-module-gtx-frontends"
    for package in d.getVar("PACKAGES").split():
        if not d.getVar("LICENSE:" + package):
            d.setVar("LICENSE:" + package, d.getVar("GTX_MODULE_LICENSE"))
        if package == module or module in (d.getVar("RPROVIDES:" + package) or "").split():
            d.appendVar("RDEPENDS:" + package, " " + d.getVar("PN") + "-m88tc6800-firmware")
}

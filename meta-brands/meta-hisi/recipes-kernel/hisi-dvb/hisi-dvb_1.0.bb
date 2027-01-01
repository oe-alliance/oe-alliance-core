SUMMARY = "Linux DVB interface of the HiSilicon receivers"
DESCRIPTION = "Demux, video, audio and CA devices, /proc/stb, HDMI-CEC, encoder device and remote control \
on top of the SDK drivers (hisi-msp). The decoding itself is controlled by hisi-reader."
SECTION = "kernel/modules"
LICENSE = "GPL-2.0-or-later"
LIC_FILES_CHKSUM = "file://${COMMON_LICENSE_DIR}/GPL-2.0-or-later;md5=fed54355545ffd980b814dab4a3b312c"
COMPATIBLE_MACHINE = "^(abcomtwo|xsariusq8)$"
PACKAGE_ARCH = "${MACHINE_ARCH}"
DEPENDS = "hisi-msp"
RDEPENDS:${PN} = "hisi-msp kernel-module-dvb-core kernel-module-rc-core"
RDEPENDS:${PN}:append:abcomtwo = " abcomtwo-tuner-firmware"
inherit module update-rc.d

# ".sh": the rc of OE-Alliance starts all other scripts of runlevel 3 at the same time. Enigma2 waits for these.
INITSCRIPT_NAME = "hisi-dvb.sh"
# after hisi-msp (20)
INITSCRIPT_PARAMS = "start 21 2 3 4 5 ."

# board: files of the machine (tuners, GPIOs, identity, remote control)
SRC_URI = "file://src \
    file://board \
    file://hisi-dvb.init \
"
S = "${UNPACKDIR}/src"

EXTRA_OEMAKE += "HISI_BOARD=${UNPACKDIR}/board HISI_MSP_INCLUDE=${STAGING_INCDIR}/hisi-msp"
# KBUILD_EXTRA_SYMBOLS itself is set by module.bbclass, only for recipes named kernel-module-*
HISI_MSP_SYMBOLS = "${STAGING_INCDIR}/hisi-msp/Module.symvers"

do_compile() {
    unset CFLAGS CPPFLAGS CXXFLAGS LDFLAGS
    oe_runmake -C ${STAGING_KERNEL_BUILDDIR} M=${S} KERNEL_SRC=${STAGING_KERNEL_DIR} \
        CC="${KERNEL_CC}" LD="${KERNEL_LD}" AR="${KERNEL_AR}" \
        KBUILD_EXTRA_SYMBOLS="${HISI_MSP_SYMBOLS}" modules 2>&1 | tee ${T}/modules.log
    if grep 'undefined!' ${T}/modules.log; then
        bbfatal "unresolved symbols"
    fi
}

do_install() {
    install -d ${D}${nonarch_base_libdir}/modules/${KERNEL_VERSION}/hisi
    find ${S} -name '*.ko' -exec install -m 0644 {} ${D}${nonarch_base_libdir}/modules/${KERNEL_VERSION}/hisi/ \;
    install -Dm0755 ${UNPACKDIR}/hisi-dvb.init ${D}${sysconfdir}/init.d/hisi-dvb.sh
    install -d ${D}${includedir}/${BPN}
    install -m 0644 ${S}/abi/*.h ${D}${includedir}/${BPN}/
}

KERNEL_SPLIT_MODULES = "0"
# before the network, the Wi-Fi interface takes a moment to appear
KERNEL_MODULE_AUTOLOAD += "hisi-wireless"
FILES:${PN} += "${sysconfdir}/init.d "

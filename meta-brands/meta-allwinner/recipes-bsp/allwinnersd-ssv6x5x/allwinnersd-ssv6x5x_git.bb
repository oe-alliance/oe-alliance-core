SUMMARY = "iComm SSV6006C WLAN of allwinnersd boxes"
DESCRIPTION = "The out-of-tree mac80211 driver ssv6x5x (cdhigh/armbian_sv6256p, the vendor \
driver ported to current kernels) for the WLAN chip on SDIO (Axas A1 HD 4K). The firmware is \
not in the image: allwinnersd-boxinfo copies it from the box's own Android. The init script \
loads the driver after that."
LICENSE = "GPL-3.0-or-later"
LIC_FILES_CHKSUM = "file://LICENSE;md5=1ebbd3e34237af26da5dc08a4e440464"
COMPATIBLE_MACHINE = "^allwinnersd$"

SRC_URI = "git://github.com/cdhigh/armbian_sv6256p.git;protocol=https;branch=main \
    file://0001-use-strscpy-the-kernel-has-no-strncpy-any-more.patch \
    file://0002-program-the-MAC-address-of-the-interface-not-the-one.patch \
    file://allwinnersd-ssv6x5x.init \
    file://allwinnersd-ssv6x5x.conf \
"
SRCREV = "d0c7c5a966e520ece255e5b4d68d1c744e957c3e"
PV = "1.0+git"
# r1: works with the address of allwinnersd-ethaddr (0002)
PR = "r1"

inherit module update-rc.d

MAKE_TARGETS = "modules"
EXTRA_OEMAKE += "-C ${STAGING_KERNEL_DIR} M=${S}"

INITSCRIPT_NAME = "allwinnersd-ssv6x5x"
# after allwinnersd-boxinfo (rcS S41), which copies the firmware from Android
INITSCRIPT_PARAMS = "start 42 S ."

do_install:append() {
    # the settings the driver opens itself; crystal and regulator as in the Android of the Axas A1
    install -Dm0644 ${S}/ssv6x5x-wifi.cfg ${D}${nonarch_base_libdir}/firmware/ssv6x5x-wifi.cfg
    install -Dm0755 ${UNPACKDIR}/allwinnersd-ssv6x5x.init ${D}${sysconfdir}/init.d/allwinnersd-ssv6x5x
    install -Dm0644 ${UNPACKDIR}/allwinnersd-ssv6x5x.conf ${D}${sysconfdir}/modprobe.d/allwinnersd-ssv6x5x.conf
}

FILES:${PN} += "${sysconfdir}/init.d ${sysconfdir}/modprobe.d \
    ${nonarch_base_libdir}/firmware/ssv6x5x-wifi.cfg \
    ${nonarch_base_libdir}/modules/${KERNEL_VERSION}/extra/modules.order.*"
RDEPENDS:${PN} = "kernel-module-mac80211 kernel-module-cfg80211"

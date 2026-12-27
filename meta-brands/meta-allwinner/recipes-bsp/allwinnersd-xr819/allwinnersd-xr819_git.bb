SUMMARY = "Allwinner XR819 WLAN of allwinnersd boxes"
DESCRIPTION = "The out-of-tree mac80211 driver xradio (fifteenhex/xradio, the vendor driver \
ported to current kernels) for the WLAN chip on SDIO (T95 Max, X96Q), 2.4 GHz only. The firmware is \
not in the image: allwinnersd-boxinfo copies it from the box's own Android. The init script \
loads the driver after that."
LICENSE = "GPL-2.0-only"
LIC_FILES_CHKSUM = "file://LICENSE;md5=a23a74b3f4caf9616230789d94217acb"
COMPATIBLE_MACHINE = "^allwinnersd$"

SRC_URI = "git://github.com/fifteenhex/xradio.git;protocol=https;branch=master \
    file://0001-xradio-take-the-MAC-address-from-a-module-parameter.patch \
    file://allwinnersd-xr819.init \
    file://allwinnersd-xr819.conf \
"
SRCREV = "607322abfdff68ecead4464eccaa8e592b8c7efd"
PV = "1.0+git"

inherit module update-rc.d

MAKE_TARGETS = "modules"
EXTRA_OEMAKE += "-C ${STAGING_KERNEL_DIR} M=${S}"

INITSCRIPT_NAME = "allwinnersd-xr819"
# after allwinnersd-boxinfo (rcS S41), which copies the firmware from Android
INITSCRIPT_PARAMS = "start 42 S ."

do_install:append() {
    install -Dm0755 ${UNPACKDIR}/allwinnersd-xr819.init ${D}${sysconfdir}/init.d/allwinnersd-xr819
    install -Dm0644 ${UNPACKDIR}/allwinnersd-xr819.conf ${D}${sysconfdir}/modprobe.d/allwinnersd-xr819.conf
}

FILES:${PN} += "${sysconfdir}/init.d ${sysconfdir}/modprobe.d \
    ${nonarch_base_libdir}/modules/${KERNEL_VERSION}/extra/modules.order.*"
# allwinnersd-ethaddr: the MAC address for the driver
RDEPENDS:${PN} = "kernel-module-mac80211 kernel-module-cfg80211 allwinnersd-ethaddr"

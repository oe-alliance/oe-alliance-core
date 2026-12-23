SUMMARY = "Unisoc UWE5622 WLAN and Bluetooth of allwinnersd boxes"
DESCRIPTION = "The out-of-tree drivers of armbian/uwe5622 for the WLAN/BT module on SDIO \
(Mutant XtreamZ): uwe5622_bsp_sdio (the chip), sprdwl_ng (WLAN, cfg80211) and sprdbt_tty \
(Bluetooth over SDIO, /dev/ttyBT0). The firmware and the calibration of the box are not in \
the image: allwinnersd-boxinfo copies them from the box's own Android. The init script \
loads the drivers after that, powers Bluetooth on and hands /dev/ttyBT0 to the kernel with \
btattach."
LICENSE = "GPL-2.0-only"
LIC_FILES_CHKSUM = "file://unisocwcn/platform/wcn_boot.c;beginline=1;endline=12;md5=e5e65bcab12f13ef102dfefc3e65f081"
COMPATIBLE_MACHINE = "^allwinnersd$"

SRC_URI = "git://github.com/armbian/uwe5622.git;protocol=https;branch=master \
    file://0001-sprdwl-leave-out-the-extended-capabilities-of-the-host.patch \
    file://allwinnersd-uwe5622.init \
    file://allwinnersd-uwe5622.conf \
"
SRCREV = "42f2b31c8e10364213c3b284f87e8ae0fe70dd39"
PV = "1.0+git"
PR = "r3"

inherit module update-rc.d

MAKE_TARGETS = "modules"
# The Allwinner variant without BSP helpers (mmc-pwrseq powers the chip), WLAN and
# Bluetooth as modules, as dkms.conf of the repository builds them. Plus what Kconfig
# gives an in-tree build and dkms.conf leaves out (default y and select do not apply
# outside the kernel tree; the sources ask the C macros with IS_ENABLED):
# - TTY_OVERY_SDIO_BT_VENDOR_INIT: the Bluetooth setup (PSKEY/RF, bdaddr=) in sprdbt_tty
# - AW_BIND_VERIFY (selected on sunxi): the answer to the bind check of the firmware,
#   without it the chip stops at SYNC_VERIFY_WAITING and the download times out.
EXTRA_OEMAKE += "-C ${STAGING_KERNEL_DIR} M=${S} \
    CONFIG_AW_WIFI_DEVICE_UWE5622=y CONFIG_WLAN_UWE5622=m CONFIG_TTY_OVERY_SDIO=m \
    CONFIG_TTY_OVERY_SDIO_BT_VENDOR_INIT=y CONFIG_AW_BIND_VERIFY=y"
export KCFLAGS = "-DCONFIG_TTY_OVERY_SDIO_BT_VENDOR_INIT=1 -DCONFIG_AW_BIND_VERIFY=1"

INITSCRIPT_NAME = "allwinnersd-uwe5622"
# after allwinnersd-boxinfo (rcS S41), which copies the firmware from Android
INITSCRIPT_PARAMS = "start 42 S ."

do_install:append() {
    install -Dm0755 ${UNPACKDIR}/allwinnersd-uwe5622.init ${D}${sysconfdir}/init.d/allwinnersd-uwe5622
    install -Dm0644 ${UNPACKDIR}/allwinnersd-uwe5622.conf ${D}${sysconfdir}/modprobe.d/allwinnersd-uwe5622.conf
}

FILES:${PN} += "${sysconfdir}/init.d ${sysconfdir}/modprobe.d \
    ${nonarch_base_libdir}/modules/${KERNEL_VERSION}/extra/modules.order.*"
RDEPENDS:${PN} = "bluez5 kernel-module-hci-uart"

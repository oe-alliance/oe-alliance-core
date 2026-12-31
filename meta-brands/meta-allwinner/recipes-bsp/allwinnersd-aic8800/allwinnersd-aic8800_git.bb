SUMMARY = "AICSemi AIC8800D80 WLAN and Bluetooth of allwinnersd boxes"
DESCRIPTION = "The out-of-tree SDIO drivers of oe-alliance-drivers/aic8800 for the WLAN/BT \
module on SDIO (X96Q Pro+): aic8800_bsp (the chip and its firmware) and aic8800_fdrv (WLAN, \
cfg80211). Bluetooth runs over the UART of the box: the init script takes it out of reset, \
loads the drivers, which also give it its patches, and hands the UART to the kernel with \
btattach. The USB variant of the chip is another driver (firmware-aic8800d80)."
LICENSE = "GPL-2.0-only AND LicenseRef-Proprietary"
LIC_FILES_CHKSUM = "file://src/SDIO/driver_fw/driver/aic8800/aic8800_bsp/aic_bsp_main.c;beginline=478;endline=478;md5=787eb329e3eac3e58f47744d2cf33699"
COMPATIBLE_MACHINE = "^allwinnersd$"

SRC_URI = "git://github.com/oe-alliance-drivers/aic8800.git;protocol=https;branch=master \
    file://0001-SDIO-the-patches-of-debian-patches.patch \
    file://0002-SDIO-aic8800_fdrv-build-with-Linux-7.3.patch \
    file://allwinnersd-aic8800.init \
    file://allwinnersd-aic8800.conf \
"
SRCREV = "f58fbc2898376388b6771ed2cc3cf0e1ce4fa814"
PV = "1.0+git"

inherit module update-rc.d

AIC_DIR = "src/SDIO/driver_fw"
MAKE_TARGETS = "modules"
MODULES_MODULE_SYMVERS_LOCATION = "${AIC_DIR}/driver/aic8800"
# aic8800_btlpm is Android's Bluetooth sleep driver
EXTRA_OEMAKE += "-C ${STAGING_KERNEL_DIR} M=${S}/${AIC_DIR}/driver/aic8800 CONFIG_AIC8800_BTLPM_SUPPORT=n"

INITSCRIPT_NAME = "allwinnersd-aic8800"
# with the other WLAN modules, before networking and bluetoothd (rc5)
INITSCRIPT_PARAMS = "start 42 S ."

do_install:append() {
    install -Dm0755 ${UNPACKDIR}/allwinnersd-aic8800.init ${D}${sysconfdir}/init.d/allwinnersd-aic8800
    install -Dm0644 ${UNPACKDIR}/allwinnersd-aic8800.conf ${D}${sysconfdir}/modprobe.d/allwinnersd-aic8800.conf
    # aic8800_bsp opens these itself (not through the firmware loader)
    install -d ${D}${nonarch_base_libdir}/firmware/aic8800_fw/SDIO/aic8800D80
    install -m 0644 ${S}/${AIC_DIR}/fw/aic8800D80/* ${D}${nonarch_base_libdir}/firmware/aic8800_fw/SDIO/aic8800D80/
}

PACKAGES =+ "${PN}-firmware"
LICENSE:${PN} = "GPL-2.0-only"
LICENSE:${PN}-firmware = "LicenseRef-Proprietary"
FILES:${PN}-firmware = "${nonarch_base_libdir}/firmware"
FILES:${PN} += "${sysconfdir}/init.d ${sysconfdir}/modprobe.d \
    ${nonarch_base_libdir}/modules/${KERNEL_VERSION}/extra/modules.order.*"
RDEPENDS:${PN} = "${PN}-firmware bluez5 kernel-module-hci-uart kernel-module-rfkill-gpio"

SUMMARY = "WLAN of the MediaTek MT7668 in amlx3sd boxes"
DESCRIPTION = "MediaTek driver for the WLAN function (SDIO 037a:7608) of the MT7668 \
module of the Mecool KM1: the Android driver ported to Linux, as CoreELEC builds it \
for its Amlogic 5.15 kernel (package mt7668-wifi-bt). Only the WLAN part: the \
Bluetooth function of the module stays with btmtksdio (amlx3sd-bluetooth), which \
also powers the module up. The firmware comes with the driver."
LICENSE = "BSD-3-Clause OR GPL-2.0-only"
LIC_FILES_CHKSUM = "file://drv_wlan/MT6632/wlan/os/linux/gl_init.c;beginline=1;endline=51;md5=29ea75a7d96400f9acdbae2b6d7effd0"
COMPATIBLE_MACHINE = "^amlx3sd$"

# The commit CoreELEC builds (coreelec-22, projects/Amlogic-ce/packages/linux-drivers/amlogic/mt7668-wifi-bt).
SRC_URI = "git://github.com/CoreELEC/MT7668.git;protocol=https;branch=master \
           file://0001-wlan-register-proc-entries-with-proc_ops.patch"
SRCREV = "8bfb0479ea607c3bab4a5f4e3dcc6be2278d6f79"
PV = "1.0+git"
S = "${UNPACKDIR}/${BB_GIT_DEFAULT_DESTSUFFIX}/MT7668-WiFi"

inherit module

MAKE_TARGETS = "modules"
EXTRA_OEMAKE += "-C ${STAGING_KERNEL_DIR} M=${S}"

# The vendor code sets -Werror and GCC warns about many unused variables.
do_configure:append() {
    sed -i 's/^ccflags-y += -Werror$/ccflags-y += -Wno-error/' ${S}/drv_wlan/MT6632/wlan/Makefile
}

do_install:append() {
    install -d ${D}${nonarch_base_libdir}/firmware
    for f in EEPROM_MT7668.bin EEPROM_MT7668_e1.bin TxPwrLimit_MT76x8.dat wifi.cfg \
        mt7668_patch_e0_hdr.bin mt7668_patch_e1_hdr.bin mt7668_patch_e2_hdr.bin \
        WIFI_RAM_CODE_MT7668.bin WIFI_RAM_CODE_MT7668_E2.bin \
        WIFI_RAM_CODE2_SDIO_MT7668.bin WIFI_RAM_CODE2_SDIO_MT7668_E2.bin WIFI_RAM_CODE2_MT7668_E2.bin; do
        install -m 0644 ${S}/7668_firmware/$f ${D}${nonarch_base_libdir}/firmware/
    done
}

FILES:${PN} += "${nonarch_base_libdir}/firmware"
# Kbuild leaves its module list next to the module, as in amlx3sd-dvb.
FILES:${PN} += "${nonarch_base_libdir}/modules/${KERNEL_VERSION}/extra/modules.order.*"
RDEPENDS:${PN} += "kernel-module-wlan-mt76x8-sdio amlx3sd-bluetooth"

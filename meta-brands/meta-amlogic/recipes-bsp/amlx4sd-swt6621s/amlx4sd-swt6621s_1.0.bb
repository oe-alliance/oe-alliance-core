SUMMARY = "WLAN and Bluetooth of the SeekWave SWT6621S in amlx4sd boxes"
DESCRIPTION = "Driver for the SeekWave SWT6621S (SDIO 1ffe:6621, Wi-Fi 6 and Bluetooth), \
e.g. in the HS86 Pro 16 (S905Y5). Three modules: the SDIO bus driver that loads the \
firmware, WLAN and Bluetooth."
LICENSE = "GPL-2.0-only"
LIC_FILES_CHKSUM = "file://LICENSE;md5=570a9b3749dd0463a1778803b12a6dce"
COMPATIBLE_MACHINE = "^amlx4sd$"

# The firmware comes from the Android of the HS86 Pro 16 and carries no licence text.
SRC_URI = "git://github.com/retro98boy/swt6621s.git;protocol=https;nobranch=1 \
    file://0001-cfg80211-api-level.patch \
    file://0002-leave-wext-to-cfg80211.patch \
    file://0003-take-the-amlogic-wifi-address.patch \
    file://amlx4sd-swt6621s.conf \
    https://source.mynonpublic.com/amlogic/swt6621s-firmware-20250805.tar.gz;name=firmware \
"
SRC_URI[firmware.sha256sum] = "5da99ab8c97d8b926ceff173388e5397c5dee2115968c6537c866298eb6e7bc0"
SRCREV = "e49829a8919391af5d564245b3292544480bbb16"
PV = "1.0+git"
PR = "r1"
S = "${UNPACKDIR}/${BB_GIT_DEFAULT_DESTSUFFIX}"

inherit module

MAKE_TARGETS = "modules"
# 393984 = 6.3.0: the Amlogic 5.15 kernel has the cfg80211 of about Linux 6.3.
EXTRA_OEMAKE += "-C ${STAGING_KERNEL_DIR} M=${S}/src SKW_CFG80211_VERSION=393984"

do_install:append() {
    install -d ${D}${nonarch_base_libdir}/firmware
    install -m 0644 ${UNPACKDIR}/swt6621s-firmware-20250805/* ${D}${nonarch_base_libdir}/firmware/
    install -Dm0644 ${UNPACKDIR}/amlx4sd-swt6621s.conf ${D}${sysconfdir}/modprobe.d/amlx4sd-swt6621s.conf
}

FILES:${PN} += "${nonarch_base_libdir}/firmware ${sysconfdir}/modprobe.d"
# Kbuild leaves its module list next to the module, as in amlx3sd-dvb.
FILES:${PN} += "${nonarch_base_libdir}/modules/${KERNEL_VERSION}/extra/modules.order.*"
RDEPENDS:${PN} += "kernel-module-skw-sdio-lite kernel-module-swt6621s-wifi kernel-module-skwbt"

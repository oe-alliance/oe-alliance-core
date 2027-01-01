SUMMARY = "Mainline kernel drivers for USB network adapters on the generic Allwinner SD image"
DESCRIPTION = "The out-of-tree vendor drivers of meta-oe do not build against Linux 7.3 and are skipped for allwinnersd (allwinnersd.inc). This package takes their names, so the Enigma2 driver plugins still install, and pulls the mainline modules and firmware for the same chips."
LICENSE = "MIT"
LIC_FILES_CHKSUM = "file://${COMMON_LICENSE_DIR}/MIT;md5=0835ade698e0bcf8506ecda2f7b4f302"

# A copy of amlgx-netdrivers (meta-amlogic): keep both in step.
COMPATIBLE_MACHINE = "^allwinnersd$"
PACKAGE_ARCH = "${MACHINE_ARCH}"

INHIBIT_DEFAULT_DEPS = True
ALLOW_EMPTY:${PN} = "1"

# keep in step with SKIP_RECIPE in allwinnersd.inc
RPROVIDES:${PN} = "${ALLWINNERSD_VENDOR_NETDRIVERS}"

# rtl8188 and rtl8192cu firmware come from firmware-rtl8188eu and
# firmware-rtl8192cu of meta-oe (the r8188eu and rtl8192cu plugins), the
# linux-firmware packages carry the same files

RRECOMMENDS:${PN} = " \
    kernel-module-mt7601u kernel-module-mt76x0u kernel-module-mt76x2u kernel-module-mt7921u \
    kernel-module-rt2800usb kernel-module-rtl8xxxu kernel-module-rtl8192cu \
    kernel-module-rtw88-8821cu kernel-module-rtw88-8822bu kernel-module-rtw88-8822cu \
    kernel-module-rtw88-8723du kernel-module-rtw88-8814au kernel-module-rtw88-8821au \
    kernel-module-rtw88-8812au kernel-module-rtw89-8851bu kernel-module-rtw89-8852au \
    kernel-module-rtw89-8852bu kernel-module-rtw89-8852cu kernel-module-r8723bs \
    kernel-module-ax88179-178a kernel-module-btusb \
    linux-firmware-mt7601u linux-firmware-mt7650 linux-firmware-mt76x2 linux-firmware-mediatek \
    linux-firmware-rtl8723 linux-firmware-rtl8812 \
    linux-firmware-rtl8814 linux-firmware-rtl8821 linux-firmware-rtl8822 linux-firmware-rtl8851 \
    linux-firmware-rtl8852 \
"

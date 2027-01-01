SUMMARY = "WLAN and Bluetooth firmware of the first WeTek Play and WeTek Core"
DESCRIPTION = "Firmware and board NVRAM of the module, AP6210 (BCM40181) in the \
Play and AP6330 (BCM4330) in the Core, for the dhd driver of the Amlogic kernel \
and the patch file of its Bluetooth part, from the firmware collection of \
LibreELEC 9.0."
require conf/license/license-close.inc
COMPATIBLE_MACHINE = "^wetek-linux310$"
PACKAGE_ARCH = "${MACHINE_ARCH}"
INHIBIT_DEFAULT_DEPS = True
PR = "r1"

FW_REV = "b74369c"
SRC_URI = "https://sources.libreelec.tv/mirror/wlan-firmware-aml/wlan-firmware-aml-${FW_REV}.tar.xz"
SRC_URI[sha256sum] = "a5c3e42c213e9cf9e0ee691b7e5af6484a6913446b41120bea4f71ee9ec7117c"
PV = "0+git-${FW_REV}"
S = "${UNPACKDIR}/wlan-firmware-aml-${FW_REV}"

do_configure[noexec] = True
do_compile[noexec] = True

do_install:wetek-meson8() {
    fw=${D}${nonarch_base_libdir}/firmware/brcm
    install -d $fw
    install -m 0644 ${S}/bcm_ampak/config/AP6330/Wi-Fi/fw_bcm40183b2.bin $fw/
    install -m 0644 ${S}/bcm_ampak/config/AP6330/Wi-Fi/fw_bcm40183b2_apsta.bin $fw/
    install -m 0644 ${S}/bcm_ampak/config/AP6330/Wi-Fi/fw_bcm40183b2_p2p.bin $fw/
    # the module has an address of its own
    grep -vi '^macaddr' ${S}/bcm_ampak/config/AP6330/Wi-Fi/nvram_ap6330.txt > $fw/nvram_ap6330.txt
    chmod 0644 $fw/nvram_ap6330.txt
    # hciattach looks for the name the chip reports
    install -m 0644 ${S}/bcm_ampak/config/AP6330/BT/bcm40183b2.hcd $fw/BCM4330B1.hcd
}

do_install:wetek-meson6() {
    fw=${D}${nonarch_base_libdir}/firmware/brcm
    install -d $fw
    install -m 0644 ${S}/bcm_ampak/config/40181/fw_bcm40181a2.bin $fw/
    install -m 0644 ${S}/bcm_ampak/config/40181/fw_bcm40181a2_apsta.bin $fw/
    install -m 0644 ${S}/bcm_ampak/config/40181/fw_bcm40181a2_p2p.bin $fw/
    # the module has an address of its own, the one in here is the same on
    # every box
    grep -vi '^macaddr' ${S}/bcm_ampak/config/40181/nvram.txt > $fw/nvram_ap6210.txt
    chmod 0644 $fw/nvram_ap6210.txt
    # hciattach looks for the name the chip reports: BCM20702A
    install -m 0644 ${S}/bcm_ampak/config/AP6210/BT/bcm20710a1.hcd $fw/BCM20702A1.hcd
}

FILES:${PN} = "${nonarch_base_libdir}/firmware/brcm"

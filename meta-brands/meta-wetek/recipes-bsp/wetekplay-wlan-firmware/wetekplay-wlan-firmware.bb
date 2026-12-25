SUMMARY = "WLAN and Bluetooth firmware of the first WeTek Play (AP6210)"
DESCRIPTION = "Firmware and board NVRAM of the BCM40181 in the AP6210 module \
for the dhd driver of the Amlogic kernel and the patch file of its Bluetooth \
part, from the firmware collection of LibreELEC 9.0."
require conf/license/license-close.inc
COMPATIBLE_MACHINE = "^wetekplay$"
PACKAGE_ARCH = "${MACHINE_ARCH}"
INHIBIT_DEFAULT_DEPS = "1"

FW_REV = "b74369c"
SRC_URI = "https://sources.libreelec.tv/mirror/wlan-firmware-aml/wlan-firmware-aml-${FW_REV}.tar.xz"
SRC_URI[sha256sum] = "a5c3e42c213e9cf9e0ee691b7e5af6484a6913446b41120bea4f71ee9ec7117c"
PV = "0+git-${FW_REV}"
S = "${UNPACKDIR}/wlan-firmware-aml-${FW_REV}"

do_configure[noexec] = "1"
do_compile[noexec] = "1"

do_install() {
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

SUMMARY = "Broadcom SDIO WLAN/BT firmware and board NVRAM for WeTek receivers"
DESCRIPTION = "brcmfmac firmware, NVRAM and Bluetooth patch files with the \
board names LibreELEC uses (brcmfmac picks <chip>-sdio.<compatible>.*)."
require conf/license/license-close.inc
COMPATIBLE_MACHINE = "^wetek-gxbb$"
PACKAGE_ARCH = "${MACHINE_ARCH}"

# github.com/LibreELEC/brcmfmac_sdio-firmware (packages/linux-firmware/brcmfmac_sdio-firmware)
SRC_URI = "git://github.com/LibreELEC/brcmfmac_sdio-firmware.git;protocol=https;branch=master"
SRCREV = "cd0502653db3739843b0a41a560b66dcf245567b"
PV = "0+git"
PR = "r1"
S = "${UNPACKDIR}/${BB_GIT_DEFAULT_DESTSUFFIX}"

inherit allarch

# WeTek Play2: AP6330 (BCM4330)
WETEK_BRCM_FILES:wetekplay2 = "brcmfmac4330-sdio.wetek,play2.bin brcmfmac4330-sdio.wetek,play2.txt BCM4330B1.wetek,play2.hcd"
# WeTek Hub: BCM4339 (its Bluetooth part calls itself BCM4335C0) or
# BCM43455, by the build of the box
WETEK_BRCM_FILES:wetekhub = "brcmfmac4339-sdio.wetek,hub.bin brcmfmac4339-sdio.wetek,hub.txt BCM4335C0.hcd \
    brcmfmac43455-sdio.wetek,hub.bin brcmfmac43455-sdio.wetek,hub.txt BCM4345C0.hcd"

do_configure[noexec] = True
do_compile[noexec] = True

do_install() {
    install -d ${D}${nonarch_base_libdir}/firmware/brcm
    for f in ${WETEK_BRCM_FILES}; do
        install -m 0644 "${S}/$f" "${D}${nonarch_base_libdir}/firmware/brcm/$f"
    done
}

FILES:${PN} = "${nonarch_base_libdir}/firmware/brcm"

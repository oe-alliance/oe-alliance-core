SUMMARY = "Broadcom SDIO WLAN/BT firmware and board NVRAM for allwinnersd boxes"
DESCRIPTION = "brcmfmac firmware and NVRAM under the board names of the device trees \
(brcmfmac picks <chip>-sdio.<compatible>.* first) and the Bluetooth patch files, \
as LibreELEC ships them."
require conf/license/license-close.inc
COMPATIBLE_MACHINE = "^allwinnersd$"

# github.com/LibreELEC/brcmfmac_sdio-firmware (packages/linux-firmware/brcmfmac_sdio-firmware)
SRC_URI = "git://github.com/LibreELEC/brcmfmac_sdio-firmware.git;protocol=https;branch=master"
SRCREV = "cd0502653db3739843b0a41a560b66dcf245567b"
PV = "0+git"
S = "${UNPACKDIR}/${BB_GIT_DEFAULT_DESTSUFFIX}"

inherit allarch

# Maxytec Infinity Dark: BCM4339 on SDIO (02d0:4339), its Bluetooth on uart1. LibreELEC
# carries brcmfmac4339-sdio.bin/.txt of the AP6335 (WeTek Hub). Installed under the board
# names only, so linux-firmware-bcm4339 can still be installed beside it.
BRCM_BOARDS_4339 = "maxytec,infinity-dark"

do_configure[noexec] = "1"
do_compile[noexec] = "1"

do_install() {
    install -d ${D}${nonarch_base_libdir}/firmware/brcm
    cd ${D}${nonarch_base_libdir}/firmware/brcm
    first=
    for board in ${BRCM_BOARDS_4339}; do
        for ext in bin txt; do
            if [ -z "$first" ]; then
                install -m 0644 ${S}/brcmfmac4339-sdio.$ext brcmfmac4339-sdio.$board.$ext
            else
                ln -s brcmfmac4339-sdio.$first.$ext brcmfmac4339-sdio.$board.$ext
            fi
        done
        first=${first:-$board}
    done
    # btbcm names the patch after the controller: BCM4335C0 (AP6335) or BCM4339A0
    install -m 0644 ${S}/BCM4335C0.hcd BCM4335C0.hcd
    install -m 0644 ${S}/BCM4339A0.hcd BCM4339A0.hcd
}

FILES:${PN} = "${nonarch_base_libdir}/firmware/brcm"

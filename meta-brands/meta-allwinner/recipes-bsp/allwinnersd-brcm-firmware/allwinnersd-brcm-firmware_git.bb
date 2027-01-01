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
# r1: the BCM4334 (AP6334) of the Transpeed 8K618-T
PR = "r1"
S = "${UNPACKDIR}/${BB_GIT_DEFAULT_DESTSUFFIX}"

inherit allarch

# Maxytec Infinity Dark: BCM4339 on SDIO (02d0:4339), its Bluetooth on uart1. LibreELEC
# carries brcmfmac4339-sdio.bin/.txt of the AP6335 (WeTek Hub). Installed under the board
# names only, so linux-firmware-bcm4339 can still be installed beside it.
BRCM_BOARDS_4339 = "maxytec,infinity-dark"
# Transpeed 8K618-T: AP6334 (BCM4334, 02d0:4334), its Bluetooth on uart1.
BRCM_BOARDS_4334 = "transpeed,8k618-t"

do_configure[noexec] = True
do_compile[noexec] = True

do_install() {
    install -d ${D}${nonarch_base_libdir}/firmware/brcm
    cd ${D}${nonarch_base_libdir}/firmware/brcm
    for chip in 4339 4334; do
        case $chip in
            4339) boards="${BRCM_BOARDS_4339}" ;;
            4334) boards="${BRCM_BOARDS_4334}" ;;
        esac
        first=
        for board in $boards; do
            for ext in bin txt; do
                if [ -z "$first" ]; then
                    install -m 0644 ${S}/brcmfmac$chip-sdio.$ext brcmfmac$chip-sdio.$board.$ext
                else
                    ln -s brcmfmac$chip-sdio.$first.$ext brcmfmac$chip-sdio.$board.$ext
                fi
            done
            first=${first:-$board}
        done
    done
    # btbcm names the patch after the controller: BCM4335C0 (AP6335) or BCM4339A0
    install -m 0644 ${S}/BCM4335C0.hcd BCM4335C0.hcd
    install -m 0644 ${S}/BCM4339A0.hcd BCM4339A0.hcd
    install -m 0644 ${S}/BCM4334B0.hcd BCM4334B0.hcd
}

FILES:${PN} = "${nonarch_base_libdir}/firmware/brcm"

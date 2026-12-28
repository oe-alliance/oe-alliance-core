SUMMARY = "Broadcom SDIO WLAN/BT firmware and board NVRAM for GX boxes"
DESCRIPTION = "brcmfmac firmware and NVRAM under the board names of the device trees \
(brcmfmac picks <chip>-sdio.<compatible>.* first) and the Bluetooth patch file, \
as LibreELEC ships them."
require conf/license/license-close.inc
COMPATIBLE_MACHINE = "^amlgx$"

# github.com/LibreELEC/brcmfmac_sdio-firmware (packages/linux-firmware/brcmfmac_sdio-firmware)
SRC_URI = "git://github.com/LibreELEC/brcmfmac_sdio-firmware.git;protocol=https;branch=master"
SRCREV = "cd0502653db3739843b0a41a560b66dcf245567b"
PV = "0+git"
PR = "r4"
S = "${UNPACKDIR}/${BB_GIT_DEFAULT_DESTSUFFIX}"

inherit allarch

# Mecool KIII Pro (S912) and the KII Pro with Broadcom: BCM4335 on SDIO, its Bluetooth on
# uart_A. The NVRAM equals the one of the vendor Android of the KIII Pro
# (/system/etc/wifi/4335/nvram_bcm4335.txt) but for the country code.
# The Bluetooth of the KIII Pro reports BCM4335A0 (ROM 002.001.006): btbcm loads
# BCM4335A0.hcd, which LibreELEC added for the KII/KIII Pro (BCM4335B0 JF-LTE MurataXJ,
# build 0343). Without it the controller scans nothing and changes its address at every
# start. BCM4335C0.hcd (AP6335) stays for other modules.
# The KI Pro has an AP6255 (below). CoreELEC users found a board with a KM6335 as well.
BRCM_BOARDS = "videostrong,gxm-kiii-pro videostrong,gxl-kii-pro videostrong,gxl-ki-pro"
# The KII Pro with the S905 (GXBB) carries an AP6255: BCM43455 on SDIO, its Bluetooth
# (BCM4345C0) on uart_A. LibreELEC added brcmfmac43455-sdio.bin/.txt as the AP6255 firmware.
# Installed under the board names only, so linux-firmware-bcm43455 (own brcmfmac43455-sdio.*)
# can still be installed beside it.
# The same module on the Mecool KI Pro (S905D).
BRCM_BOARDS_43455 = "videostrong,kii-pro videostrong,gxl-ki-pro"
# GTMedia GTS and beoutQ B9S2X (S905D): AP6212, BCM43430 on SDIO (02d0:a9a6), its Bluetooth
# on uart_A. LibreELEC's brcmfmac43430-sdio.bin/.txt (AP6212, ccode ALL) and BCM43438A1.hcd,
# which btbcm asks for as BCM43430A1 (001.002.009). Under the board names only, as the 43455.
BRCM_BOARDS_43430 = "gtmedia,gts beoutq,b9s2x"

do_configure[noexec] = "1"
do_compile[noexec] = "1"

do_install() {
    install -d ${D}${nonarch_base_libdir}/firmware/brcm
    cd ${D}${nonarch_base_libdir}/firmware/brcm
    first=
    for board in ${BRCM_BOARDS}; do
        for ext in bin txt; do
            if [ -z "$first" ]; then
                install -m 0644 ${S}/brcmfmac4335-sdio.$ext brcmfmac4335-sdio.$board.$ext
            else
                ln -s brcmfmac4335-sdio.$first.$ext brcmfmac4335-sdio.$board.$ext
            fi
        done
        first=${first:-$board}
    done
    first=
    for board in ${BRCM_BOARDS_43455}; do
        for ext in bin txt; do
            if [ -z "$first" ]; then
                install -m 0644 ${S}/brcmfmac43455-sdio.$ext brcmfmac43455-sdio.$board.$ext
            else
                ln -s brcmfmac43455-sdio.$first.$ext brcmfmac43455-sdio.$board.$ext
            fi
        done
        first=${first:-$board}
    done
    first=
    for board in ${BRCM_BOARDS_43430}; do
        for ext in bin txt; do
            if [ -z "$first" ]; then
                install -m 0644 ${S}/brcmfmac43430-sdio.$ext brcmfmac43430-sdio.$board.$ext
            else
                ln -s brcmfmac43430-sdio.$first.$ext brcmfmac43430-sdio.$board.$ext
            fi
        done
        if [ -z "$first" ]; then
            install -m 0644 ${S}/BCM43438A1.hcd BCM43430A1.$board.hcd
        else
            ln -s BCM43430A1.$first.hcd BCM43430A1.$board.hcd
        fi
        first=${first:-$board}
    done
    install -m 0644 ${S}/BCM4335A0.hcd BCM4335A0.hcd
    install -m 0644 ${S}/BCM4335C0.hcd BCM4335C0.hcd
    install -m 0644 ${S}/BCM4345C0.hcd BCM4345C0.hcd
}

FILES:${PN} = "${nonarch_base_libdir}/firmware/brcm"

SUMMARY = "WLAN and Bluetooth of the Broadcom BCM43455 (AP6255) in amlx3sd boxes"
DESCRIPTION = "The DreamTV Mini UltraHD and the Mecool KM9 Pro (S905X2) carry a BCM43455 (AP6255): WLAN on SDIO for \
brcmfmac with the linux-firmware BCM43455 firmware, Bluetooth on uart_A (ttyS1). \
brcmfmac looks for the nvram by the board compatible first; the AW-CM256SM nvram of \
linux-firmware has the same values as the nvram_ap6255.txt of the Android vendor \
partition. The Bluetooth patch file comes from LibreELEC; an init script attaches \
the UART with hciattach, which loads it."
require conf/license/license-close.inc
COMPATIBLE_MACHINE = "^amlx3sd$"
PACKAGE_ARCH = "${MACHINE_ARCH}"

# github.com/LibreELEC/brcmfmac_sdio-firmware, as wetek-brcmfmac-firmware
SRC_URI = "git://github.com/LibreELEC/brcmfmac_sdio-firmware.git;protocol=https;branch=master \
           file://amlx3sd-bcm43455-bt.sh"
SRCREV = "cd0502653db3739843b0a41a560b66dcf245567b"
PV = "1.0+git"
S = "${UNPACKDIR}/${BB_GIT_DEFAULT_DESTSUFFIX}"

inherit update-rc.d

INITSCRIPT_NAME = "amlx3sd-bcm43455-bt"
INITSCRIPT_PARAMS = "start 40 S ."

do_configure[noexec] = True
do_compile[noexec] = True

do_install() {
    install -d ${D}${nonarch_base_libdir}/firmware/brcm
    ln -s brcmfmac43455-sdio.AW-CM256SM.txt \
        "${D}${nonarch_base_libdir}/firmware/brcm/brcmfmac43455-sdio.dreamtv,mini-ultrahd.txt"
    ln -s brcmfmac43455-sdio.AW-CM256SM.txt \
        "${D}${nonarch_base_libdir}/firmware/brcm/brcmfmac43455-sdio.mecool,km9pro.txt"
    install -m 0644 ${S}/BCM4345C0.hcd ${D}${nonarch_base_libdir}/firmware/brcm/
    install -Dm 0755 ${UNPACKDIR}/amlx3sd-bcm43455-bt.sh ${D}${INIT_D_DIR}/amlx3sd-bcm43455-bt
}

FILES:${PN} = "${nonarch_base_libdir}/firmware/brcm ${INIT_D_DIR}"
RDEPENDS:${PN} = "kernel-module-brcmfmac linux-firmware-bcm43455 bluez5"

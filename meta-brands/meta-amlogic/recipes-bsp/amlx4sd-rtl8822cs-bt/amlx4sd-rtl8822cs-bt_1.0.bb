SUMMARY = "Bluetooth of the Realtek RTL8822CS in amlx4sd and amlx3sd boxes"
DESCRIPTION = "The Octagon Spirit Pro Max and the Nokia 8000 carry a Realtek RTL8822CS: WLAN on SDIO \
(kernel-module-88x2cs), Bluetooth on a UART with RTS/CTS. Realtek's rtk_hciattach \
loads the patch firmware over H5 and attaches hci0. The firmware and its UART \
config come from linux-firmware (rtl_bt/rtl8822cs_*.bin)."
HOMEPAGE = "https://www.realtek.com/"
LICENSE = "GPL-2.0-only AND LicenseRef-Firmware-rtlwifi-firmware"
LIC_FILES_CHKSUM = "file://git/Makefile;md5=0720b2634084c3a0d91fade1c57b31df \
                    file://LICENSES/LICENCE.rtlwifi_firmware.txt;md5=00d06cfd3eddd5a2698948ead2ad54a5"
NO_GENERIC_LICENSE[Firmware-rtlwifi-firmware] = "LICENSES/LICENCE.rtlwifi_firmware.txt"
COMPATIBLE_MACHINE = "^(amlx3sd|amlx4sd)$"
PACKAGE_ARCH = "${MACHINE_ARCH}"

# rtk_hciattach as in meta-edision (rtk-hciattach_20200602); it knows the RTL8822CS.
SRCREV = "6a68bd988096b6fc801cda9a2fed1e86164d0c1c"
# The linux-firmware release of openembedded-core, unpacked here only in part.
LINUX_FIRMWARE_PV = "20261019"
PR = "r2"
SRC_URI = "git://github.com/edision-open/LINUX_BT_DRIVER_RTL8723D.git;branch=master;protocol=https;destsuffix=git \
           ${KERNELORG_MIRROR}/linux/kernel/firmware/linux-firmware-${LINUX_FIRMWARE_PV}.tar.xz;unpack=0;name=firmware \
           file://amlx4sd-rtl8822cs-bt"
SRC_URI[firmware.sha256sum] = "a10d1ab5baf2c74ba92e8c7cf313e691696c26bddfa6df00db795e48d70cd4ca"
S = "${UNPACKDIR}"

inherit update-rc.d
INITSCRIPT_NAME = "amlx4sd-rtl8822cs-bt"
INITSCRIPT_PARAMS = "start 18 2 3 4 5 . stop 82 0 1 6 ."

do_unpack[depends] += "xz-native:do_populate_sysroot"
do_unpack[postfuncs] += "amlx4sd_rtl8822cs_bt_unpack_firmware"
amlx4sd_rtl8822cs_bt_unpack_firmware() {
    tar -xJf ${UNPACKDIR}/linux-firmware-${LINUX_FIRMWARE_PV}.tar.xz -C ${S} --strip-components=1 \
        linux-firmware-${LINUX_FIRMWARE_PV}/rtl_bt/rtl8822cs_fw.bin \
        linux-firmware-${LINUX_FIRMWARE_PV}/rtl_bt/rtl8822cs_config.bin \
        linux-firmware-${LINUX_FIRMWARE_PV}/LICENSES/LICENCE.rtlwifi_firmware.txt
    rm ${UNPACKDIR}/linux-firmware-${LINUX_FIRMWARE_PV}.tar.xz
}

do_configure[noexec] = "1"

do_compile() {
    ${CC} ${CFLAGS} ${LDFLAGS} -o ${B}/rtk_hciattach ${S}/git/uart/rtk_hciattach/*.c
}

do_install() {
    install -Dm0755 ${B}/rtk_hciattach ${D}${bindir}/rtk_hciattach
    # rtk_hciattach reads rtlbt/<chip>_fw and rtlbt/<chip>_config.
    install -Dm0644 ${S}/rtl_bt/rtl8822cs_fw.bin ${D}${nonarch_base_libdir}/firmware/rtlbt/rtl8822cs_fw
    install -Dm0644 ${S}/rtl_bt/rtl8822cs_config.bin ${D}${nonarch_base_libdir}/firmware/rtlbt/rtl8822cs_config
    install -Dm0755 ${UNPACKDIR}/amlx4sd-rtl8822cs-bt ${D}${sysconfdir}/init.d/amlx4sd-rtl8822cs-bt
}

FILES:${PN} += "${nonarch_base_libdir}/firmware/rtlbt"
RDEPENDS:${PN} = "bluez5 kernel-module-hci-uart"

SUMMARY = "Bluetooth of the MediaTek MT7668 in amlx3sd boxes"
DESCRIPTION = "The Mecool KM1 carries a MediaTek MT7668 WLAN/Bluetooth module \
on SDIO. A udev rule powers the module up, btmtksdio then binds to its \
Bluetooth function and loads mediatek/mt7668pr2h.bin. Only this firmware is \
taken from linux-firmware: its mediatek package has 70 MiB."
LICENSE = "MIT AND LicenseRef-Firmware-mediatek"
LIC_FILES_CHKSUM = "file://${COMMON_LICENSE_DIR}/MIT;md5=0835ade698e0bcf8506ecda2f7b4f302 \
                    file://LICENSES/LICENCE.mediatek;md5=7c1976b63217d76ce47d0a11d8a79cf2"
NO_GENERIC_LICENSE[Firmware-mediatek] = "LICENSES/LICENCE.mediatek"
COMPATIBLE_MACHINE = "^amlsd$"
PACKAGE_ARCH = "${MACHINE_ARCH}"

# The linux-firmware release of openembedded-core, unpacked here only in part.
LINUX_FIRMWARE_PV = "20261019"
SRC_URI = "${KERNELORG_MIRROR}/linux/kernel/firmware/linux-firmware-${LINUX_FIRMWARE_PV}.tar.xz;unpack=0;name=firmware \
           file://82-amlx3sd-bluetooth.rules"
SRC_URI[firmware.sha256sum] = "a10d1ab5baf2c74ba92e8c7cf313e691696c26bddfa6df00db795e48d70cd4ca"
S = "${UNPACKDIR}"

do_unpack[depends] += "xz-native:do_populate_sysroot"
do_unpack[postfuncs] += "amlx3sd_bluetooth_unpack_firmware"
amlx3sd_bluetooth_unpack_firmware() {
    tar -xJf ${UNPACKDIR}/linux-firmware-${LINUX_FIRMWARE_PV}.tar.xz -C ${S} --strip-components=1 \
        linux-firmware-${LINUX_FIRMWARE_PV}/mediatek/mt7668pr2h.bin \
        linux-firmware-${LINUX_FIRMWARE_PV}/LICENSES/LICENCE.mediatek
    rm ${UNPACKDIR}/linux-firmware-${LINUX_FIRMWARE_PV}.tar.xz
}

do_configure[noexec] = True
do_compile[noexec] = True

do_install() {
    install -Dm0644 ${S}/mediatek/mt7668pr2h.bin ${D}${nonarch_base_libdir}/firmware/mediatek/mt7668pr2h.bin
    install -Dm0644 ${S}/82-amlx3sd-bluetooth.rules ${D}${sysconfdir}/udev/rules.d/82-amlx3sd-bluetooth.rules
}

FILES:${PN} = "${nonarch_base_libdir}/firmware/mediatek/mt7668pr2h.bin \
               ${sysconfdir}/udev/rules.d/82-amlx3sd-bluetooth.rules"
RDEPENDS:${PN} = "kernel-module-btmtksdio"

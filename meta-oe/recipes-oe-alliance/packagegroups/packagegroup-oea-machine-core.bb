SUMMARY = "OE-Alliance Machine Core - platform-specific packages"
LICENSE = "MIT"
LIC_FILES_CHKSUM = "file://${COMMON_LICENSE_DIR}/MIT;md5=0835ade698e0bcf8506ecda2f7b4f302 \
                    file://${COREBASE}/meta/COPYING.MIT;md5=3da9cfbcb788c80a0384361b4de20420"

PACKAGE_ARCH = "${MACHINE_ARCH}"
PR:openatv = "r1"

inherit packagegroup

ALLOW_EMPTY:${PN} = "1"

MACHINE_BLUETOOTH_PLUGIN = "${@bb.utils.contains('MACHINE_FEATURES', 'gbbluetooth', 'enigma2-plugin-systemplugins-bluetoothsetup', '', d)}"

RDEPENDS:${PN} = "\
    ${@bb.utils.contains("MACHINE_FEATURES", "wol", "vuplus-coldboot vuplus-ethwol", "", d)} \
    ${@bb.utils.contains("MACHINE_FEATURES", "wowl", "vuplus-wowl", "", d)} \
    ${@bb.utils.contains("MACHINE_FEATURES", "iniwol", "ini-coldboot ini-ethwol", "", d)} \
    ${@bb.utils.contains("MACHINE_FEATURES", "gbwol", "gigablue-ethwol", "", d)} \
    ${@bb.utils.contains("MACHINE_FEATURES", "gbsoftwol", "gigablue-ethsoftwol", "", d)} \
    ${@bb.utils.contains("MACHINE_FEATURES", "recovery", "recovery", "", d)} \
    ${@bb.utils.contains("MACHINE_FEATURES", "kexecmb", "kexec-multiboot", "", d)} \
    ${@bb.utils.contains("MACHINE_FEATURES", "chkrootmb", "multiboot-selector", "", d)} \
    ${@bb.utils.contains("MACHINE_FEATURES", "libpassthrough", "libpassthrough libdlsym", "", d)} \
    ${@bb.utils.contains("MACHINE_FEATURES", "boxmodel", "boxmodel", "", d)} \
    ${@bb.utils.contains("DISTRO_NAME", "openatv", "", "${MACHINE_BLUETOOTH_PLUGIN}", d)} \
    "

RRECOMMENDS:${PN}:openatv = "${MACHINE_BLUETOOTH_PLUGIN}"

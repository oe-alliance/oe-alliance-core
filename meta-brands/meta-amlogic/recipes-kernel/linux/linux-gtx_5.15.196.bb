SUMMARY = "Amlogic SM1 kernel for the GTMedia Combo receivers"
LICENSE = "GPL-2.0-only"
LIC_FILES_CHKSUM = "file://COPYING;md5=6bc538ed5bd9a7fc9398086aedcd7e46"

inherit gitpkgv kernel kernel-fixups

COMPATIBLE_MACHINE = "^gtmedia-combo$"

GTMEDIA_KERNEL_BRANCH ?= "${PV}"
SRC_URI = "git://github.com/oe-alliance-kernels/linux-amlogic.git;protocol=https;branch=${GTMEDIA_KERNEL_BRANCH}"
SRCREV = "${AUTOREV}"
PKGV = "${PV}+git${GITPKGV}"
PR = "r1"
PR:gtcombo = "r2"
S = "${UNPACKDIR}/${BB_GIT_DEFAULT_DESTSUFFIX}"

# Generic S905X3 SD image: KM1 and CoreELEC SM1 board files plus board detection.
FILESEXTRAPATHS:prepend := "${THISDIR}/linux-gtx:"
SRC_URI:append:amlx3sd = " file://0001-amlx3sd-boards.patch \
    file://0002-media-dvbsky-give-the-bulk-stream-more-room.patch \
    file://0003-media-meson-ir-take-the-interval-from-the-decoder.patch \
    file://0004-media-video_sink-stop-the-keeper-free-recursion.patch \
    file://0005-bluetooth-btmtksdio-bring-up-the-mt7668.patch \
    file://0006-tee-optee-disable-the-logger-only-when-it-was-enabled.patch \
    file://0007-amlx3sd-octagon-spirit-board.patch"

DEPENDS += "flex-native openssl-native"

# OE installs DTBs from arch/arm64/boot/dts. Keep the vendor header search path.
EXTRA_OEMAKE += "dtstree=arch/arm64/boot/dts"

do_configure:prepend() {
    install -m 0644 ${S}/arch/arm64/configs/gtxcombo_defconfig ${B}/.config
    ${S}/scripts/config --file ${B}/.config --set-str MODPROBE_PATH "${base_sbindir}/modprobe"
    ${S}/scripts/config --file ${B}/.config --keep-case --module MT76x0U
}

# amlx3sd: Bluetooth of the MediaTek MT7668 on SDIO (Mecool KM1), see amlx3sd-bluetooth.
do_configure:append:amlx3sd() {
    ${S}/scripts/config --file ${B}/.config --module BT_MTKSDIO
    ${KERNEL_CONFIG_COMMAND}
}

SUMMARY = "Amlogic SM1 kernel for the GTMedia Combo receivers"
LICENSE = "GPL-2.0-only"
LIC_FILES_CHKSUM = "file://COPYING;md5=6bc538ed5bd9a7fc9398086aedcd7e46"

inherit gitpkgv kernel kernel-fixups

COMPATIBLE_MACHINE = "^gtmedia-combo$"

GTMEDIA_KERNEL_BRANCH ?= "${PV}"
SRC_URI = "git://github.com/oe-alliance-kernels/linux-amlogic.git;protocol=https;branch=${GTMEDIA_KERNEL_BRANCH}"
SRCREV = "${AUTOREV}"
PKGV = "${PV}+git${GITPKGV}"
# r5 (gtcombo r7, gtxcombo r6): an update puts the kernel into the shared boot image
# r6 (gtcombo r8, gtxcombo r7): an old wake-up time is cleared at power-off (0029)
# r7 (gtcombo r9, gtxcombo r8): PiP no longer stops for good (0032)
PR = "r17"
PR:gtcombo = "r10"
PR:gtxcombo = "r9"
S = "${UNPACKDIR}/${BB_GIT_DEFAULT_DESTSUFFIX}"

FILESEXTRAPATHS:prepend := "${THISDIR}/linux-gtx:"

# IR remote control, all boxes: measure the edges in the decoder instead of the
# interrupt handler and accept NEC frames with shortened or split pulses.
SRC_URI += "file://0003-media-meson-ir-take-the-interval-from-the-decoder.patch \
    file://0024-media-ir-nec-decoder-read-disturbed-frames.patch"

# All boxes: DVBSky USB tuners (the T680CI of the GTX Combo) get more room for the
# bulk stream, and closing PiP no longer recurses in the video keeper until the stack
# overflows (found on amlx3sd, the same code on GT Combo and GTX Combo).
SRC_URI += "file://0002-media-dvbsky-give-the-bulk-stream-more-room.patch \
    file://0004-media-video_sink-stop-the-keeper-free-recursion.patch"

# All boxes: the Geniatech HD Star v3.0 (SU3000 USB) with an M88DS3103B
SRC_URI += "file://0026-media-dw2102-SU3000-with-an-M88DS3103B-Geniatech-HD-Star-v3.0.patch"

# All boxes: the lock of a slow frontend (m88ds3103: DVBSky S960CI, HD Star) is reported
# when it comes instead of after its min_delay of 3 s, zaps about 2 s faster
SRC_URI += "file://0028-media-dvb_frontend-report-the-lock-of-a-slow-frontend-when-it-comes.patch"

# All boxes: without a timer the firmware got the wake-up time of the last one again
SRC_URI += "file://0029-rtc-meson-vrtc-clear-an-old-alarm-at-power-off.patch"

# All boxes: the PiP stopped for good when its queue overflowed (by FARES3NZI, X5M image)
SRC_URI += "file://0032-media-videosync-keep-within-the-queue.patch"

# All boxes: SDR channels in BT.2020 went to the TV as HLG, too dark and red (found on a STARNET Twin 4000)
SRC_URI += "file://0042-media-amdolby_vision-do-not-take-BT.2020-SDR-for-HLG.patch"

# Generic SD images (amlx3sd S905X3, amlx4sd S905X4): board files of the boxes and of
# CoreELEC (SM1, SC2) plus board detection.
SRC_URI:append:amlsd = " file://0001-amlx3sd-boards.patch \
    file://0005-bluetooth-btmtksdio-bring-up-the-mt7668.patch \
    file://0006-tee-optee-disable-the-logger-only-when-it-was-enabled.patch \
    file://0007-amlx3sd-octagon-spirit-board.patch \
    file://0008-amlx4sd-boards.patch \
    file://0009-amlx4sd-octagon-spirit-pro-max-board.patch \
    file://0010-media-dvbdev-keep-adapter-0-for-the-sc2-demux.patch \
    file://0011-media-tsync-take-the-stream-input-pcr-on-sc2.patch \
    file://0012-amlx4sd-s905y4-boards.patch \
    file://0013-amlx4sd-dreambox-play-ultrahd-board.patch \
    file://0014-amlx4sd-octagon-spirit-white-board.patch \
    file://0015-amlx3sd-s905x2-boards-dreamtv-mini-ultrahd.patch \
    file://0016-mmc-meson-g12a-acknowledge-an-interrupt-without-request.patch \
    file://0017-mmc-meson-g12a-keep-the-tuned-delays-across-time-sharing.patch \
    file://0018-mmc-meson-g12a-use-the-bounce-buffer-for-sdio-data.patch \
    file://0019-media-tsync-start-the-live-tv-clock-after-a-media-player.patch \
    file://0020-media-hdmitx21-add-the-audio-source-selection.patch \
    file://0021-media-sc2-demux-take-the-data-written-to-the-dvr-device.patch \
    file://0022-amlx4sd-s905y5-boards-hs86-pro-16.patch \
    file://0023-amlx4sd-s7d-boards-x88-pro-x5m.patch \
    file://0025-amlx3sd-beacon-uca-bi60r-board.patch \
    file://0027-amlx3sd-mutant-inferno-se-board.patch"

# Found by FARES3NZI on the S905X5M (X5M image). SC2 demux: a stream or recording of the
# channel on TV, files on every demux. HDMI: Enigma2 sees the real state of the output,
# and a colour the mode cannot have is replaced. S7D: size of a 2160p channel in the PiP.
SRC_URI:append:amlsd = " file://0030-media-sc2-demux-share-a-pid-between-the-feeds.patch \
    file://0031-media-sc2-demux-play-files-on-every-demux.patch \
    file://0033-media-hdmitx21-tell-the-state-of-the-phy.patch \
    file://0034-drm-meson-hdmi-a-colour-that-fits-the-mode.patch \
    file://0035-media-video_sink-size-of-a-2160p-second-picture-on-s7d.patch \
    file://0036-amlx4sd-mecool-kt1-boards.patch \
    file://0037-amlx3sd-odroid-n2-boards.patch \
    file://0038-amlx3sd-beelink-gt-king-boards.patch \
    file://0039-platform-gtx-stb-info-name-the-chip-of-the-box.patch \
    file://0040-rtc-pcf8563-tell-Enigma2-that-the-alarm-switched-the-box-on.patch \
    file://0041-amlx3sd-starsat-sr-x77-board.patch \
    file://0043-amlx4sd-odroid-c5-board.patch \
    file://0044-media-cec-S7-and-S7D-in-the-standard-driver.patch \
    file://0045-amlx4sd-s905x5m-gx1137-tuner-board.patch \
    file://0046-media-sc2-demux-start-on-the-tuner.patch \
    file://0047-arm64-dts-amlx4sd-eight-demuxes-on-the-boards-with-a-tuner.patch \
    file://0048-media-sc2-demux-CA_SET_PID-and-CA_SET_DESCR.patch"

DEPENDS += "flex-native openssl-native"

# OE installs DTBs from arch/arm64/boot/dts. Keep the vendor header search path.
EXTRA_OEMAKE += "dtstree=arch/arm64/boot/dts"

do_configure:prepend() {
    install -m 0644 ${S}/arch/arm64/configs/gtxcombo_defconfig ${B}/.config
    ${S}/scripts/config --file ${B}/.config --set-str MODPROBE_PATH "${base_sbindir}/modprobe"
    ${S}/scripts/config --file ${B}/.config --keep-case --module MT76x0U
}

# amlx3sd: Bluetooth of the MediaTek MT7668 on SDIO (Mecool KM1), see amlx3sd-bluetooth.
# Broadcom SDIO WLAN (BCM43455 of the DreamTV Mini UltraHD, S905X2).
do_configure:append:amlsd() {
    ${S}/scripts/config --file ${B}/.config --module BT_MTKSDIO
    ${S}/scripts/config --file ${B}/.config --module BRCMFMAC --enable BRCMFMAC_SDIO
    # Enigma2 starts wpa_supplicant with -D wext: the cfg80211 compatibility layer.
    ${S}/scripts/config --file ${B}/.config --enable CFG80211_WEXT
    # Clock with a battery on the ODROID-N2: built in, for the time before the first log line.
    ${S}/scripts/config --file ${B}/.config --enable RTC_DRV_PCF8563
    # Key table of the descrambler in the SC2 demux (0048): softcam on an internal tuner.
    ${S}/scripts/config --file ${B}/.config --enable AMLOGIC_SECKEY --enable AMLOGIC_SECKEY_KT
    ${KERNEL_CONFIG_COMMAND}
}

# GT Combo and GTX Combo: the kernel goes into the raw boot image of all slots.
pkg_postinst:${KERNEL_PACKAGE_NAME}-image:gtmedia-combo () {
[ -n "$D" ] || [ ! -x ${sbindir}/flash-kernel ] || ${sbindir}/flash-kernel /${KERNEL_IMAGEDEST}/${KERNEL_IMAGETYPE}-${KERNEL_VERSION}
}

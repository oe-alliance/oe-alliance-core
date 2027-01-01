SUMMARY = "Mainline Linux with the LibreELEC Allwinner patches for the generic Allwinner SD image"
DESCRIPTION = "Linux ${PV} with the patch series LibreELEC uses for Allwinner \
(default and projects/Allwinner, LibreELEC.tv ${LIBREELEC_REV}): sun4i-drm with \
HDMI 2.0, Cedrus, the AC200 EPHY of the H6 and H616 boards. The patch \
directories 0-default and 2-allwinner are synced by scripts/sync-libreelec.sh, \
3-allwinnersd holds the device trees of the boxes and the Enigma2 drivers \
(OSD, DVB video and audio decoders)."
LICENSE = "GPL-2.0-only"
LIC_FILES_CHKSUM = "file://COPYING;md5=6bc538ed5bd9a7fc9398086aedcd7e46"

inherit kernel kernel-fixups

COMPATIBLE_MACHINE = "^allwinnersd$"

SRC_URI = "${KERNELORG_MIRROR}/linux/kernel/v7.x/linux-${PV}.tar.xz \
    file://libreelec-allwinner.config \
    file://allwinnersd.cfg \
    "
SRC_URI[sha256sum] = "b11b6df8295e8e991ff040b71aaa4994a8b55caa23b6b092907f195b5840fd1f"

# LibreELEC patches (scripts/sync-libreelec.sh), then the boards of this image
require linux-allwinner-patches.inc
SRC_URI += " \
    file://patches/3-allwinnersd/0001-arm64-dts-allwinner-h6-add-the-Maxytec-Infinity-Dark.patch \
    file://patches/3-allwinnersd/0002-drm-sun4i-add-an-fbdev-OSD-and-output-control-for-Enigma2.patch \
    file://patches/3-allwinnersd/0003-media-dvb-core-decoders-outside-the-demux-and-a-system-time-clock.patch \
    file://patches/3-allwinnersd/0004-drm-sun4i-let-an-in-kernel-video-source-drive-a-VI-layer-of-the-mixer.patch \
    file://patches/3-allwinnersd/0005-drm-sun4i-add-the-dreamvideo-DVB-video-decoder-device.patch \
    file://patches/3-allwinnersd/0006-ASoC-sunxi-pace-the-I2S-playback-by-the-DVB-system-time-clock.patch \
    file://patches/3-allwinnersd/0007-ASoC-sunxi-add-the-dreamaudio-DVB-audio-decoder-device.patch \
    file://patches/3-allwinnersd/0008-media-verisilicon-sunxi-the-clock-of-the-G2-core-as-a-module-parameter.patch \
    file://patches/3-allwinnersd/0009-media-cedrus-no-P010-output-on-the-H6.patch \
    file://patches/3-allwinnersd/0010-media-dvb-core-list-the-frontends-in-proc-bus-nim_sockets.patch \
    file://patches/3-allwinnersd/0011-media-sunxi-add-a-demux-in-software-with-vtuner-and-CA-devices-for-Enigma2.patch \
    file://patches/3-allwinnersd/0012-media-dvb-usb-v2-dvbsky-queue-more-and-larger-bulk-buffers.patch \
    file://patches/3-allwinnersd/0013-media-dvb-core-dmxdev-let-DVR-writes-wait-for-a-paused-decoder.patch \
    file://patches/3-allwinnersd/0014-drm-sun4i-e2osd-switch-the-HDMI-output-off-in-Enigma2-standby.patch \
    file://patches/3-allwinnersd/0015-Bluetooth-hci_bcm-wait-for-the-controller-after-the-baud-rate-change.patch \
    file://patches/3-allwinnersd/0016-ASoC-sun4i-i2s-mark-the-IEC958-block-start-on-both-subframes.patch \
    file://patches/3-allwinnersd/0017-ASoC-sun4i-i2s-translate-IEC958-subframes-where-the-sync-PCM-keeps-them.patch \
    file://patches/3-allwinnersd/0018-media-cedrus-add-an-H.264-encoder-for-the-H6.patch \
    file://patches/3-allwinnersd/0019-media-cedrus-let-the-H6-encoder-scale-the-picture.patch \
    file://patches/3-allwinnersd/0020-media-cedrus-emulation-prevention-bytes-in-the-headers-of-the-encoder.patch \
    file://patches/3-allwinnersd/0021-media-cedrus-let-the-H6-encoder-take-sources-up-to-4096x2304.patch \
    file://patches/3-allwinnersd/0045-ASoC-sunxi-avsync-set-the-clock-with-33-bits.patch \
    file://patches/3-allwinnersd/0049-drm-bridge-dw-hdmi-free-a-DDC-bus-the-display-holds.patch \
    file://patches/3-allwinnersd/0050-drm-sun4i-e2osd-set-the-output-up-again-for-a-TV-recognised-later.patch \
    "
# The H6 boxes (machine allwinnerh6): crust waits for the remote and the RTC alarm
# behind PSCI. The AXP805 can not be switched off by Linux today (its regmap does not
# list the power off register), 0040 keeps it that way if a later kernel lists it.
# r1: power off through PSCI before the AXP805 (0040)
SRC_URI:append:allwinnerh6 = " \
    file://patches/3-allwinnersd/0040-mfd-axp20x-power-off-after-the-firmware.patch \
    file://patches/3-allwinnersd/0046-arm64-dts-allwinner-h6-add-the-T95-Max.patch \
    "
# r2: the clock with 33 bits (0045)
# r3: the T95 Max (0046)
# r4: sound also when the TV was off or not readable at the start (0049, 0050)
# r5: the T95 Max finds its WLAN (0046)
PR:allwinnerh6 = "r5"

# The H616 boxes (machine allwinnerh616)
SRC_URI:append:allwinnerh616 = " \
    file://patches/3-allwinnersd/0022-arm64-dts-allwinner-h616-add-the-Mutant-XtreamZ.patch \
    file://patches/3-allwinnersd/0023-drm-sun4i-let-the-in-kernel-video-drive-a-VI-layer-of-the-DE33-mixer.patch \
    file://patches/3-allwinnersd/0024-Bluetooth-hci_ldisc-no-park-link-state-for-the-Unisoc-UWE5622.patch \
    file://patches/3-allwinnersd/0025-media-cedrus-no-stall-on-missing-HEVC-references-and-a-hung-bit-reader.patch \
    file://patches/3-allwinnersd/0026-media-cedrus-10-bit-pictures-as-NV12-unless-p010-is-set.patch \
    file://patches/3-allwinnersd/0027-media-cedrus-fill-every-HEVC-frame-info-entry-engine-clock-for-tests.patch \
    file://patches/3-allwinnersd/0029-iommu-sun50i-let-the-masters-a-board-names-bypass-the-translation.patch \
    file://patches/3-allwinnersd/0030-arm64-dts-allwinner-xtreamz-the-video-engine-past-the-IOMMU.patch \
    file://patches/3-allwinnersd/0031-drm-sun4i-show-AFBC-pictures-of-Cedrus-on-the-in-kernel-video-layer.patch \
    file://patches/3-allwinnersd/0032-media-cedrus-AFBC-can-be-switched-off.patch \
    file://patches/3-allwinnersd/0033-media-cedrus-drm-sun4i-screenshots-of-AFBC-pictures.patch \
    file://patches/3-allwinnersd/0034-drm-sun4i-HLG-and-HDR10-signalling-for-the-Enigma2-output.patch \
    file://patches/3-allwinnersd/0035-drm-sun4i-a-black-picture-while-the-video-has-none.patch \
    file://patches/3-allwinnersd/0036-drm-sun4i-a-picture-goes-back-once-the-display-no-longer-reads-it.patch \
    file://patches/3-allwinnersd/0037-drm-bridge-dw-hdmi-set-the-sink-up-again-when-it-lost-the-scrambling.patch \
    file://patches/3-allwinnersd/0038-media-dvb_frontend-report-the-lock-of-a-slow-frontend-when-it-comes.patch \
    file://patches/3-allwinnersd/0039-drm-sun4i-dreamvideo-the-transfer-the-media-player-knows.patch \
    file://patches/3-allwinnersd/0040-mfd-axp20x-power-off-after-the-firmware.patch \
    file://patches/3-allwinnersd/0041-media-cedrus-the-H.264-encoder-on-the-H616.patch \
    file://patches/3-allwinnersd/0042-arm64-dts-allwinner-xtreamz-the-deinterlacer-past-the-IOMMU.patch \
    file://patches/3-allwinnersd/0043-arm64-dts-allwinner-h616-add-the-Axas-A1-HD-4K.patch \
    file://patches/3-allwinnersd/0044-ASoC-sun50i-h616-ahub-mark-the-IEC958-block-start-on.patch \
    file://patches/3-allwinnersd/0047-arm64-dts-allwinner-h313-add-the-X96Q-and-X96Q-Pro.patch \
    file://patches/3-allwinnersd/0048-arm64-dts-allwinner-h618-Transpeed-8K618-T-for-Enigma2.patch \
    "
# r1: the Cedrus fixes for UHD (0025-0027), so the boxes update the kernel from the feed
# r2: the video engine past the IOMMU (0029, 0030)
# r3: AFBC pictures on the video layer (0031, 0032)
# r4: screenshots of AFBC pictures (0033)
# r5, r6: test builds (a fill colour that did not help; HLG)
# r7: HLG and HDR10 signalling, the YCbCr matrix of the pictures (0034);
#     a black picture instead of the bare OSD while zapping (0035)
# r8: no IOMMU faults at zaps (0036), the picture back when the TV lost
#     the scrambling (0037), zaps 3 s faster with the DVBSky S960CI (0038)
# r9: the transfer the media player knows from the container, for VP9 in
#     HDR10 and HLG (0039)
# r10: the SCDC check of 0037 on system_dfl_wq (system_wq is deprecated)
# r11: 0037 also when the bridge came up without the EDID of a TV waking up
# r12: power off through PSCI before the AXP313A, so BL31 can wait for the remote and
#      the RTC alarm (0040)
# r13: without the measurement patch 0028
# r14: the H.264 encoder for transcoding (0041), the deinterlacer of the XtreamZ past the
#      IOMMU for it (0042)
# r15: the Axas A1 HD 4K (0043)
# r16: AC-3 and DTS passed through on HDMI (0044)
# r17: the clock with 33 bits (0045)
# r18: the X96Q with LPDDR3 (0047)
# r19: the X96Q without a display, the X96Q Pro on its own (0047)
# r20: the Transpeed 8K618-T (0048)
# r21: sound also when the TV was off or not readable at the start (0049, 0050)
PR:allwinnerh616 = "r21"

# The A523 boxes (machine allwinnera523): the display, video and audio patches of the H616
# boxes, then 4-a523: what MiniMyth2 has for the A523 on top of the mainline kernel, and the
# rest for Enigma2 from 0029 on (display scaling, power off, the X96Q Pro+).
SRC_URI:append:allwinnera523 = " \
    file://allwinnera523.cfg \
    file://patches/3-allwinnersd/0023-drm-sun4i-let-the-in-kernel-video-drive-a-VI-layer-of-the-DE33-mixer.patch \
    file://patches/3-allwinnersd/0025-media-cedrus-no-stall-on-missing-HEVC-references-and-a-hung-bit-reader.patch \
    file://patches/3-allwinnersd/0026-media-cedrus-10-bit-pictures-as-NV12-unless-p010-is-set.patch \
    file://patches/3-allwinnersd/0027-media-cedrus-fill-every-HEVC-frame-info-entry-engine-clock-for-tests.patch \
    file://patches/3-allwinnersd/0029-iommu-sun50i-let-the-masters-a-board-names-bypass-the-translation.patch \
    file://patches/3-allwinnersd/0031-drm-sun4i-show-AFBC-pictures-of-Cedrus-on-the-in-kernel-video-layer.patch \
    file://patches/3-allwinnersd/0032-media-cedrus-AFBC-can-be-switched-off.patch \
    file://patches/3-allwinnersd/0033-media-cedrus-drm-sun4i-screenshots-of-AFBC-pictures.patch \
    file://patches/3-allwinnersd/0034-drm-sun4i-HLG-and-HDR10-signalling-for-the-Enigma2-output.patch \
    file://patches/3-allwinnersd/0035-drm-sun4i-a-black-picture-while-the-video-has-none.patch \
    file://patches/3-allwinnersd/0036-drm-sun4i-a-picture-goes-back-once-the-display-no-longer-reads-it.patch \
    file://patches/3-allwinnersd/0037-drm-bridge-dw-hdmi-set-the-sink-up-again-when-it-lost-the-scrambling.patch \
    file://patches/3-allwinnersd/0038-media-dvb_frontend-report-the-lock-of-a-slow-frontend-when-it-comes.patch \
    file://patches/3-allwinnersd/0039-drm-sun4i-dreamvideo-the-transfer-the-media-player-knows.patch \
    file://patches/3-allwinnersd/0041-media-cedrus-the-H.264-encoder-on-the-H616.patch \
    file://patches/4-a523/0001-axp20x-HACK-mfd-and-multiple-axp-on-the-bus.patch \
    file://patches/4-a523/0002-regulator-axp20x-force-polyphase-setup-for-axp323.patch \
    file://patches/4-a523/0003-thermal-drivers-sun8i-add-initial-support-for-ths-v2.patch \
    file://patches/4-a523/0004-add-initial-cpufreq-support.patch \
    file://patches/4-a523/0005-clk-sunxi-ng-ccu-sun55i-make-mmc-high-speed-working.patch \
    file://patches/4-a523/0006-drm-sun4i-tcon-Add-support-for-R40-LCD.patch \
    file://patches/4-a523/0007-drm-sun4i-planes-Add-A523-plane-driver-compatible.patch \
    file://patches/4-a523/0008-drm-sun4i-mixer-Add-A523-mixer-compatible.patch \
    file://patches/4-a523/0009-drm-sun4i-tcon-top-Add-A523-TCON-TOP-support.patch \
    file://patches/4-a523/0010-drm-sun4i-tcon-Add-A523-TCON-LCD-and-TV-compatibles.patch \
    file://patches/4-a523/0011-drm-sun4i-Add-A523-HDMI-PHY-driver.patch \
    file://patches/4-a523/0012-drm-sun4i-Add-A523-dw-hdmi-compatible.patch \
    file://patches/4-a523/0013-drm-sun4i-Add-compatible-for-A523-display-engine.patch \
    file://patches/4-a523/0014-drm-sun4i-tcon-top-Program-DE35-DE-to-TCON-mux-on-A5.patch \
    file://patches/4-a523/0015-drm-sun4i-tcon-Don-t-set-HDMI-pad-select-on-A523-TCON-TV.patch \
    file://patches/4-a523/0016-media-sun50i-di300-Add-A523-support.patch \
    file://patches/4-a523/0017-arm64-dtsi-allwinner-add-gmac1-fixup-gmac0-in-a523.patch \
    file://patches/4-a523/0018-arm64-dtsi-allwinner-add-ths-support-v2.patch \
    file://patches/4-a523/0019-arm64-dtsi-allwinner-add-cpufreq-support.patch \
    file://patches/4-a523/0020-arm64-dtsi-allwinner-a523-Add-display-pipeline.patch \
    file://patches/4-a523/0021-arm64-dtsi-allwinner-a523-Add-HDMI-audio.patch \
    file://patches/4-a523/0022-arm64-dtsi-allwinner-a523-Add-video-engine.patch \
    file://patches/4-a523/0023-arm64-dtsi-allwinner-a523-fix-EPHY-25MHz-clock-fanout-pins.patch \
    file://patches/4-a523/0024-arm64-dtsi-allwinner-a523-add-gpu-dvfs.patch \
    file://patches/4-a523/0025-arm64-dtsi-allwinner-a523-add-cpu-dvfs-energy-models.patch \
    file://patches/4-a523/0026-arm64-dtsi-allwinner-a523-Add-deinterlacer.patch \
    file://patches/4-a523/0027-arm64-dts-allwinner-h728-x96q-pro-plus-improvements.patch \
    file://patches/4-a523/0028-net-phy-Add-Maxio-MAE0621A-support.patch \
    file://patches/4-a523/0029-drm-sun4i-planes-wait-for-the-mapping-regmap.patch \
    file://patches/4-a523/0030-clk-sunxi-ng-a523-keep-the-IOMMU-clock-running.patch \
    file://patches/4-a523/0031-media-cedrus-add-the-A523.patch \
    file://patches/4-a523/0032-net-stmmac-dwmac-sun55i-25-MHz-clock-of-the-PHY.patch \
    file://patches/3-allwinnersd/0040-mfd-axp20x-power-off-after-the-firmware.patch \
    file://patches/4-a523/0033-mfd-axp20x-power-off-the-AXP717.patch \
    file://patches/4-a523/0034-ASoC-sun4i-i2s-all-lanes-of-the-HDMI-output-on-the-R329-variant.patch \
    file://patches/4-a523/0035-drm-sun4i-planes-scaling-on-the-A523.patch \
    file://patches/4-a523/0036-arm64-dts-allwinner-h728-X96Q-Pro-plus-for-Enigma2.patch \
    file://patches/4-a523/0037-drm-sun4i-AFBC-pictures-on-the-A523.patch \
    file://patches/4-a523/0038-media-cedrus-change-the-engine-clock-while-it-is-off.patch \
    file://patches/4-a523/0039-media-cedrus-the-scaler-of-the-secondary-output-on-t.patch \
    file://patches/4-a523/0040-media-cedrus-H.265-up-to-8K-on-the-A523.patch \
    file://patches/4-a523/0041-arm64-dts-allwinner-x96q-pro-plus-memory-for-the-ref.patch \
    file://patches/4-a523/0042-clk-sunxi-ng-a523-the-GPU-clock-has-no-divider.patch \
    "
# r2: power off through PSCI before the AXP717, so BL31 can wait for the remote and the RTC
#     alarm (3-allwinnersd/0040)
# r3: the GPU no longer runs at up to 1125 MHz and stops (4-a523/0042)
PR:allwinnera523 = "r3"

S = "${UNPACKDIR}/linux-${PV}"
B = "${WORKDIR}/build"

LINUX_VERSION = "${PV}"

# before the general part in this file, so it runs after it
do_configure:prepend:allwinnera523() {
    ${S}/scripts/kconfig/merge_config.sh -m -O ${B} ${B}/.config ${UNPACKDIR}/allwinnera523.cfg
}

do_configure:prepend() {
    install -m 0644 ${UNPACKDIR}/libreelec-allwinner.config ${B}/.config
    ${S}/scripts/kconfig/merge_config.sh -m -O ${B} ${B}/.config ${UNPACKDIR}/allwinnersd.cfg
}

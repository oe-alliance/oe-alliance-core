SUMMARY = "Mainline Linux with the LibreELEC Amlogic patches for the generic GXL SD image"
DESCRIPTION = "Linux ${PV} with the patch series LibreELEC uses for Amlogic \
(default, dvb and projects/Amlogic) and the Enigma2 patches of meta-wetek: \
meson-drm with HDMI 2.0 and the Enigma2 OSD, the amvdec V4L2 decoder with \
the dreamvideo and dreamaudio devices, the meson-demux hardware demux. \
The patch directories 0-default to 3-wetek are a copy of linux-wetek \
(meta-wetek), 4-amlgx holds the changes for the GXL boxes."
LICENSE = "GPL-2.0-only"
LIC_FILES_CHKSUM = "file://COPYING;md5=6bc538ed5bd9a7fc9398086aedcd7e46"

inherit kernel kernel-fixups

COMPATIBLE_MACHINE = "^amlgx$"
# r1: the lock of a slow frontend (m88ds3103, DVBSky S960CI) reported when it comes, zaps
#     about 2 s faster (0028)
# r2: GTMedia GTS (cxd2841er + AV2018) and beoutQ B9S2X (M88RS6060), device trees (0029-0032)
# r4: SEN5 SH6B5A with its pins, Ferguson Ariva 4K (0034), Magicsee C400 Plus (0035)
# r7: Mecool KI Pro (0047)
# r8: GTMedia GTS: satellite part of its CXD2856ER (0048), beoutQ B9S2X without AP6212 (0049)
# r9: Mecool KI Pro: the tuner is an R912 (0050)
# r10: beoutQ B9S2X: its M88RS6060 (0051), GTMedia GTS: 13/18 V for the LNB (0052)
# r11: OSD torn up over 2160p pictures in a small window (0053)
PR = "r11"

SRC_URI = "${KERNELORG_MIRROR}/linux/kernel/v7.x/linux-${PV}.tar.xz \
    file://libreelec-amlogic.config \
    file://amlgx.cfg \
    "
SRC_URI[sha256sum] = "b11b6df8295e8e991ff040b71aaa4994a8b55caa23b6b092907f195b5840fd1f"

# LibreELEC patches (scripts/sync-libreelec.sh of meta-wetek), then the
# meta-wetek patches, in the same order as linux-wetek
require linux-amlgx-patches.inc
SRC_URI += "file://patches/3-wetek/0001-arm64-dts-meson-gxbb-wetek-add-mmc-aliases.patch \
            file://patches/3-wetek/0002-media-meson-di-add-GXBB-S905-support.patch \
            file://patches/3-wetek/0003-drm-meson-add-a-VD2-scan-out-mode-for-the-video-plane-on-GX.patch \
            file://patches/3-wetek/0004-media-dvb-core-dmxdev-let-external-decoders-take-ove.patch \
            file://patches/3-wetek/0005-media-dvb-core-add-a-system-time-clock-for-external-.patch \
            file://patches/3-wetek/0006-media-meson-demux-serve-TS-taps-and-feed-the-PCR-to-.patch \
            file://patches/3-wetek/0007-ASoC-meson-aiu-pace-the-FIFO-outputs-by-the-DVB-syst.patch \
            file://patches/3-wetek/0008-ASoC-meson-add-the-dreamaudio-DVB-audio-decoder-devi.patch \
            file://patches/3-wetek/0009-media-dvb-core-dmxdev-add-the-DMX_SET_SOURCE-ioctl-o.patch \
            file://patches/3-wetek/0010-media-meson-demux-select-the-demux-input-with-DMX_SE.patch \
            file://patches/3-wetek/0011-drm-meson-let-an-in-kernel-video-source-drive-the-vi.patch \
            file://patches/3-wetek/0012-drm-meson-add-the-dreamvideo-DVB-video-decoder-devic.patch \
            file://patches/3-wetek/0013-media-dvb-core-list-the-frontends-in-proc-bus-nim_so.patch \
            file://patches/3-wetek/0014-drm-meson-add-an-fbdev-OSD-and-output-control-for-En.patch \
            file://patches/3-wetek/0015-media-dreamvideo-add-the-proc-stb-video-entries-of-E.patch \
            file://patches/3-wetek/0016-media-meson-demux-give-teletext-and-subtitle-decoder-filters-no-channel.patch \
            file://patches/3-wetek/0017-media-dreamvideo-accept-still-pictures-through-VIDEO_SET_FRAME.patch \
            file://patches/3-wetek/0018-arm64-dts-meson-gxbb-wetek-play2-report-the-front-button-as-power-key.patch \
            file://patches/3-wetek/0019-leds-trigger-add-a-trigger-for-the-front-panel-patterns-of-Enigma2.patch \
            file://patches/3-wetek/0020-arm64-dts-meson-gxbb-wetek-play2-drive-the-power-LED-by-Enigma2.patch \
            file://patches/3-wetek/0021-drm-meson-e2osd-place-the-OSD-in-the-window-of-the-OSD-calibration.patch \
            file://patches/3-wetek/0022-drm-meson-picture-controls-of-the-video-layer-for-Enigma2.patch \
            file://patches/3-wetek/0023-media-dvb-core-dvb_stc-step-the-clock-on-a-lasting-offset.patch \
            file://patches/3-wetek/0024-drm-meson-e2osd-all-modes-in-videomode_choices-videomode_hz.patch \
            file://patches/3-wetek/0025-drm-meson-overlay-halve-2160p-lines-for-the-GXBB-scaler.patch \
            file://patches/3-wetek/0026-drm-meson-dreamvideo-DREAMVIDEO_GRAB-and-gamma.patch \
            file://patches/3-wetek/0027-media-meson-demux-vtuner-devices-for-Enigma2.patch \
            file://patches/3-wetek/0028-media-dvb-frontends-avl6211-blind-scan-via-proc-stb-frontend.patch \
            file://patches/3-wetek/0029-media-dvb-frontends-avl6211-DiSEqC-with-the-22-kHz-tone-on.patch \
            file://patches/3-wetek/0030-media-dvb-core-dvb_stc-run-on-the-raw-monotonic-clock.patch \
            file://patches/3-wetek/0031-drm-meson-e2osd-draw-into-a-cached-shadow-buffer.patch \
            file://patches/3-wetek/0032-irqchip-meson-gpio-restore-the-channel-mux-after-suspend.patch \
            file://patches/3-wetek/0033-usb-dwc2-do-not-gate-the-clock-of-the-Amlogic-root-port.patch \
            file://patches/3-wetek/0034-leds-trigger-stbfp-wake-up-for-the-timers-of-Enigma2.patch \
            file://patches/3-wetek/0035-media-rc-meson-ir-restore-the-decoder-registers-after-suspend.patch \
            file://patches/3-wetek/0036-drm-meson-e2osd-switch-the-refresh-rate-to-the-frame-rate-of-the-video.patch \
            file://patches/3-wetek/0037-drm-meson-dreamvideo-no-data-for-the-service-before-it-saw-the-state.patch \
            file://patches/3-wetek/0038-media-dreamvideo-dreamaudio-report-a-played-out-stream-to-the-player.patch \
            file://patches/3-wetek/0039-media-meson-amvdec-decode-H.264-up-to-2160p-on-GXBB.patch \
            file://patches/3-wetek/0040-ASoC-meson-dreamaudio-report-the-position-of-a-self-clocked-player.patch \
            file://patches/3-wetek/0041-media-meson-demux-detect-the-installed-WeTek-NIM.patch \
            file://patches/3-wetek/0042-media-meson-demux-descramble-all-PIDs-of-a-CA-index.patch \
            file://patches/3-wetek/0043-media-meson-demux-allow-64-demux-file-descriptors.patch \
            file://patches/3-wetek/0044-media-meson-demux-descramble-the-TS-taps.patch \
            file://patches/3-wetek/0045-media-dvb-core-dvb_stc-present-behind-the-PCR.patch \
            file://patches/3-wetek/0046-media-dvb-core-dmxdev-hold-DVR-writes-back-while-the-decoders-are-full.patch \
            file://patches/3-wetek/0047-drm-meson-dreamvideo-let-recordings-drive-the-clock.patch \
            file://patches/3-wetek/0048-media-amlogic-amvdec-free-the-H.264-scan-copy-on-stop.patch \
            file://patches/3-wetek/0049-drm-meson-e2osd-offer-the-HDMI-audio-source.patch \
            file://patches/3-wetek/0050-drm-meson-e2osd-offer-multi-channel-PCM.patch \
            file://patches/3-wetek/0051-drm-meson-dreamvideo-slow-start-instead-of-a-still-picture.patch \
            file://patches/3-wetek/0052-media-amlogic-amvdec-add-AVS-and-AVS-stream-decoding.patch \
            file://patches/3-wetek/0053-drm-meson-dreamvideo-never-hold-a-player-back-while-the-picture-stands.patch \
            file://patches/3-wetek/0054-soc-amlogic-canvas-keep-canvases-0-15-for-fixed-index-firmware.patch \
            file://patches/3-wetek/0055-arm64-dts-meson-gxbb-wetek-run-the-Bluetooth-UART-at-2-Mbaud.patch \
            file://patches/3-wetek/0056-drm-meson-dreamvideo-bob-interlaced-pictures-on-a-progressive-mode.patch \
            file://patches/3-wetek/0057-drm-meson-e2osd-hand-out-the-scanout-buffer-as-a-dma-buf.patch \
            file://patches/3-wetek/0058-media-rc-ir-nec-decoder-read-disturbed-frames.patch \
            file://patches/3-wetek/0059-media-meson-di-GXBB-read-the-continuity-buffer-from-the-first-field.patch \
            file://patches/3-wetek/0060-clk-meson-gxbb-keep-the-VPU-interrupt-clock-on.patch \
            file://patches/3-wetek/0061-drm-meson-overlay_vd2-do-not-shift-the-VD2-formatter-writes.patch \
            file://patches/3-wetek/0062-drm-meson-dreamvideo-take-packed-YUYV-pictures.patch \
            file://patches/3-wetek/0063-media-meson-di-honour-the-data-offset-of-OUTPUT-planes.patch \
            file://patches/3-wetek/0064-drm-meson-overlay_vd2-write-the-final-VD2-preblend-window-once.patch \
            file://patches/3-wetek/0065-media-meson-di-GXBB-weave-the-previous-field.patch \
"

# Changes for the GXL boxes
SRC_URI += "file://patches/4-amlgx/0001-drm-meson-e2osd-box-model-for-boards-without-a-model-of-their-own.patch \
            file://patches/4-amlgx/0002-drm-meson-reset-OSD1-in-the-vertical-blank-on-GXL-and-GXM.patch \
            file://patches/4-amlgx/0003-drm-meson-reset-OSD1-at-every-vsync-through-the-RDMA-on-GXL-and-GXM.patch \
            file://patches/4-amlgx/0004-arm64-dts-meson-gxl-add-the-demux-for-USB-tuners-on-every-board.patch \
            file://patches/4-amlgx/0005-media-meson-demux-descramble-the-input-of-the-vtuner-devices.patch \
            file://patches/4-amlgx/0006-arm64-dts-meson-gxl-add-the-video-deinterlacer.patch \
            file://patches/4-amlgx/0007-arm64-dts-meson-gxl-add-the-Mutant-Legend.patch \
            file://patches/4-amlgx/0008-media-meson-amvdec-restart-the-core-under-a-stalled-first-VP9-picture.patch \
            file://patches/4-amlgx/0009-media-meson-amvdec-decode-8-bit-VP9-from-compressed-references-on-GXL.patch \
            file://patches/4-amlgx/0010-arm64-dts-meson-gxl-mutant-legend-reserve-640-MiB-of-CMA.patch \
            file://patches/4-amlgx/0011-media-meson-demux-add-the-AVL6862-and-R848-frontend-of-the-Mecool-KII-Pro.patch \
            file://patches/4-amlgx/0012-arm64-dts-meson-gxl-kii-pro-add-the-tuner-QCA9377-Bluetooth-and-the-LED.patch \
            file://patches/4-amlgx/0013-media-tuners-r848-export-r848_attach-GPL-only.patch \
            file://patches/4-amlgx/0014-arm64-dts-meson-gxl-kii-pro-reserve-640-MiB-of-CMA.patch \
            file://patches/4-amlgx/0015-arm64-dts-meson-gxm-kiii-pro-add-the-tuner-the-LED-and-640-MiB-of-CMA.patch \
            file://patches/4-amlgx/0016-drm-meson-gxm-set-the-vendor-default-bit-13-of-VPP_DOLBY_CTRL.patch \
            file://patches/4-amlgx/0017-media-meson-di-GXBB-keep-NR2-off.patch \
            file://patches/4-amlgx/0018-media-dvb-frontends-avl6862-keep-the-firmware-for-LNB-off-and-tone-off.patch \
            file://patches/4-amlgx/0019-media-amlogic-amvdec-GXM-decode-HEVC-to-NV12-only.patch \
            file://patches/4-amlgx/0020-arm64-dts-meson-gxbb-add-the-SEN5-SH6B5A.patch \
            file://patches/4-amlgx/0021-media-tuners-add-the-Rafael-Micro-R912-tuner.patch \
            file://patches/4-amlgx/0022-media-meson-demux-attach-the-NIM-of-the-Videostrong-KII-Pro-S905.patch \
            file://patches/4-amlgx/0023-arm64-dts-meson-gxbb-kii-pro-add-the-NIM-the-SD-card-and-the-LED.patch \
            file://patches/4-amlgx/0024-media-dw2102-SU3000-with-an-M88DS3103B-Geniatech-HD-Star-v3.0.patch \
            file://patches/4-amlgx/0025-drm-meson-e2osd-copy-the-shadow-on-FBIO_BLIT-manual-blitting.patch \
            file://patches/4-amlgx/0026-media-dvb-core-dmxdev-let-DVR-writes-wait-for-a-paused-decoder.patch \
            file://patches/4-amlgx/0027-media-dvb-usb-v2-dvbsky-queue-more-and-larger-bulk-buffers.patch \
            file://patches/4-amlgx/0028-media-dvb_frontend-report-the-lock-of-a-slow-frontend-when-it-comes.patch \
            file://patches/4-amlgx/0029-media-tuners-add-the-Airoha-AV201x-tuner.patch \
            file://patches/4-amlgx/0030-media-dvb-frontends-add-the-Montage-M88RS6060.patch \
            file://patches/4-amlgx/0031-media-meson-demux-attach-the-GTMedia-GTS-and-the-beoutQ-B9S2X.patch \
            file://patches/4-amlgx/0032-arm64-dts-amlogic-add-the-GTMedia-GTS-and-the-beoutQ-B9S2X.patch \
            file://patches/4-amlgx/0033-ASoC-meson-aiu-avsync-set-the-clock-with-33-bits.patch \
            file://patches/4-amlgx/0034-arm64-dts-meson-gxbb-SEN5-SH6B5A-with-its-pins-add-the-Ferguson-Ariva-4K.patch \
            file://patches/4-amlgx/0035-arm64-dts-meson-gxm-add-the-Magicsee-C400-Plus.patch \
            file://patches/4-amlgx/0036-media-tuners-mxl60x-the-signal-level.patch \
            file://patches/4-amlgx/0037-media-dvb-frontends-add-the-Montage-M88DM6000.patch \
            file://patches/4-amlgx/0038-media-meson-demux-attach-the-tuners-of-the-Amiko-A5-.patch \
            file://patches/4-amlgx/0039-arm64-dts-meson-gxl-add-the-Amiko-A5-Combo.patch \
            file://patches/4-amlgx/0040-mmc-meson-gx-let-the-controller-send-the-stop-comman.patch \
            file://patches/4-amlgx/0041-char-add-the-card-reader-of-the-Amlogic-SoCs-dev-sci.patch \
            file://patches/4-amlgx/0042-arm64-dts-Amiko-A5-Combo-the-card-reader.patch \
            file://patches/4-amlgx/0043-arm64-dts-meson-gxbb-the-demux-for-USB-tuners.patch \
            file://patches/4-amlgx/0044-media-meson-di-GX-switch-the-clock-of-the-deinterlacer-on.patch \
            file://patches/4-amlgx/0045-media-meson-amvdec-hevc-skip-a-damaged-picture-and-g.patch \
            file://patches/4-amlgx/0046-usb-dwc2-Amlogic-serve-the-interrupt-on-the-last-CPU.patch \
            file://patches/4-amlgx/0047-arm64-dts-meson-gxl-add-the-Mecool-KI-Pro.patch \
            file://patches/4-amlgx/0048-media-cxd2841er-the-satellite-part-of-the-CXD2856ER-.patch \
            file://patches/4-amlgx/0049-arm64-dts-meson-gxl-beoutQ-B9S2X-no-AP6212-on-the-bo.patch \
            file://patches/4-amlgx/0050-arm64-dts-meson-gxl-KI-Pro-the-tuner-is-an-R912.patch \
            file://patches/4-amlgx/0051-media-M88RS6060-register-the-driver-and-ask-for-it-b.patch \
            file://patches/4-amlgx/0052-media-cxd2841er-LNB-voltage-of-the-GTMedia-GTS.patch \
            file://patches/4-amlgx/0053-drm-meson-overlay-leave-out-lines-of-a-picture-that-.patch \
"

S = "${UNPACKDIR}/linux-${PV}"
B = "${WORKDIR}/build"

LINUX_VERSION = "${PV}"

do_configure:prepend() {
    install -m 0644 ${UNPACKDIR}/libreelec-amlogic.config ${B}/.config
    ${S}/scripts/kconfig/merge_config.sh -m -O ${B} ${B}/.config ${UNPACKDIR}/amlgx.cfg
}

# The Amiko A3 has the kernel of the first WeTek Play
FILESEXTRAPATHS:prepend:amikoa3 := "${THISDIR}/linux-wetekplay:"

SRC_URI:append:amikoa3 = " \
    file://patches/3-amikoa3/0001-ARM-dts-Amiko-A3-for-Enigma2-its-display-and-power-switches.patch \
    file://patches/3-amikoa3/0002-amlogic-enigma2-m3501-the-DVB-S2-tuner-of-the-Amiko-A3.patch \
    file://patches/3-amikoa3/0003-amlogic-enigma2-e2flash-the-U-Boot-environment-of-the-Amiko-A3-as-an-MTD-devic.patch \
    file://patches/3-amikoa3/0004-amlogic-enigma2-e2wand-the-radio-remote-control-of-the-Amiko-A3.patch \
    file://patches/3-amikoa3/0005-ARM-dts-Amiko-A3-the-card-reader.patch \
    file://patches/3-amikoa3/0006-amlogic-smartcard-dev-sci0-for-the-softcams-of-Enigma2-and-reliable-resets.patch \
    file://patches/3-amikoa3/0007-amlogic-enigma2-e2flash-a-restart-comes-back-to-the-SD-card.patch \
    file://patches/3-amikoa3/0008-ARM-meson6-power-on-by-any-remote-the-boot-loader-of-the-Amiko-A3.patch \
    file://patches/3-amikoa3/0009-ARM-dts-Amiko-A3-the-keys-that-switch-the-box-on.patch \
    file://patches/3-amikoa3/0010-ARM-meson6-start-anew-after-deep-standby.patch \
    file://patches/3-amikoa3/0011-amlogic-remote-a-line-without-an-infrared-receiver.patch \
    file://patches/3-amikoa3/0012-ARM-meson6-let-the-firmware-reset-the-box-at-the-end-of-deep-standby.patch \
    file://patches/3-amikoa3/0013-ARM-dts-Amiko-A3-only-the-power-keys-switch-the-box-on.patch \
    file://patches/3-amikoa3/0014-amlogic-enigma2-e2wand-the-red-LED-in-the-power-button.patch \
    file://patches/3-amikoa3/0015-amlogic-enigma2-e2wand-a-new-remote-control-with-the-power-button.patch \
    file://patches/3-amikoa3/0016-amlogic-enigma2-e2wand-know-standby-by-proc-stb-avs-0-input.patch \
    file://patches/3-amikoa3/0017-amlogic-enigma2-e2wand-time-for-a-new-remote-control-next-to-the-old-one.patch \
"

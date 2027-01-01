#!/bin/sh
# Derives the SDK configuration of the receivers from the reference board of their chip.
#   make-config.sh SDK_DIR OUTPUT CHIP (OUTPUT relative to SDK_DIR, CHIP: hi3798cv200, hi3798mv200)
set -eu
cd "$1"
BASE=configs/$3/${3%00}dmo_$3_cfg.mak
# Hard float tool chain (the reference of the CV200 uses the soft float one). The tuner module is
# built separately, the reference boards have other tuners.
# Mute, light and front panel use GPIOs of the reference board, on the receivers they are
# wired to something else. The delay of the outputs keeps HDMI and S/PDIF together with Bluetooth.
# The ALSA card (HISI-AIAO) is for Kodi, RetroArch and other programs without DVB audio.
sed -e 's/^CFG_ARM_HISTBV310_LINUX=y/# CFG_ARM_HISTBV310_LINUX is not set/' \
    -e '/CFG_ARM_HISTBV320_LINUX[ =]/d' \
    -e 's/^CFG_HI_ARM_TOOLCHAINS_NAME=.*/CFG_HI_ARM_TOOLCHAINS_NAME=arm-histbv320-linux\nCFG_ARM_HISTBV320_LINUX=y/' \
    -e 's/^CFG_HI_FRONTEND_SUPPORT=y/# CFG_HI_FRONTEND_SUPPORT is not set/' \
    -e 's/^# CFG_HI_SND_PORT_DELAY_SUPPORT is not set/CFG_HI_SND_PORT_DELAY_SUPPORT=y/' \
    -e 's/^# CFG_HI_SND_ALSA_AO_SUPPORT is not set/CFG_HI_SND_ALSA_AO_SUPPORT=y/' \
    -e 's/^\(CFG_HI_SND_MUTECTL_SUPPORT\|CFG_HI_GPIO_LIGHT_SUPPORT\|CFG_HI_KEYLED_SUPPORT\)=y/# \1 is not set/' \
    "$BASE" > "$2"
grep -q "^CFG_HI_CHIP_TYPE=$3\$" "$2"
grep -q '^CFG_ARM_HISTBV320_LINUX=y$' "$2"
grep -q '^CFG_HI_SND_PORT_DELAY_SUPPORT=y$' "$2"
grep -q '^CFG_HI_SND_ALSA_AO_SUPPORT=y$' "$2"

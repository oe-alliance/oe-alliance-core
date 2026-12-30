#!/bin/sh
# Packs the driver part of the HiSilicon SDK for the recipe hisi-msp.
#   pack-sdk.sh SDK_DIR OUTPUT_DIR
set -eu
sdk=$(readlink -f "$1"); out=$(readlink -f "$2")
tar -C "$sdk" --sort=name --owner=0 --group=0 --numeric-owner --mtime=2018-01-01 \
    --transform='s|^|hisi-sdk-spc050-msp/|' \
    --exclude='*.o' --exclude='*.ko' --exclude='*.cmd' --exclude='*.mod' --exclude='*.mod.c' \
    --exclude='*.symvers' --exclude=modules.order --exclude=modules.builtin --exclude=.tmp_versions \
    --exclude=__malidrv_build_info.c --exclude=abcomtwo_cfg.mak \
    -cf - base.mak cfg.mak env.sh hi_rules.mak version.mak configs scripts source/common \
    source/msp/drv source/msp/include source/msp/api source/component/ha_codec/include source/component/pm | \
    xz -T8 -3 > "$out/hisi-sdk-spc050-msp.tar.xz"
ls -la "$out/hisi-sdk-spc050-msp.tar.xz"

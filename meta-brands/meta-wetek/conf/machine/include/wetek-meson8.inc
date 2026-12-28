# The first WeTek Core: Amlogic S812-H (Meson8m2), four Cortex-A9, Mali-450,
# HEVC and H.264 up to 3840x2160 with 30 pictures a second, no tuner.

SOC_FAMILY = "m8"
MACHINEOVERRIDES =. "wetek-meson8:"
require conf/machine/include/wetek-linux310.inc

WETEK_HEVC = "yes"
WETEK_MESON8_FEATURES = "${WETEK_LINUX310_FEATURES}"

# USB tuners. The kernel has the DVBSky driver of Linux 4.0, which loads its
# demodulators, tuners and the CI by name
MACHINE_EXTRA_RRECOMMENDS += "kernel-module-dvb-usb-dvbsky kernel-module-m88ds3103 \
    kernel-module-m88ts2022 kernel-module-si2168 kernel-module-si2157 kernel-module-sp2"

WETEK_KCONFIG = "libreelec-wetek-core.config wetekplay.cfg wetekcore.cfg"
WETEK_DTS = "wetekcore"
# its U-Boot starts only what looks like the boot partition of Android
WETEK_KERNEL_FORMAT = "bootimg"
WETEKPLAY_KERNEL_LOADADDR = "0x00208000"

# Deep standby is /sbin/halt as on the Play, but with a taught remote the system
# waits for its power key
MACHINE_EXTRA_RDEPENDS += "wetek-deepstandby"

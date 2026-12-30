# Generic Enigma2 SD card / USB stick image for Amlogic GX Android boxes on the mainline
# kernel (amlgxlsd: S905X, S905W, S905D, S905L). Start, boot menu, slots and recovery are
# those of amlx3sd and amlx4sd (class amlx3sd-images): the vendor U-Boot runs aml_autoscript
# in update mode, Android stays untouched in the eMMC.
#
# Kernel and Enigma2 media glue are a copy of the WeTek Play2 (meta-wetek, wetek-gxbb.inc):
# Linux 7.3.4 with the LibreELEC Amlogic and DVB patch series (meson-drm, amvdec, meson-demux,
# Lima). The Amlogic vendor stack (amstream, libamcodec, Mali blobs) is not used. Recipes of
# this kernel use the override "amlgx". "amlsd" stays with the SD images on the vendor kernel;
# the SD boot recipes shared with them take both and leave out vendor kernel parts with ":amlgx".

MACHINE_BRAND = "Amlogic"
BRAND_OEM = "amlogic"
DEFAULTTUNE = "aarch64"
# Not "aml..."/"meson...": Enigma2 takes such a SoC family for the Amlogic vendor kernel
# (AmlogicFamily: amhdmitx sysfs, numeric video policies). This image speaks the Dream API of
# /proc/stb and the DVB devices instead, as the WeTek Play2 (SOC_FAMILY "gxbb").
SOC_FAMILY = "gxl"
MACHINEOVERRIDES =. "amlgx:"
require conf/machine/include/soc-family.inc
require conf/machine/include/arm/arch-armv8a.inc
require conf/machine/box-hardware.inc

PREFERRED_PROVIDER_virtual/kernel = "linux-amlgx"
PREFERRED_VERSION_linux-amlgx = "7.3.4"
KERNEL_IMAGETYPE = "Image"
KERNEL_FILE = "kernel.bin"
ROOTFS_FILE = "rootfs.tar.bz2"
IMAGEDIR = "${MACHINE}"

# Mainline meson UART
SERIAL_CONSOLES = "115200;ttyAML0"
# Console of the boot script (aml_autoscript): the vendor kernels name the UART ttyS0
AMLSD_CONSOLE = "ttyAML0,115200n8"

# Mali-450 (GXL) through Lima, Mali-T820 (S912) through Panfrost: one Mesa carries both, the
# kernel binds the module that fits the GPU node of the device tree and Mesa takes the driver
# of that render node. Panfrost needs its precompiled CL shaders (libclc). The OSD is the
# primary DRM plane; /dev/fb0 comes from the Enigma2 OSD client of meson-drm (meson_drm.e2osd).
PACKAGECONFIG:append:pn-mesa = " gallium lima panfrost libclc"
MACHINE_EXTRA_RRECOMMENDS += "libgallium libegl-mesa libgles2-mesa libgbm"
# EGL, GLES and GBM come from Mesa here, not from a SoC vendor package (meta-oe mesa.bbappend)
MESA_SOC_GL = "0"
PREFERRED_PROVIDER_virtual/libgbm = "mesa"

# Video decoder (amvdec), demux (meson-demux) and the GPU. Boxes without a demux node in
# their device tree get no demux; Enigma2 and dvbmediasink still play through the decoder
# devices (adapter0/video0 and dreamaudio0 are devices of their own).
MACHINE_EXTRA_RDEPENDS += "linux-firmware-amlogic-vdec"
KERNEL_MODULE_AUTOLOAD += "meson_demux meson-amvdec lima panfrost"
# Enigma2 audio and video: the decoder devices (no DT node, so loaded by name) and the
# services that decode for them
KERNEL_MODULE_AUTOLOAD += "snd-soc-meson-dreamaudio meson-dreamvideo"
MACHINE_EXTRA_RDEPENDS += "amlgx-dreamaudiod amlgx-dreamvideod amlgx-ethaddr"
# Enigma2 USB tuners and SAT>IP clients: vtuner devices of meson-demux
KERNEL_MODULE_AUTOLOAD += "meson_vtuner"
MACHINE_EXTRA_RRECOMMENDS += "kernel-module-meson-vtuner kernel-module-meson-demux"
# USB tuners (DVBSky S960 etc.): mainline modules and the m88ds3103 firmware name,
# in the image as on amlx3sd (amlx3sd-dvb-usb)
MACHINE_EXTRA_RDEPENDS += "amlgx-dvb-usb"
# Realtek RTL8189FS/RTL8189FTV (SDIO WLAN), e.g. Mutant Legend: mainline has no driver for it;
# udev loads the module only where the card is. As on amlx3sd/amlx4sd (amlsd.inc).
MACHINE_EXTRA_RRECOMMENDS += "rtl8189fs"
# Realtek RTL8189ES (SDIO 024c:8179), e.g. Amiko A5 Combo, beoutQ B9S2X: the same way
MACHINE_EXTRA_RRECOMMENDS += "rtl8189es"
# Qualcomm QCA9377 (SDIO 0271:0701), e.g. Mecool KII Pro: mainline ath10k_sdio, loaded by
# udev only where the card is. The firmware (firmware-sdio-5.bin) is in linux-firmware.
MACHINE_EXTRA_RRECOMMENDS += "kernel-module-ath10k-sdio linux-firmware-ath10k-qca9377"
# Its Bluetooth (hci_qca, ROME on the UART): rampatch and NVM of linux-firmware
MACHINE_EXTRA_RRECOMMENDS += "linux-firmware-qca-qca61x4-serial"
# Broadcom BCM4335 (SDIO 02d0:4335), e.g. Mecool KIII Pro and KI Pro, and BCM43455 (AP6255),
# KII Pro with the S905: mainline brcmfmac, which loads its vendor module itself; firmware, board
# NVRAM and the Bluetooth patch (BCM4335A0/C0, BCM4345C0, hci_uart with btbcm) from LibreELEC.
MACHINE_EXTRA_RRECOMMENDS += "kernel-module-brcmfmac kernel-module-brcmfmac-wcc \
    kernel-module-brcmfmac-cyw kernel-module-brcmfmac-bca amlgx-brcmfmac-firmware"
# Built-in tuner of the Mecool KII Pro and KIII Pro ("videostrong,avl6862-r848"):
# meson-demux takes the demod and tuner through dvb_attach, so no module dependency pulls them in.
MACHINE_EXTRA_RRECOMMENDS += "kernel-module-avl6862 kernel-module-r848"
# Mecool KI Pro and Videostrong KII Pro with the S905 ("videostrong,kii-pro-nim"): AVL6862 +
# R912, the first board revision of the KII Pro an AVL6211.
MACHINE_EXTRA_RRECOMMENDS += "kernel-module-r912 kernel-module-avl6211"
# GTMedia GTS ("gtmedia,gts"): Sony CXD2856ER (cxd2841er) with the AV2018. beoutQ B9S2X
# ("beoutq,m88rs6060"): M88RS6060 with its firmware dvb-demod-m88rs6060.fw.
MACHINE_EXTRA_RRECOMMENDS += "kernel-module-cxd2841er kernel-module-av201x \
    kernel-module-m88rs6060 firmware-dvb-demod-m88rs6060"
# Amiko A5 Combo ("amiko,a5-combo"): M88DM6000 with its three firmware files, TS2022 for
# satellite and MxL603 for antenna and cable
MACHINE_EXTRA_RRECOMMENDS += "kernel-module-m88dm6000 kernel-module-ts2020 kernel-module-mxl603 \
    firmware-dvb-demod-m88dm6000"
# Card reader of the SoC as /dev/sci0, for softcams (Amiko A5 Combo)
MACHINE_EXTRA_RRECOMMENDS += "kernel-module-meson-sci"
# GPU, RTC for wakeup
MACHINE_EXTRA_RRECOMMENDS += "kernel-module-lima kernel-module-panfrost kernel-module-rtc-meson-vrtc"
# Power button of the device as gpio-keys-polled (Mecool KII Pro, Phicomm N1, P230, Khadas VIM,
# Vero 4K): KEY_POWER on its own input device, which Enigma2 opens as well.
MACHINE_EXTRA_RRECOMMENDS += "kernel-module-gpio-keys-polled"

# GStreamer (servicemp3/serviceapp): dvbmediasink writes to video0 and dreamaudio0 as on the
# WeTek Play2. Video codecs of dreamvideod: on amvdec MPEG-1/2, H.264, HEVC, VC1, in software
# VP8 and VP9. The audio ones are dreamaudiod's; what neither knows GStreamer decodes to PCM.
MACHINE_EXTRA_RDEPENDS += "gstreamer1.0-plugin-dvbmediasink"
MACHINE_EXTRA_RRECOMMENDS += "gstreamer1.0-libav enigma2-plugin-systemplugins-serviceapp satipclient"
DVBMEDIASINK_CONFIG = "--with-pcm --with-multichannel-pcm --with-eac3 --with-dts --with-truehd --with-aac-loas --with-audio-device=/dev/dvb/adapter0/dreamaudio0 --with-h265 --with-wmv=no --with-vb6=no --with-vb8 --with-vb9 --with-spark=no --with-h263=no"

# USB network: the out-of-tree vendor drivers of meta-oe build against STAGING_KERNEL_DIR (an
# in-tree kernel build) and predate Linux 7.3. They are skipped; amlgx-netdrivers takes their
# names for the Enigma2 driver plugins and pulls the mainline modules and firmware for the
# same chips (as wetek-netdrivers).
AMLGX_VENDOR_NETDRIVERS = "ax88179-178a mt7601u mt7610u rt3070 rt3573 rt5572 rt8188fu rt8723a rt8723bs rt8814au rt8821cu rtk-btusb rtl8192cu rtl8192eu rtl8192fu rtl8852bu rtl8852cu rtl88x2bu rtl88xxau"
AMLGX_NETDRIVER_SKIP = "the mainline kernel driver (amlgx-netdrivers) is used on amlgxlsd"
SKIP_RECIPE[ax88179-178a] = "${AMLGX_NETDRIVER_SKIP}"
SKIP_RECIPE[mt7601u] = "${AMLGX_NETDRIVER_SKIP}"
SKIP_RECIPE[mt7610u] = "${AMLGX_NETDRIVER_SKIP}"
SKIP_RECIPE[rt3070] = "${AMLGX_NETDRIVER_SKIP}"
SKIP_RECIPE[rt3573] = "${AMLGX_NETDRIVER_SKIP}"
SKIP_RECIPE[rt5572] = "${AMLGX_NETDRIVER_SKIP}"
SKIP_RECIPE[rt8188fu] = "${AMLGX_NETDRIVER_SKIP}"
SKIP_RECIPE[rt8723a] = "${AMLGX_NETDRIVER_SKIP}"
SKIP_RECIPE[rt8723bs] = "${AMLGX_NETDRIVER_SKIP}"
SKIP_RECIPE[rt8814au] = "${AMLGX_NETDRIVER_SKIP}"
SKIP_RECIPE[rt8821cu] = "${AMLGX_NETDRIVER_SKIP}"
SKIP_RECIPE[rtk-btusb] = "${AMLGX_NETDRIVER_SKIP}"
SKIP_RECIPE[rtl8192cu] = "${AMLGX_NETDRIVER_SKIP}"
SKIP_RECIPE[rtl8192eu] = "${AMLGX_NETDRIVER_SKIP}"
SKIP_RECIPE[rtl8192fu] = "${AMLGX_NETDRIVER_SKIP}"
SKIP_RECIPE[rtl8852bu] = "${AMLGX_NETDRIVER_SKIP}"
SKIP_RECIPE[rtl8852cu] = "${AMLGX_NETDRIVER_SKIP}"
SKIP_RECIPE[rtl88x2bu] = "${AMLGX_NETDRIVER_SKIP}"
SKIP_RECIPE[rtl88xxau] = "${AMLGX_NETDRIVER_SKIP}"
MACHINE_EXTRA_RRECOMMENDS += "amlgx-netdrivers"

DVBPROVIDER = "kernel"
DVBSKYPROVIDER = "kernel"

# Enigma2: video0/audio0 are the dreamvideo/dreamaudio devices of the kernel (decoded by
# amlgx-dreamvideod/amlgx-dreamaudiod, presented by the STC), /proc/stb comes from meson-drm
# and dreamvideo, the OSD is /dev/fb0.
EXTRA_OECONF:append:pn-enigma2 = " --with-alsa --with-alsacard=hw:0 --with-alsamixer=Master --with-fbdev=/dev/fb0"

# SD card image as amlx3sd (see amlsd.inc): boot partition, raw kernel partition, slots.
# eMMC (Android) and the boot SD are both MMC disks: never offer them for recordings.
MTD_BLACK = "mmcblk"
IMAGE_FSTYPES = "tar.bz2"
GTMEDIA_IMAGE_CLASS = "amlx3sd-images"
# The boot script reads the boot image (kernel + initramfs) to this address. On GX the secure
# monitor and secure OS hold 0x05000000-0x072fffff and 0x10000000-0x101fffff (meson-gx.dtsi),
# hwrom 0-0x00ffffff; the kernel unpacks to 0x02000000 (the 7.3 Image is about 24 MiB, it ends
# well before 0x05000000), the 64 MiB boot image read here ends at 0x0c000000.
AMLSD_BOOT_LOADADDR = "0x08000000"
# Volume label prefix of the SD partitions: AMLX1BOOT, AMLX1DATA, AMLX1BACK. The boot menu
# and the multiboot find any AMLX<digit> label.
AMLSD_LABEL = "AMLX1"
# The mainline GX device trees name the SD card mmc0 (meson-gx.dtsi), the eMMC comes after it.
AMLSD_KERNEL_DEVICE = "/dev/mmcblk0p2"
# Uncompressed kernel in the boot image: whether the GXL vendor U-Boots (2015, Android 6/7)
# unpack a gzip kernel of an Android boot image, and up to which size, differs between them.
# bootm only moves an uncompressed Image (about 24 MiB, the 64 MiB partition holds it).
AMLSD_KERNEL_COMPRESS = "none"
# The hardware deinterlacer (meson-di) borrows VD1 for its post stage: the
# video plane scans out through VD2 (kernel patch 3-wetek/0061 makes that work)
AMLSD_KERNEL_CMDLINE = "fbcon=map:9 amlx3sd.sd=1 meson_drm.overlay_vd2=1"

# 7segment: four digit front displays (Mutant Legend, /dev/dbox/lcd0, amlx3sd-fp-led); Enigma2
# shows no display settings on boxes without /dev/dbox/lcd0.
# inibt: BTDevicesManager with bluez-alsa, as on amlx3sd; dreamaudiod plays to pcm.dreambt when
# the audio source is bluetooth (Mecool KIII Pro with an A2DP speaker, 19.12.2026).
MACHINE_FEATURES = "alsa ext2 serial usbhost vfat HDMI fb mmc skins1080 7segment hdmicec cec wifi bluetooth inibt wifiusbmodule"
# As on the WeTek Play2 (wetek-gxbb.inc): RetroArch on Lima through KMS/GBM (Enigma2 locks its
# OSD, RetroArch takes the display as DRM master, the E2 OSD client of meson-drm restores it),
# Kodi on GBM/EGL (Lima) with V4L2 request decoding (stb-kodi-amlgx, amlgx-kodi-ffmpeg).
# Chromium2 with the EGL layer for Lima comes from recipes-browser/chromium2-amlgx.
MACHINE_FEATURES += "retrogaming retrogaming-kms kodi22"
# As on the WeTek Play2: these versions, not other layers' Chromium2 HbbTV runtimes.
PREFERRED_VERSION_enigma2-plugin-extensions-chromium2 = "1.0+20261112"
PREFERRED_VERSION_enigma2-plugin-extensions-chromium2-hbbtv = "1.0+20261112"
PREFERRED_PROVIDER_virtual/kodi = "stb-kodi-amlgx"
PREFERRED_RPROVIDER_virtual-kodi = "stb-kodi-amlgx"

# Boot menu slots, reboot policy and the remote control taught in the boot menu.
MACHINE_EXTRA_RDEPENDS += "amlx3sd-multiboot amlx3sd-rc-keymap"
# Grows the root file system to the end of the SD card or USB stick; slots: the boot menu does it.
MACHINE_EXTRA_RDEPENDS += "resizerootfs"
# Front display and LED; the modules bind only to their device tree nodes (Mutant Legend).
MACHINE_EXTRA_RDEPENDS += "amlx3sd-fp-led"
# Deep standby: the boot firmware of the GX boxes tried (Mutant Legend, Mecool KII Pro and
# KIII Pro) wakes them by the power key on the box only, not by the remote control, nor
# by the timer after a power off; the timer wakes them from suspend, but then tuner and
# decoder hang. enigma2.sh runs enigma2-deepstandby instead of /sbin/halt, the box stays
# on until the power key of the remote control or the next timer, and Enigma2 tells a
# timer wakeup by its wakeup window (timer wakeup mode 1).
MACHINE_EXTRA_RDEPENDS += "amlgx-deepstandby"
TIMERWAKEUP_MODE = "1"

# Scheduled TRIM can leave the boot SD busy after CMD38 and stall the root filesystem.
RDEPENDS:packagegroup-oea-distro-${DISTRO}:remove = "fstrim-cron fstrim-cron-vix fstrim-cron-spa fstrim-cron-obh"

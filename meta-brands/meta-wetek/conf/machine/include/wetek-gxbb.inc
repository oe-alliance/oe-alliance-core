# WeTek receivers with the Amlogic S905 (GXBB) on the mainline kernel.
#
# Kernel: Linux 7.3.4 with the LibreELEC Amlogic and DVB patch series
# (meson-drm, amvdec, meson-demux, Lima). The Amlogic vendor stack
# (amstream, libamcodec, Mali blobs) is not used.

MACHINE_BRAND = "WeTeK"
BRAND_OEM = "wetek"
DEFAULTTUNE = "aarch64"
# Not "aml..."/"meson...": Enigma2 takes such a SoC family for the Amlogic
# vendor kernel (AmlogicFamily: amhdmitx sysfs, numeric video policies).
# This box speaks the Dream API of /proc/stb and the DVB devices instead.
SOC_FAMILY = "gxbb"
MACHINEOVERRIDES =. "wetek-gxbb:"

require conf/machine/include/soc-family.inc
require conf/machine/include/arm/arch-armv8a.inc
require conf/machine/box-hardware.inc
include conf/machine/include/autoload-filesystems.inc

PREFERRED_PROVIDER_virtual/kernel = "linux-wetek"
PREFERRED_VERSION_linux-wetek = "7.3.4"
# Shown as driver date in Enigma2: date of the LibreELEC patch snapshot
# (scripts/sync-libreelec.sh), the drivers are part of the kernel.
WETEK_DRIVERSDATE = "20261205"
KERNEL_IMAGETYPE = "Image"
KERNEL_FILE = "kernel.bin"
ROOTFS_FILE = "rootfs.tar.bz2"
IMAGEDIR = "${MACHINE}"

# Mainline meson UART
SERIAL_CONSOLES = "115200;ttyAML0"

# Mali-450 through Lima (Mesa). The OSD is the primary DRM plane; /dev/fb0
# comes from the Enigma2 OSD client of meson-drm (meson_drm.e2osd).
PACKAGECONFIG:append:pn-mesa = " gallium lima"
MACHINE_EXTRA_RRECOMMENDS += "libgallium libegl-mesa libgles2-mesa libgbm"
# EGL, GLES and GBM come from Mesa here, not from a SoC vendor package
# (meta-oe mesa.bbappend)
MESA_SOC_GL = "0"
PREFERRED_PROVIDER_virtual/libgbm = "mesa"

# Video decoder (amvdec), demux (meson-demux) and DVB frontends. The frontend
# drivers are attached by meson_demux from the device tree.
MACHINE_EXTRA_RDEPENDS += "linux-firmware-amlogic-vdec"
KERNEL_MODULE_AUTOLOAD += "meson_demux meson-amvdec lima"

WETEK_GXBB_FEATURES = "alsa usbhost vfat ext2 serial mmc emmc HDMI fb hdmicec cec"
WETEK_GXBB_FEATURES += "wifi bluetooth skins1080 dvb-c"
# RetroArch on Lima through KMS/GBM: Enigma2 locks its OSD, RetroArch takes
# the display as DRM master, the E2 OSD client of meson-drm restores it
WETEK_GXBB_FEATURES += "retrogaming retrogaming-kms"
# Kodi on GBM/EGL (Lima) with V4L2 request decoding (stb-kodi-wetek)
WETEK_GXBB_FEATURES += "kodi22"
PREFERRED_PROVIDER_virtual/kodi = "stb-kodi-wetek"
PREFERRED_RPROVIDER_virtual-kodi = "stb-kodi-wetek"

# USB network: the out-of-tree vendor drivers of meta-oe build against
# STAGING_KERNEL_DIR (an in-tree kernel build) and predate Linux 7.3. They are
# skipped; wetek-netdrivers takes their names for the Enigma2 driver plugins
# and pulls the mainline modules and firmware for the same chips.
WETEK_VENDOR_NETDRIVERS = "ax88179-178a mt7601u mt7610u rt3070 rt3573 rt5572 rt8188fu rt8723a rt8723bs rt8814au rt8821cu rtk-btusb rtl8192cu rtl8192eu rtl8192fu rtl8852bu rtl8852cu rtl88x2bu rtl88xxau"
WETEK_NETDRIVER_SKIP = "the mainline kernel driver (wetek-netdrivers) is used on WeTek GXBB"
SKIP_RECIPE[ax88179-178a] = "${WETEK_NETDRIVER_SKIP}"
SKIP_RECIPE[mt7601u] = "${WETEK_NETDRIVER_SKIP}"
SKIP_RECIPE[mt7610u] = "${WETEK_NETDRIVER_SKIP}"
SKIP_RECIPE[rt3070] = "${WETEK_NETDRIVER_SKIP}"
SKIP_RECIPE[rt3573] = "${WETEK_NETDRIVER_SKIP}"
SKIP_RECIPE[rt5572] = "${WETEK_NETDRIVER_SKIP}"
SKIP_RECIPE[rt8188fu] = "${WETEK_NETDRIVER_SKIP}"
SKIP_RECIPE[rt8723a] = "${WETEK_NETDRIVER_SKIP}"
SKIP_RECIPE[rt8723bs] = "${WETEK_NETDRIVER_SKIP}"
SKIP_RECIPE[rt8814au] = "${WETEK_NETDRIVER_SKIP}"
SKIP_RECIPE[rt8821cu] = "${WETEK_NETDRIVER_SKIP}"
SKIP_RECIPE[rtk-btusb] = "${WETEK_NETDRIVER_SKIP}"
SKIP_RECIPE[rtl8192cu] = "${WETEK_NETDRIVER_SKIP}"
SKIP_RECIPE[rtl8192eu] = "${WETEK_NETDRIVER_SKIP}"
SKIP_RECIPE[rtl8192fu] = "${WETEK_NETDRIVER_SKIP}"
SKIP_RECIPE[rtl8852bu] = "${WETEK_NETDRIVER_SKIP}"
SKIP_RECIPE[rtl8852cu] = "${WETEK_NETDRIVER_SKIP}"
SKIP_RECIPE[rtl88x2bu] = "${WETEK_NETDRIVER_SKIP}"
SKIP_RECIPE[rtl88xxau] = "${WETEK_NETDRIVER_SKIP}"
MACHINE_EXTRA_RRECOMMENDS += "wetek-netdrivers"

DVBPROVIDER = "kernel"
DVBSKYPROVIDER = "kernel"

# Enigma2: video0/audio0 are the dreamvideo/dreamaudio devices of the kernel
# (decoded by wetek-dreamvideod/wetek-dreamaudiod, presented by the STC),
# /proc/stb comes from meson-drm and dreamvideo, the OSD is /dev/fb0.
EXTRA_OECONF:append:pn-enigma2 = " --with-alsa --with-alsacard=hw:0 --with-alsamixer=Master --with-fbdev=/dev/fb0"

IMAGE_FSTYPES = "tar.bz2"
IMAGE_ROOTFS_SIZE = "1048576"
IMAGE_OVERHEAD_FACTOR = "1.0"

WETEK_IMAGE_CLASS ?= "wetek-sdimage"
# bootm moves the kernel here: 2 MiB aligned, above hwrom (0..16 MiB) and
# below the BL31/BL32 reservations at 80 MiB (booti of the 2015 U-Boot
# would copy an Image with text_offset 0 into hwrom)
WETEK_KERNEL_LOADADDR = "0x1200000"
# Raw kernel partition p2 (kernel.bin), the same on SD card and eMMC
WETEK_KERNEL_PART_MIB = "32"
# Contiguous memory for the video decoder and the display (cma= of the boot
# scripts, settings.txt overrides it): HEVC in 2160p needs 1 GB
WETEK_CMA ?= "1024M"
# "1": the U-Boot of 2016 without cfgload and with a short limit for scripts
WETEK_UBOOT_2016 ?= "0"
# Boot script line of one box
WETEK_BOOT_SETUP ?= ""
# Multiboot: the boot partition holds the STARTUP files, Enigma2 picks the
# slots up from there (docs/RECOVERY.md)
MACHINE_EXTRA_RDEPENDS += "wetek-multiboot"
# The SD card image grows its root partition to the card size on the first boot
MACHINE_EXTRA_RRECOMMENDS += "wetek-resizerootfs"

# eMMC and SD card are system media: Enigma2 hides every mmcblk device from
# the device manager, formatting and slot creation (a partition table in
# sector 0 of the eMMC makes the receiver unbootable)
MTD_BLACK = "mmcblk"

# dwc2 misses device connects on runtime-suspended hubs (USB card readers)
MACHINE_EXTRA_RDEPENDS += "wetek-usb-power wetek-cpufreq"

# WLAN and Bluetooth over SDIO/UART: firmware and board NVRAM of LibreELEC.
# brcmfmac loads its vendor part (wcc for these chips) as a module of its own
MACHINE_EXTRA_RDEPENDS += "wetek-brcmfmac-firmware"
MACHINE_EXTRA_RRECOMMENDS += "kernel-module-brcmfmac kernel-module-brcmfmac-wcc kernel-module-hci-uart bluez5"

# Bluetooth as on the GTX Combo: wetek-btaddr gives the chip its address,
# BTDevicesManager pairs remotes and A2DP devices, dreamaudiod plays to
# bluez-alsa with the audio source bluetooth
MACHINE_EXTRA_RDEPENDS += "wetek-btaddr"
MACHINE_EXTRA_RRECOMMENDS += "enigma2-plugin-extensions-btdevicesmanager"

# Enigma2 audio: the dreamaudio decoder device (no DT node, so loaded by
# name) and the service that decodes for it
KERNEL_MODULE_AUTOLOAD += "snd-soc-meson-dreamaudio"
# Enigma2 video: the dreamvideo decoder device, also without a DT node
KERNEL_MODULE_AUTOLOAD += "meson-dreamvideo"
# Enigma2 USB tuners and SAT>IP clients: two vtuner devices whose
# frontends join adapter 0 behind the built-in tuner
KERNEL_MODULE_AUTOLOAD += "meson_vtuner"
MACHINE_EXTRA_RRECOMMENDS += "kernel-module-meson-vtuner"
# DVBSky and other USB tuners with their firmware
MACHINE_EXTRA_RDEPENDS += "wetek-dvb-usb"
MACHINE_EXTRA_RDEPENDS += "wetek-dreamaudiod wetek-dreamvideod wetek-rc-keymap wetek-ethaddr"
# Power LED: Enigma2 front panel patterns (on, blinking while recording, off =
# red in standby) through ledtrig-stbfp, the blinking switchable in the menu
KERNEL_MODULE_AUTOLOAD += "ledtrig-stbfp"
MACHINE_EXTRA_RDEPENDS += "kernel-module-ledtrig-stbfp"

# Deep standby as suspend to RAM, the RTC alarm from /proc/stb/fp/wakeup_time
# wakes the box for timers (enigma2.sh runs enigma2-deepstandby of wetek-deepstandby)
MACHINE_EXTRA_RDEPENDS += "wetek-deepstandby"

# Decoders of the infrared protocols, for remotes taught in the recovery
WETEK_IR_DECODERS = "kernel-module-ir-rc5-decoder kernel-module-ir-rc6-decoder kernel-module-ir-sony-decoder \
    kernel-module-ir-jvc-decoder kernel-module-ir-sanyo-decoder kernel-module-ir-sharp-decoder \
    kernel-module-ir-rcmm-decoder kernel-module-ir-xmp-decoder"
MACHINE_EXTRA_RRECOMMENDS += "${WETEK_IR_DECODERS}"

# Demux (it makes the DVB adapter of the decoder devices, with or without a
# tuner), IR receiver with NEC decoder and the kernel keymap of the box that
# wetek-rc-keymap replaces
MACHINE_EXTRA_RDEPENDS += " \
    kernel-module-meson-demux \
    kernel-module-meson-ir kernel-module-ir-nec-decoder kernel-module-${WETEK_RC_KEYMAP} \
"

# Chromium2 browser and HbbTV as on the GT (prebuilt archives), on Lima
# through an EGL layer of its own (recipes-browser/chromium2)
PREFERRED_VERSION_enigma2-plugin-extensions-chromium2 = "1.0+20261112"
PREFERRED_VERSION_enigma2-plugin-extensions-chromium2-hbbtv = "1.0+20261112"

# Hardware deinterlacer (meson-di, tests T0/T1), GPU, RTC for wakeup
MACHINE_EXTRA_RRECOMMENDS += "kernel-module-meson-di kernel-module-lima kernel-module-rtc-meson-vrtc"

# GStreamer (servicemp3/serviceapp): dvbmediasink writes to video0 and
# dreamaudio0 like on the GT. Only the video codecs dreamvideod decodes:
# on amvdec MPEG-1/2, H.264, HEVC, VC1, in software VP8 and VP9 (the GXBB
# has no decoder for them; VP9 in software is for YouTube up to 1440p). The
# audio ones are dreamaudiod's; what neither knows GStreamer decodes to PCM,
# WMA and ALAC with gst-libav (the ffmpeg libraries are in the image anyway).
MACHINE_EXTRA_RDEPENDS += "gstreamer1.0-plugin-dvbmediasink"
MACHINE_EXTRA_RRECOMMENDS += "gstreamer1.0-libav"
DVBMEDIASINK_CONFIG = "--with-pcm --with-multichannel-pcm --with-eac3 --with-dts --with-truehd --with-aac-loas --with-audio-device=/dev/dvb/adapter0/dreamaudio0 --with-h265 --with-wmv=no --with-vb6=no --with-vb8 --with-vb9 --with-spark=no --with-h263=no"

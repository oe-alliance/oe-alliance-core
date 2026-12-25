# WeTek receivers with the Amlogic AML8726-MX (Meson6: two Cortex-A9,
# Mali-400) on the Amlogic kernel 3.10 of LibreELEC.
#
# The hardware decoders (amports), the deinterlacer and the video layer of the
# vendor kernel are used, but nothing of its closed userspace and no closed
# kernel module: Enigma2 sees the same DVB devices and /proc/stb as on the
# Play2 (wetek-gxbb.inc).

MACHINE_BRAND = "WeTeK"
BRAND_OEM = "wetek"
DEFAULTTUNE ?= "cortexa9hf-neon"
# Not "aml..."/"meson...": Enigma2 takes such a SoC family for a box it has
# to drive through the sysfs files of the vendor. This one speaks the Dream
# API of /proc/stb and the DVB devices instead.
SOC_FAMILY = "m6"
MACHINEOVERRIDES =. "wetek-meson6:"

require conf/machine/include/soc-family.inc
require conf/machine/include/arm/armv7a/tune-cortexa9.inc
require conf/machine/box-hardware.inc
include conf/machine/include/autoload-filesystems.inc

PREFERRED_PROVIDER_virtual/kernel = "linux-wetekplay"
PREFERRED_VERSION_linux-wetekplay = "3.10.108"
# Shown as driver date in Enigma2: the drivers are part of the kernel
WETEK_DRIVERSDATE = "20261223"
KERNEL_FILE = "kernel.bin"
ROOTFS_FILE = "rootfs.tar.bz2"
IMAGEDIR = "${MACHINE}"

# Amlogic UART
SERIAL_CONSOLES = "115200;ttyS0"

# The SD card is the only medium of the system. Enigma2 hides it from the
# device manager, formatting and slot creation. The NAND flash with the old
# Android has no driver in the kernel.
MTD_BLACK = "mmcblk"

# Tuners (nimdetect finds AVL6211, CXD2837 and MN88436 modules)
MACHINE_EXTRA_RDEPENDS += "kernel-module-wetekplay wetekplay-firmware"
KERNEL_MODULE_AUTOLOAD += "wetekplay"
DVBPROVIDER = "kernel"
DVBSKYPROVIDER = "kernel"

# Enigma2 video and audio: the kernel has the decoder devices (dreamvideo,
# dreamaudio), these services feed the hardware decoder and the sound card
MACHINE_EXTRA_RDEPENDS += "wetekplay-dreamvideod wetekplay-dreamaudiod"
# Key codes of the remote
MACHINE_EXTRA_RDEPENDS += "wetekplay-amremote"
# Deep standby is /sbin/halt: the firmware sleeps until the RTC alarm the kernel
# sets from /proc/stb/fp/wakeup_time or the power key, then the box starts anew

# GStreamer (servicemp3/serviceapp): dvbmediasink writes to video0 and
# dreamaudio0. Video codecs of the Meson6: MPEG-1/2, MPEG-4 Part 2, H.264 and
# VC1 up to 1080p; no HEVC, VP8 or VP9. What neither service knows GStreamer
# decodes to PCM with gst-libav.
MACHINE_EXTRA_RDEPENDS += "gstreamer1.0-plugin-dvbmediasink"
MACHINE_EXTRA_RRECOMMENDS += "gstreamer1.0-libav"
DVBMEDIASINK_CONFIG = "--with-pcm --with-eac3 --with-dts --with-aac-loas --with-audio-device=/dev/dvb/adapter0/dreamaudio0 --with-h265=no --with-wmv=no --with-vb6=no --with-vb8=no --with-vb9=no --with-spark=no --with-h263=no"

# Mali-400 MP2 for Kodi, OpenGL ES 2.0 on the framebuffer. Lima needs a newer
# kernel, so this one has the library of ARM. Enigma2 does without.
PREFERRED_PROVIDER_virtual/egl = "wetekplay-mali"
PREFERRED_PROVIDER_virtual/libgles1 = "wetekplay-mali"
PREFERRED_PROVIDER_virtual/libgles2 = "wetekplay-mali"
KERNEL_MODULE_AUTOLOAD += "mali"
PREFERRED_PROVIDER_virtual/kodi = "stb-kodi-wetekplay"
PREFERRED_RPROVIDER_virtual-kodi = "stb-kodi-wetekplay"
# Kodi hands the video as PES to /dev/dvb/adapter0/video0, as dvbmediasink does
PACKAGECONFIG:pn-libstbplayer = "bcm-dvb"
# RetroArch opens the Mali library through its framebuffer window
RETROARCH_GLES_RDEPENDS = "wetekplay-mali"
# Chromium2: the 32-bit build (recipes-browser/chromium2-wetekplay)
PREFERRED_VERSION_enigma2-plugin-extensions-chromium2 = "1.0+20261225"
PREFERRED_VERSION_enigma2-plugin-extensions-chromium2-hbbtv = "1.0+20261225"

# AP6210 (BCM40181) WLAN/BT over SDIO/UART, WLAN with the dhd driver of the
# vendor kernel
MACHINE_EXTRA_RDEPENDS += "kernel-module-dhd wetekplay-wlan-firmware"
KERNEL_MODULE_AUTOLOAD += "dhd"
MACHINE_EXTRA_RDEPENDS += "wetekplay-bluetooth"
# BTDevicesManager pairs remotes and A2DP devices, dreamaudiod plays to
# bluez-alsa with the audio source bluetooth
MACHINE_EXTRA_RRECOMMENDS += "enigma2-plugin-extensions-btdevicesmanager"

# USB network: the vendor drivers of oe-alliance-drivers build with the
# backports in the kernel patches, except those of the RTL8852BU/CU, which
# need the channel switch interface of Linux 3.12
OPTIONAL_WIFI_PACKAGES:pn-network-usb-drivers-meta = ""

WETEK_MESON6_FEATURES = "alsa usbhost vfat ext2 serial mmc HDMI AV_JACK fb hdmicec cec"
WETEK_MESON6_FEATURES += "wifi bluetooth skins1080 dvb-c blindscan-dvbs nolcd mali kodi22 retrogaming"
# Blind scan of the AVL6211 with the Edision tool
VIRTUAL-RUNTIME_blindscan_dvbs = "wetek-blindscan"

EXTRA_OECONF:append:pn-enigma2 = " --with-alsa --with-alsacard=hw:0 --with-alsamixer=Master --with-fbdev=/dev/fb0"

IMAGE_FSTYPES = "tar.bz2"
IMAGE_ROOTFS_SIZE = "1048576"
IMAGE_OVERHEAD_FACTOR = "1.0"

# SD card image: the vendor U-Boot starts kernel.img of the first FAT
# partition by itself ("elecboot"), the initramfs in it picks the slot
WETEK_IMAGE_CLASS ?= "wetekplay-sdimage"
WETEKPLAY_KERNEL_LOADADDR = "0x80008000"
MACHINE_EXTRA_RDEPENDS += "wetekplay-multiboot"
# The SD card image grows its root partition to the card size on the first boot
MACHINE_EXTRA_RRECOMMENDS += "wetek-resizerootfs"

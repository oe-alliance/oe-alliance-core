# The Allwinner SD family: Enigma2 SD card images for Allwinner Android boxes on the mainline
# kernel. Shared by allwinnerh6 (H6), allwinnerh616 (H616/H618) and allwinnera523
# (A523/A527/T527/H728). Every machine of the family
# has the override "allwinnersd", so the allwinnersd recipes and the ":allwinnersd" settings of
# other layers serve it; what one SoC needs goes into its machine conf (override of the machine).
# The machine conf sets MACHINE_NAME, KERNEL_DEVICETREE, the box profiles and what depends on the
# SoC: WLAN of its boxes, video helpers, transcoding, deep standby.

# Kernel: Linux 7.3.4 with the LibreELEC Allwinner patch series (sun4i-drm with HDMI, Cedrus,
# the AC200 EPHY of the H6/H616 boxes), boot loader: U-Boot 2026.10 with TF-A 2.15. Android
# stays in the eMMC: the boot ROM starts the SD card first, nothing on the card writes to the
# eMMC (no stored U-Boot environment; Android is only read, from partitions set read-only).

MACHINE_BRAND = "Allwinner"
BRAND_OEM = "allwinner"
# Pictures of the box and its remote control: those of the box where remotes.xml has it
# (box-pictures of oe-alliance-remote), else a neutral remote control.
RCNAME = "allwinnersd"
UNIVERSAL_IMAGE = "1"

DEFAULTTUNE = "aarch64"
# Not "aml..."/"meson...": Enigma2 takes such a SoC family for the Amlogic vendor kernel.
SOC_FAMILY = "sun50i"
require conf/machine/include/soc-family.inc
require conf/machine/include/arm/arch-armv8a.inc
require conf/machine/box-hardware.inc

PREFERRED_PROVIDER_virtual/kernel = "linux-allwinner"
PREFERRED_VERSION_linux-allwinner = "7.3.4"
KERNEL_IMAGETYPE = "Image"
KERNEL_FILE = "kernel.bin"
ROOTFS_FILE = "rootfs.tar.bz2"
IMAGEDIR = "${MACHINE}"
SERIAL_CONSOLES = "115200;ttyS0"

# Box profiles (ALLWINNERSD_PROFILES of the machine): U-Boot defconfig
# allwinnersd_<profile>_defconfig (u-boot-allwinnersd). It sets DRAM and PMIC of the box in the
# SPL and, in preboot, the profile name and the device tree for the boot script. The image
# build writes one SD card image per profile, <image>-<profile>-sdcard.img.zip, with its boot
# loader at 8 KiB; all of them are also in profiles/<profile>/ on the boot partition. Device
# trees go to device_trees/ on the boot partition; dtb.img in the top
# folder of the partition overrides the one of the profile.
PREFERRED_PROVIDER_virtual/bootloader = "u-boot-allwinnersd"

# SD card image (classes/allwinnersd-images.bbclass): boot loader at 8 KiB, FAT boot partition,
# shared kernel with the boot menu (allwinnersd-initramfs), four slots on an ext4 partition,
# and the multiboot ZIP for ofgwrite. eMMC (Android) and the boot SD are both MMC disks:
# never offer them for recordings, never mount them automatically.
MTD_BLACK = "mmcblk"
IMAGE_FSTYPES = "tar.bz2"
ALLWINNERSD_IMAGE_CLASS = "allwinnersd-images"
# Kernel command line after console=ttyS0. No kernel text on HDMI (fbcon=map:9, as the Amlogic
# SD images): the boot menu draws there, then Enigma2 on /dev/fb0 (e2osd of sun4i-drm). Kernel
# messages stay on the serial console. No console blanking (it would blank the OSD), no cursor.
ALLWINNERSD_KERNEL_CMDLINE = "fbcon=map:9 consoleblank=0 vt.global_cursor_default=0 loglevel=4 video=HDMI-A-1:1920x1080@60"
# Boot menu slots for Enigma2 MultiBoot and ofgwrite.
MACHINE_EXTRA_RDEPENDS += "allwinnersd-multiboot"
# Grows the root file system to the end of the SD card or USB stick; slots: the boot menu does it.
MACHINE_EXTRA_RDEPENDS += "resizerootfs"

# GPU (Mali-T720 on the H6, Mali-G31 on the H616, Mali-G57 on the A523) through Panfrost. GLES for Enigma2 comes with
# 8.1; Mesa serves Kodi and RetroArch.
PACKAGECONFIG:append:pn-mesa = " gallium panfrost libclc"
MACHINE_EXTRA_RRECOMMENDS += "libgallium libegl-mesa libgles2-mesa libgbm"
# EGL, GLES and GBM come from Mesa here, not from a SoC vendor package (meta-oe mesa.bbappend)
MESA_SOC_GL = "0"
PREFERRED_PROVIDER_virtual/libgbm = "mesa"
MACHINE_EXTRA_RRECOMMENDS += "kernel-module-panfrost"

# LAN of the boxes: stmmac glue of the EMAC, the AC200 EPHY is built in. Stable MAC addresses
# for eth0 and wlan0 (allwinnersd-ethaddr).
MACHINE_EXTRA_RRECOMMENDS += "kernel-module-dwmac-sun8i"
MACHINE_EXTRA_RDEPENDS += "allwinnersd-ethaddr"
# Brand and model in Enigma2: those of the box the profile's device tree names, or of the
# box's own Android (read only from the eMMC) when it is another box (allwinnersd-boxinfo).
MACHINE_EXTRA_RDEPENDS += "allwinnersd-boxinfo"
# Remote control receiver (s_cir; the IR protocol decoders are built into the kernel) and the
# keymap of the original remote of the box profile (/etc/rc_keymaps/allwinnersd/<profile>.toml).
MACHINE_EXTRA_RDEPENDS += "allwinnersd-rc-keymap"

DVBPROVIDER = "kernel"
DVBSKYPROVIDER = "kernel"

# Live TV: demux, dvr, ca and vtuner devices of sunxi-swdemux (built in). USB tuners
# (DVBSky S960 etc.): mainline modules and the m88ds3103 firmware name, as amlgx-dvb-usb.
MACHINE_EXTRA_RDEPENDS += "allwinnersd-dvb-usb"
# USB serial card readers (FTDI, PL2303, CP210x, CH341) for the softcam
MACHINE_EXTRA_RRECOMMENDS += "kernel-module-ftdi-sio kernel-module-pl2303 kernel-module-cp210x kernel-module-ch341"

# USB network: the out-of-tree vendor drivers of meta-oe build against an in-tree kernel and
# predate Linux 7.3. They are skipped; allwinnersd-netdrivers takes their names for the
# Enigma2 driver plugins and pulls the mainline modules and firmware (as amlgx-netdrivers).
ALLWINNERSD_VENDOR_NETDRIVERS = "ax88179-178a mt7601u mt7610u rt3070 rt3573 rt5572 rt8188fu rt8723a rt8723bs rt8814au rt8821cu rtk-btusb rtl8192cu rtl8192eu rtl8192fu rtl8852bu rtl8852cu rtl88x2bu rtl88xxau"
ALLWINNERSD_NETDRIVER_SKIP = "the mainline kernel driver (allwinnersd-netdrivers) is used on allwinnersd"
SKIP_RECIPE[ax88179-178a] = "${ALLWINNERSD_NETDRIVER_SKIP}"
SKIP_RECIPE[mt7601u] = "${ALLWINNERSD_NETDRIVER_SKIP}"
SKIP_RECIPE[mt7610u] = "${ALLWINNERSD_NETDRIVER_SKIP}"
SKIP_RECIPE[rt3070] = "${ALLWINNERSD_NETDRIVER_SKIP}"
SKIP_RECIPE[rt3573] = "${ALLWINNERSD_NETDRIVER_SKIP}"
SKIP_RECIPE[rt5572] = "${ALLWINNERSD_NETDRIVER_SKIP}"
SKIP_RECIPE[rt8188fu] = "${ALLWINNERSD_NETDRIVER_SKIP}"
SKIP_RECIPE[rt8723a] = "${ALLWINNERSD_NETDRIVER_SKIP}"
SKIP_RECIPE[rt8723bs] = "${ALLWINNERSD_NETDRIVER_SKIP}"
SKIP_RECIPE[rt8814au] = "${ALLWINNERSD_NETDRIVER_SKIP}"
SKIP_RECIPE[rt8821cu] = "${ALLWINNERSD_NETDRIVER_SKIP}"
SKIP_RECIPE[rtk-btusb] = "${ALLWINNERSD_NETDRIVER_SKIP}"
SKIP_RECIPE[rtl8192cu] = "${ALLWINNERSD_NETDRIVER_SKIP}"
SKIP_RECIPE[rtl8192eu] = "${ALLWINNERSD_NETDRIVER_SKIP}"
SKIP_RECIPE[rtl8192fu] = "${ALLWINNERSD_NETDRIVER_SKIP}"
SKIP_RECIPE[rtl8852bu] = "${ALLWINNERSD_NETDRIVER_SKIP}"
SKIP_RECIPE[rtl8852cu] = "${ALLWINNERSD_NETDRIVER_SKIP}"
SKIP_RECIPE[rtl88x2bu] = "${ALLWINNERSD_NETDRIVER_SKIP}"
SKIP_RECIPE[rtl88xxau] = "${ALLWINNERSD_NETDRIVER_SKIP}"
MACHINE_EXTRA_RRECOMMENDS += "allwinnersd-netdrivers"

# Enigma2: OSD on /dev/fb0, volume on the ALSA Master of asound.conf (alsa-state), the
# softvol of the sunxi-hdmi card that dreamaudiod follows. By its ID: the H616 registers
# its analog codec as card 0, the H6 has HDMI only.
EXTRA_OECONF:append:pn-enigma2 = " --with-alsa --with-alsacard=hw:sunxihdmi --with-alsamixer=Master --with-fbdev=/dev/fb0"

# Audio: the DVB audio decoders /dev/dvb/adapter0/dreamaudioN (sunxi-dreamaudio), decoded by
# allwinnersd-dreamaudiod and played on the I2S of HDMI, paced by the DVB system time clock.
KERNEL_MODULE_AUTOLOAD += "snd-soc-sunxi-dreamaudio"
MACHINE_EXTRA_RDEPENDS += "allwinnersd-dreamaudiod"

# Video: the DVB video decoder /dev/dvb/adapter0/video0 (sun4i-dreamvideo), decoded by
# allwinnersd-dreamvideod on Cedrus, shown on a VI layer of the mixer. The machine adds the
# helpers of its SoC (VP9 decoder, deinterlacer), loaded before dreamvideod starts.
KERNEL_MODULE_AUTOLOAD += "sun4i-dreamvideo"
MACHINE_EXTRA_RDEPENDS += "allwinnersd-dreamvideod"

# GStreamer (servicemp3/serviceapp): dvbmediasink writes to video0 and dreamaudio0 as on the
# WeTek Play2. Only the video codecs dreamvideod decodes: on Cedrus MPEG-2, H.264, HEVC, VP8,
# VP9 (H6: Hantro G2), in software MPEG-4 Part 2. What dreamaudiod does not know GStreamer
# decodes to PCM with gst-libav.
MACHINE_EXTRA_RDEPENDS += "gstreamer1.0-plugin-dvbmediasink"
MACHINE_EXTRA_RRECOMMENDS += "gstreamer1.0-libav"
DVBMEDIASINK_CONFIG = "--with-pcm --with-multichannel-pcm --with-eac3 --with-dts --with-truehd --with-aac-loas --with-audio-device=/dev/dvb/adapter0/dreamaudio0 --with-h265 --with-wmv=no --with-vb6=no --with-vb8 --with-vb9 --with-spark=no --with-h263=no"

# 7segment: four digit front display (/dev/dbox/lcd0); inibt: BTDevicesManager.
MACHINE_FEATURES = "alsa ext2 serial usbhost vfat HDMI fb mmc skins1080 7segment hdmicec cec wifi bluetooth inibt wifiusbmodule"
# As on amlgx and the WeTek Play2: RetroArch on Panfrost through KMS/GBM (Enigma2 locks its OSD,
# RetroArch takes the display as DRM master, the e2osd client of sun4i-drm restores it), Kodi
# on GBM/EGL (Panfrost) with V4L2 request decoding (stb-kodi-allwinnersd,
# allwinnersd-kodi-ffmpeg), Chromium2 with the EGL layer for Mesa (recipes-browser/chromium2-allwinnersd).
MACHINE_FEATURES += "retrogaming retrogaming-kms kodi22"
PREFERRED_VERSION_enigma2-plugin-extensions-chromium2 = "1.0+20261112"
PREFERRED_VERSION_enigma2-plugin-extensions-chromium2-hbbtv = "1.0+20261112"
PREFERRED_PROVIDER_virtual/kodi = "stb-kodi-allwinnersd"
PREFERRED_RPROVIDER_virtual-kodi = "stb-kodi-allwinnersd"

# Front display and LED; the modules bind only to their device tree nodes.
MACHINE_EXTRA_RDEPENDS += "allwinnersd-fp-led"

# Scheduled TRIM can leave the boot SD busy after CMD38 and stall the root filesystem.
RDEPENDS:packagegroup-oea-distro-${DISTRO}:remove = "fstrim-cron fstrim-cron-vix fstrim-cron-spa fstrim-cron-obh"

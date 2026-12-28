# Drivers and userspace shared by the GT Combo (C20) and GTX Combo (C21), also used by
# the generic SD images (amlsd.inc). GTMEDIA_SOC_INCLUDE: SoC family include.
GTMEDIA_SOC_INCLUDE ?= "gtmedia-sm1.inc"
require conf/machine/include/${GTMEDIA_SOC_INCLUDE}
MACHINEOVERRIDES =. "gtmedia-combo:"

PREFERRED_PROVIDER_virtual/kernel = "linux-gtx"
PREFERRED_VERSION_linux-gtx = "5.15.196"
PREFERRED_PROVIDER_virtual/egl = "gtx-mali-fbdev"
PREFERRED_PROVIDER_virtual/libgles2 = "gtx-mali-fbdev"
RETROARCH_GLES_RDEPENDS = "gtx-mali-fbdev"
SERIAL_CONSOLES = "115200;ttyS0"

GTMEDIA_COMBO_FEATURES = "7segment alsa ext2 serial usbhost vfat AV_JACK HDMI fb mmc skins1080 ${E2EGL_WQHD_FEATURE}"
GTMEDIA_COMBO_FEATURES += "${E2EGL_MACHINE_FEATURE} mali hdmicec cec dvb-c wifi bluetooth inibt"
GTMEDIA_COMBO_FEATURES += "alsa-utils alsamixer pulseaudio sbc nogamma multitranscoding blindscan-dvbs"
GTMEDIA_COMBO_FEATURES += "retrogaming kodi22 hbbtv2 wifiusbmodule"
PREFERRED_PROVIDER_virtual/kodi = "stb-kodi-gtxcombo"
PREFERRED_RPROVIDER_virtual-kodi = "stb-kodi-gtxcombo"
PREFERRED_VERSION_enigma2-plugin-extensions-chromium2 = "1.0+20261112"
PREFERRED_VERSION_enigma2-plugin-extensions-chromium2-hbbtv = "1.0+20261112"
VIRTUAL-RUNTIME_blindscan_dvbs = "blindscan-s2"
DVBSKYPROVIDER = "kernel"

MACHINE_EXTRA_RDEPENDS += "gtx-media-modules gtx-dvb-frontends kernel-module-amsmc"
# Grows the root file system to the end of the SD card or USB stick; slots: the boot menu does it.
MACHINE_EXTRA_RDEPENDS += "resizerootfs"
KERNEL_MODULE_AUTOLOAD += "amsmc"
MACHINE_EXTRA_RRECOMMENDS += "gtx-unisoc bluez5 kernel-module-hci-uart enigma2-plugin-extensions-btdevicesmanager"
MACHINE_EXTRA_RRECOMMENDS += "gtx-mali-fbdev gtx-mosaic gtx-player-video enigma2-plugin-extensions-quadpip"
MACHINE_EXTRA_RRECOMMENDS += "gtx-vtuner satipclient gstreamer1.0-plugin-dvbmediasink enigma2-plugin-systemplugins-serviceapp"
# The kernel builds autofs as a module, and the autofs init script only loads it: without
# it network shares (cifs, nfs with autofs) were enabled but never mounted.
MACHINE_EXTRA_RRECOMMENDS += "kernel-module-autofs4"
# oea-wifi-driver searches the layers; both machines use the defconfig from the kernel Git.
INTREE_WIFI:append:gtmedia-combo = " mt7601u mt76x0u rt2800usb rtl8192cu rtl8xxxu"

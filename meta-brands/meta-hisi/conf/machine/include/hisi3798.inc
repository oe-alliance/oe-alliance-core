# Hi3798: four Cortex-A53, used in 32 bit mode as in the SDK. The file of the chip sets SOC_FAMILY first.
# The same tune as the other Hi3798 receivers: they share the package feed.
DEFAULTTUNE = "cortexa15hf-neon-vfpv4"
require conf/machine/include/arm/armv7a/tune-cortexa15.inc
include conf/machine/include/autoload-filesystems.inc
require conf/machine/include/soc-family.inc
require conf/machine/box-hardware.inc

PREFERRED_PROVIDER_virtual/kernel = "linux-hisi"
PREFERRED_VERSION_linux-hisi = "4.4.35"
KERNEL_IMAGETYPE = "zImage"
KERNEL_DEVICETREE = "${@d.getVar('SOC_FAMILY').replace('hisi', 'hi')}.dtb"
KERNEL_FILE = "kernel.bin"
ROOTFS_FILE = "rootfs.tar.bz2"
IMAGEDIR = "${MACHINE}"

SERIAL_CONSOLES = "115200;ttyAMA0"
MACHINE_FEATURES = "alsa ext2 serial usbhost vfat mmc HDMI hdmicec skins1080 skins1440 switchoff"
# the kernel has no rtc device
MACHINE_FEATURES_OPTED_OUT = "rtc"

# GPU: the library excludes automatic dependencies
PREFERRED_PROVIDER_virtual/egl = "hisi-mali"
PREFERRED_PROVIDER_virtual/libgles1 = "hisi-mali"
PREFERRED_PROVIDER_virtual/libgles2 = "hisi-mali"
PREFERRED_PROVIDER_virtual/kodi = "stb-kodi-${MACHINE}"
KODI_VISUALIZATION_GLES_RDEPENDS = "hisi-mali"
RETROARCH_GLES_RDEPENDS = "hisi-mali"

# hisi-mali and the sound card HISI-AIAO: Kodi, RetroArch and Chromium 2 from the feed
MACHINE_FEATURES += "kodi22 retrogaming retrogaming-hisi4k hisichromium"
# the recipes of this layer, also next to recipes of the same name in meta-local
PREFERRED_VERSION_enigma2-plugin-extensions-chromium2 = "1.0+20261226"
PREFERRED_VERSION_enigma2-plugin-extensions-chromium2-hbbtv = "1.0+20261226"

# Enigma2: menu through the framebuffer of the SDK, no closed acceleration library
EXTRA_OECONF:append:pn-enigma2 = " --with-lcddev=/dev/null --with-alphablendingacceleration=always \
    --with-blitaccelerationthreshold=250 --with-fillaccelerationthreshold=190000"
# hisi-reader decodes the formats without hardware decoder by FFmpeg
DVBMEDIASINK_CONFIG = "--with-software-codecs --with-lpcm=no --with-wma --with-wmv --with-pcm --with-dts --with-eac3 --with-truehd --with-h265 --with-vb6 --with-vb8 --with-vb9 --with-avs --with-spark --with-aac-loas"
DVBPROVIDER = "kernel"
DVBSKYPROVIDER = "kernel"
MACHINE_EXTRA_RRECOMMENDS += "gstreamer1.0-plugin-dvbmediasink gstreamer1.0-libav gstreamer1.0-plugins-ugly-realmedia gstreamer1.0-plugins-ugly-dvdlpcmdec"

# Generic Enigma2 SD card / USB stick image for Amlogic Android boxes (amlx3sd: S905X3,
# amlx4sd: S905X4). The image starts through the vendor U-Boot (aml_autoscript in update
# mode). Android stays untouched in the eMMC. Enigma2 cannot be installed into the eMMC:
# the SD initramfs marks every eMMC block device read-only before Enigma2 starts.
#
# The machine file sets GTMEDIA_SOC_INCLUDE (SoC family) before it requires this file.
# Recipes shared by all SD machines use the override "amlsd".

# Shares kernel, Mali, decoder modules and Enigma2 media glue with the GT Combo.
require conf/machine/include/gtmedia-combo.inc
MACHINEOVERRIDES =. "amlsd:"
GTMEDIA_KERNEL_BRANCH = "${PREFERRED_VERSION_linux-gtx}-gtcombo"
# gtmedia-meson64.inc sets the GTMedia brand; BRAND_OEM stays for the shared recipes.
MACHINE_BRAND = "Amlogic"
# A generic image for boxes of many makers: show Amlogic as the build brand
# ("brand" in enigma.info) without changing BRAND_OEM for the shared recipes.
BRAND_OEM:pn-enigma-info = "amlogic"

# No smartcard reader. The GT Combo tuner module is replaced by amlx3sd-dvb: dvb_meson
# for boxes whose DT enables a tuner (Mecool K5); USB tuners are in amlx3sd-dvb-usb.
MACHINE_EXTRA_RDEPENDS:remove = "gtx-dvb-frontends kernel-module-amsmc"
KERNEL_MODULE_AUTOLOAD:remove = "amsmc"
# gtx-unisoc (Unisoc UWE5621 WLAN/BT, Octagon Spirit) stays in: its amlx3sd-unisoc
# init script exits on boxes without that SDIO card and loads no modules there.

# eMMC (Android) and the boot SD are both MMC disks: never offer them for recordings.
MTD_BLACK = "mmcblk"
IMAGE_FSTYPES = "tar.bz2"
GTMEDIA_IMAGE_CLASS = "amlx3sd-images"
# The boot script reads the boot image (kernel + initramfs) to this address. It must be
# free RAM in the vendor U-Boot: on SM1 the secure monitor holds 0x05000000-0x053fffff,
# on G12A (S905X2) 0x05000000-0x073fffff, ramoops follows up to 0x074fffff. The G12A
# U-Boot also refuses the image at 0x10000000 ("Sig Check 665"), 0x08000000 starts.
AMLSD_BOOT_LOADADDR ?= "0x08000000"
# Volume label prefix of the SD partitions: <prefix>BOOT, <prefix>DATA, <prefix>BACK.
# The boot partition is found by any AMLX<digit>BOOT label, so older cards still work.
AMLSD_LABEL ?= "AMLX3"

# GT Combo features without DVB-C/S2 tuners, CI and internal eMMC. 7segment: four digit
# displays (Octagon Spirit, /dev/dbox/lcd0, amlx3sd-fp-led); Enigma2 shows no display
# settings on boxes without /dev/dbox/lcd0.
MACHINE_FEATURES = "alsa ext2 serial usbhost vfat HDMI fb mmc skins1080 ${E2EGL_WQHD_FEATURE} 7segment \
    ${E2EGL_MACHINE_FEATURE} mali hdmicec cec wifi bluetooth inibt \
    alsa-utils alsamixer pulseaudio sbc nogamma multitranscoding \
    retrogaming kodi22 hbbtv2 wifiusbmodule"

MACHINE_EXTRA_RDEPENDS += "amlx3sd-multiboot amlx3sd-rc-keymap amlx3sd-dvb amlx3sd-fp-led amlx3sd-ir-wakeup amlx3sd-bluetooth amlx3sd-mt7668-wifi"
# Montage M88RS6060 (Starsat SR-X77): the driver is in amlx3sd-dvb, this is its firmware.
MACHINE_EXTRA_RDEPENDS += "gtx-sat-firmware"
# Realtek RTL8723DS (SDIO WLAN), e.g. Beacon UCA-BI60R: udev loads the module only where the
# card is. Its Bluetooth is in amlx4sd-rtl8822cs-bt. The recipe name for the same reason as
# rtl88x2cs in amlx4sd.conf.
MACHINE_EXTRA_RRECOMMENDS += "rt8723ds"
# Realtek RTL8189FS/RTL8189FTV (SDIO WLAN, no Bluetooth), e.g. Mutant Legend (S905X):
# udev loads the module only where the card is. The recipe name as for rt8723ds.
MACHINE_EXTRA_RRECOMMENDS += "rtl8189fs"
# Qualcomm QCA9377 (SDIO 0271:0701, ath10k_sdio), as on amlgxlsd (Mecool KII Pro): udev
# loads the module only where the card is; the firmware is in linux-firmware.
MACHINE_EXTRA_RRECOMMENDS += "kernel-module-ath10k-sdio linux-firmware-ath10k-qca9377"
# Video decoder: the box's signed firmware goes through the BL32 (OP-TEE), see
# amlx3sd-vdec-tee. Without it no picture and no boot logo (Mecool KM1).
MACHINE_EXTRA_RDEPENDS += "amlx3sd-vdec-tee"
# Deep standby: secondary cores off (PSCI) and the timer wake-up time to the vRTC,
# as on the GT Combo. Without it the BL30 of the Octagon Spirit hangs and nothing wakes it.
MACHINE_EXTRA_RDEPENDS += "gtcombo-rtc-wakeup"

# Scheduled TRIM can leave the boot SD busy after CMD38 and stall the root filesystem.
RDEPENDS:packagegroup-oea-distro-${DISTRO}:remove = "fstrim-cron fstrim-cron-vix fstrim-cron-spa fstrim-cron-obh"

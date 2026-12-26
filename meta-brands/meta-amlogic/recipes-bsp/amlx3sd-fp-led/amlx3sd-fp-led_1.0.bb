SUMMARY = "Front panel LED and display of amlx3sd boxes for Enigma2"
DESCRIPTION = "amlx3sd_fp_led.ko drives an RGB front LED on three PWM outputs \
(Mecool KM1), on GPIOs (Octagon Spirit: red and blue) or on an FD650 (Amiko A5 Combo) and offers /proc/stb/fp/led_color, \
led_brightness, led_blink and led_fade, the interface of Enigma2's FrontPanelLed. \
amlx3sd_fd650.ko drives a four digit FD650 (Octagon Spirit) or HT1628 display (HS86 Pro 16, \
Mutant Legend on amlgxlsd) \
as /dev/dbox/lcd0. \
They bind to the device tree nodes oe-alliance,amlx3sd-rgb-led and \
oe-alliance,amlx3sd-fd650 or -ht1628, so boards without them never load them."
LICENSE = "GPL-2.0-only"
LIC_FILES_CHKSUM = "file://amlx3sd_fp_led.c;beginline=1;endline=1;md5=50d2ba0afecd20f74c12a4bdbcfcfe61"
COMPATIBLE_MACHINE = "^(amlsd|amlgx)$"
PR = "r11"

SRC_URI = "file://amlx3sd_fp_led.c file://amlx3sd_fd650.c file://Makefile"
S = "${UNPACKDIR}"

inherit module

MAKE_TARGETS = "modules"
EXTRA_OEMAKE += "-C ${STAGING_KERNEL_DIR} M=${S}"

# Kbuild leaves its module list next to the module, as in amlx3sd-dvb.
FILES:${PN} += "${nonarch_base_libdir}/modules/${KERNEL_VERSION}/extra/modules.order.*"

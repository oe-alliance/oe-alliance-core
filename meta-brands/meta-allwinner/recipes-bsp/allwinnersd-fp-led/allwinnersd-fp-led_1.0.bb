SUMMARY = "Front panel LED and display of allwinnersd boxes for Enigma2"
DESCRIPTION = "The front panel drivers of the Amlogic SD images (amlx3sd-fp-led of \
meta-amlogic, same sources): amlx3sd_fp_led.ko drives a front LED on GPIOs (Maxytec \
Infinity Dark: red and blue) and offers /proc/stb/fp/led_color, led_brightness, \
led_blink and led_fade for Enigma2's FrontPanelLed; amlx3sd_fd650.ko drives a four \
digit FD650/FD655 or HT1628 display (Infinity Dark: sm1628c, Mutant XtreamZ and Axas A1: FD655) \
as /dev/dbox/lcd0. \
They bind to the device tree nodes oe-alliance,amlx3sd-rgb-led and \
oe-alliance,amlx3sd-fd650 or -ht1628, so boards without them never load them. \
allwinnersd-fp-symbols lights the HDMI, PVR and BT symbols of the display \
(Infinity Dark) from udev events: a monitor on HDMI, a disk to record on, a \
Bluetooth device connected; on a panel with two WLAN symbols (X96Q Pro+) one goes out \
while the signal is weak."
LICENSE = "GPL-2.0-only"
LIC_FILES_CHKSUM = "file://amlx3sd_fp_led.c;beginline=1;endline=1;md5=50d2ba0afecd20f74c12a4bdbcfcfe61"
COMPATIBLE_MACHINE = "^allwinnersd$"

SRC_URI = "file://amlx3sd_fp_led.c file://amlx3sd_fd650.c file://Makefile \
    file://allwinnersd-fp-symbols file://zz-allwinnersd-fp-symbols.rules"
# r7: two WLAN symbols: both for a good signal, one alone for a weak one
PR = "r7"
S = "${UNPACKDIR}"

inherit module

MAKE_TARGETS = "modules"
EXTRA_OEMAKE += "-C ${STAGING_KERNEL_DIR} M=${S}"

# after automount.rules (mount.sh), see the rule
do_install:append() {
    install -Dm0755 ${S}/allwinnersd-fp-symbols ${D}${sbindir}/allwinnersd-fp-symbols
    install -Dm0644 ${S}/zz-allwinnersd-fp-symbols.rules ${D}${sysconfdir}/udev/rules.d/zz-allwinnersd-fp-symbols.rules
}

FILES:${PN} += "${nonarch_base_libdir}/modules/${KERNEL_VERSION}/extra/modules.order.* \
    ${sbindir}/allwinnersd-fp-symbols ${sysconfdir}/udev/rules.d/zz-allwinnersd-fp-symbols.rules"

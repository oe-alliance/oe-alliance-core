SUMMARY = "Deep standby of Enigma2 with wakeup by remote and timer on allwinnersd boxes"
DESCRIPTION = "Enigma2 goes to deep standby by powering off; crust (crust-allwinnersd, \
H6) or BL31 (tf-a-allwinnersd, H616 and A523) keeps the PMIC on and starts the box again on a power \
key of the remote or on the RTC alarm. allwinnersd_wakeup.ko offers /proc/stb/fp/wakeup_time and was_timer_wakeup: on \
power off it sets the RTC alarm to the next timer of Enigma2, after the start it tells \
whether the alarm woke the box. /proc/stb/fp/rtc lets Enigma2 set the RTC, which has no \
battery; power off and restart set it to the system time as well. Its parameter ir_power_keys puts up to four more power \
keys of the remote (NEC frames) into the RTC for crust and BL31; allwinnersd-ir-keymap \
sends them. Nothing is written to the eMMC."
LICENSE = "GPL-2.0-only"
LIC_FILES_CHKSUM = "file://allwinnersd_wakeup.c;beginline=1;endline=1;md5=fcab174c20ea2e2bc0be64b493708266"
COMPATIBLE_MACHINE = "^allwinnerh6$|^allwinnerh616$|^allwinnera523$"
# r2: also the H616, where BL31 waits for the keys and the alarm
# r3: the A523 too, with BL31 as on the H616
PR = "r3"

SRC_URI = "file://allwinnersd_wakeup.c file://Makefile"
S = "${UNPACKDIR}"

inherit module

MAKE_TARGETS = "modules"
EXTRA_OEMAKE += "-C ${STAGING_KERNEL_DIR} M=${S}"

FILES:${PN} += "${nonarch_base_libdir}/modules/${KERNEL_VERSION}/extra/modules.order.*"

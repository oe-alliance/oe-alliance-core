SUMMARY = "amlx3sd remote control: loads the keymap taught on the box in every slot"
LICENSE = "GPL-3.0-only"
LIC_FILES_CHKSUM = "file://${COMMON_LICENSE_DIR}/GPL-3.0-only;md5=c79ff39f19dfec6d293b95dea7b07891"
# SD images on the vendor kernel (amlsd) and on the mainline kernel (amlgx)
COMPATIBLE_MACHINE = "^(amlsd|amlgx)$"
PACKAGE_ARCH = "${MACHINE_ARCH}"
PR = "r1"

SRC_URI = "file://amlx3sd-ir-keymap file://81-amlx3sd-remote.rules"
S = "${UNPACKDIR}"

do_install() {
    install -Dm0755 ${S}/amlx3sd-ir-keymap ${D}${sbindir}/amlx3sd-ir-keymap
    install -Dm0644 ${S}/81-amlx3sd-remote.rules ${D}${sysconfdir}/udev/rules.d/81-amlx3sd-remote.rules
}

# amlx3sd-ir-wakeup: KEY_POWER of the keymap also wakes the box from power off.
RDEPENDS:${PN} = "ir-keytable kernel-module-meson-ir amlx3sd-ir-wakeup \
    kernel-module-ir-nec-decoder kernel-module-ir-rc5-decoder kernel-module-ir-rc6-decoder \
    kernel-module-ir-sony-decoder kernel-module-ir-jvc-decoder kernel-module-ir-sanyo-decoder \
    kernel-module-ir-sharp-decoder kernel-module-ir-rcmm-decoder kernel-module-ir-xmp-decoder"
# Mainline kernel (amlgx): no BL30 manager in its device trees, amlx3sd-ir-wakeup is built for
# the vendor kernel.
RDEPENDS:${PN}:remove:amlgx = "amlx3sd-ir-wakeup"

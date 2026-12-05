inherit module

# Both handsets use NEC power scancode 0x0311. The other keys are board-specific.
SRC_URI += "file://gtx-ir-wake.c file://Makefile file://${MACHINE}.toml file://81-gtx-remote.rules file://gtx-ir-keymap"
S = "${UNPACKDIR}"

RDEPENDS:${PN} += "ir-keytable kernel-module-meson-ir kernel-module-ir-nec-decoder kernel-module-gtx-ir-wake"
KERNEL_MODULE_AUTOLOAD += "gtx-ir-wake"
FILES:${PN} += "${nonarch_base_libdir}/modules/${KERNEL_VERSION}/extra/modules.order.*"
FILES:${PN} += "${sbindir}/gtx-ir-keymap ${sysconfdir}/rc_keymaps/${MACHINE}.toml ${sysconfdir}/udev/rules.d/81-gtx-remote.rules"

do_install:append() {
    install -Dm0755 ${S}/gtx-ir-keymap ${D}${sbindir}/gtx-ir-keymap
    sed -i 's/@KEYMAP@/${MACHINE}/g' ${D}${sbindir}/gtx-ir-keymap
    install -Dm0644 ${S}/${MACHINE}.toml ${D}${sysconfdir}/rc_keymaps/${MACHINE}.toml
    install -Dm0644 ${S}/81-gtx-remote.rules ${D}${sysconfdir}/udev/rules.d/81-gtx-remote.rules
}

SUMMARY = "Enigma2 keymap for the WeTek remotes"
DESCRIPTION = "Loads the Enigma2 key codes for the remote of the box (Play2, Hub) with ir-keytable instead of the Kodi layout of the kernel keymap, and moves the IR interrupt off CPU 0 so that the raw NEC decoder does not lose key presses."
LICENSE = "MIT"
LIC_FILES_CHKSUM = "file://${COMMON_LICENSE_DIR}/MIT;md5=0835ade698e0bcf8506ecda2f7b4f302"

COMPATIBLE_MACHINE = "^wetek-gxbb$"
PACKAGE_ARCH = "${MACHINE_ARCH}"
PR = "r2"
INHIBIT_DEFAULT_DEPS = True

WETEK_RC_TOML = "wetek-play2-e2.toml"
WETEK_RC_TOML:wetekhub = "wetek-hub-e2.toml"

SRC_URI = "file://${WETEK_RC_TOML} file://71-wetek-rc-keymap.rules file://wetek-ir-keymap"
S = "${UNPACKDIR}"

do_install() {
    install -d ${D}${sysconfdir}/rc_keymaps ${D}${nonarch_base_libdir}/udev/rules.d
    install -m 0644 ${S}/${WETEK_RC_TOML} ${D}${sysconfdir}/rc_keymaps/
    install -m 0644 ${S}/71-wetek-rc-keymap.rules ${D}${nonarch_base_libdir}/udev/rules.d/
    install -Dm 0755 ${S}/wetek-ir-keymap ${D}${sbindir}/wetek-ir-keymap
    sed -i "s/@TOML@/${WETEK_RC_TOML}/" ${D}${sbindir}/wetek-ir-keymap
}

FILES:${PN} = "${sysconfdir}/rc_keymaps ${nonarch_base_libdir}/udev/rules.d ${sbindir}/wetek-ir-keymap"
RDEPENDS:${PN} = "ir-keytable util-linux-blkid kernel-module-meson-ir kernel-module-ir-nec-decoder"

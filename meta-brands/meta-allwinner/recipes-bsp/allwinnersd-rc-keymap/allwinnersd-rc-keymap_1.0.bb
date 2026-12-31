SUMMARY = "allwinnersd remote control: the keymap of the original remote of the box profile"
LICENSE = "GPL-3.0-only"
LIC_FILES_CHKSUM = "file://${COMMON_LICENSE_DIR}/GPL-3.0-only;md5=c79ff39f19dfec6d293b95dea7b07891"
COMPATIBLE_MACHINE = "^allwinnersd$"
PACKAGE_ARCH = "${MACHINE_ARCH}"
# r1: the power keys of the keymap in use go to the RTC for the wakeup, not only taught ones
# r2: the Axas A1 HD 4K
# r3: the T95 Max
# r4: the X96Q with LPDDR3
# r5: X96Q and X96Q Pro, the same remote; x96q-lpddr3 was the Pro on the first cards
# r6: the Transpeed 8K618-T, whose Android has the remote of the X96Q first
# r7: the X96Q Pro+, the same remote again
PR = "r7"

# One keymap per box profile (ALLWINNERSD_PROFILES), named after it.
SRC_URI = "file://allwinnersd-ir-keymap file://81-allwinnersd-remote.rules \
    file://infinity-dark.toml file://mutant-xtreamz.toml file://axas-a1.toml \
    file://t95-max.toml file://x96q-pro.toml"
S = "${UNPACKDIR}"

do_install() {
    install -Dm0755 ${S}/allwinnersd-ir-keymap ${D}${sbindir}/allwinnersd-ir-keymap
    install -Dm0644 ${S}/81-allwinnersd-remote.rules ${D}${sysconfdir}/udev/rules.d/81-allwinnersd-remote.rules
    install -d ${D}${sysconfdir}/rc_keymaps/allwinnersd
    install -m0644 ${S}/*.toml ${D}${sysconfdir}/rc_keymaps/allwinnersd/
    for profile in x96q x96q-lpddr3 transpeed-8k618-t x96q-pro-plus; do
        ln -s x96q-pro.toml ${D}${sysconfdir}/rc_keymaps/allwinnersd/$profile.toml
    done
}

# The IR protocol decoders are built into the kernel.
RDEPENDS:${PN} = "ir-keytable kernel-module-sunxi-cir"

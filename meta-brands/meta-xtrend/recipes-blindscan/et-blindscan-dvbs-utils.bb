SUMMARY = "Utils for DVB-S blindscan"
SECTION = "base"
PRIORITY = "optional"
require conf/license/license-close.inc

PACKAGE_ARCH = "${MACHINE_ARCH}"

SRC_URI = "file://avl_xtrend_blindscan"

PV = "1.1"
PR = "r5"

S = "${UNPACKDIR}"

do_install() {
    install -d "${D}/${bindir}"
    install -m 0755 "${S}/avl_xtrend_blindscan" "${D}/${bindir}"
}

do_prepare_recipe_sysroot[noexec] = True
INHIBIT_PACKAGE_STRIP = True
INHIBIT_PACKAGE_DEBUG_SPLIT = True
do_compile[noexec] = True
deltask do_populate_sysroot

INSANE_SKIP = "32bit-time"

INSANE_SKIP:${PN} += "ldflags"

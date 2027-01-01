SUMMARY = "blindscan for Octagon Model ${SOC_FAMILY}"
SECTION = "base"
PRIORITY = "optional"
require conf/license/license-close.inc
PACKAGE_ARCH = "${MACHINE_ARCH}"

COMPATIBLE_MACHINE = "sfx6008"

SRCDATE = "20220305"

PV = "${SRCDATE}"
PR = "r0"

SRC_URI  = "https://source.mynonpublic.com/octagon/octagon-${SOC_FAMILY}-blindscan-${SRCDATE}.zip"

S = "${UNPACKDIR}"

do_install() {
    install -d ${D}${bindir}
    install -m 0755 ${S}/octagon-blindscan ${D}/${bindir}
}

do_package_qa() {
}

FILES:${PN}  = "${bindir}/octagon-blindscan"

SRC_URI[md5sum] = "5c05940bc66cc371bdaef515a25fa005"
SRC_URI[sha256sum] = "4263bd7d0ed3ce0ecb66f3d1db9cb5cdfe40c454ad863adc040bac1ee17af9de"

do_prepare_recipe_sysroot[noexec] = True
INHIBIT_PACKAGE_STRIP = True
INHIBIT_PACKAGE_DEBUG_SPLIT = True
do_compile[noexec] = True
deltask do_populate_sysroot

INSANE_SKIP = "32bit-time"

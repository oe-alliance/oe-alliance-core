SUMMARY = "blindscan for Uclan Model ${SOC_FAMILY}"
SECTION = "base"
PRIORITY = "optional"
require conf/license/license-close.inc
PACKAGE_ARCH = "${MACHINE_ARCH}"

COMPATIBLE_MACHINE = "ustym4ks2ottx"

SRCDATE = "20230217"

PV = "${SRCDATE}"
PR = "r0"

SRC_URI  = "https://source.mynonpublic.com/uclan/uclan-${SOC_FAMILY}-blindscan-${SRCDATE}.zip"

S = "${UNPACKDIR}"

do_install() {
    install -d ${D}${bindir}
    install -m 0755 ${S}/uclan-blindscan ${D}/${bindir}
}

do_package_qa() {
}

FILES:${PN}  = "${bindir}/uclan-blindscan"

SRC_URI[md5sum] = "f02887e83991ea61ca63e4eb6ae1787a"
SRC_URI[sha256sum] = "c628e088e0547d8b81b39347df3c5b3347110aaba69242fb444b79e12953f7c8"

do_prepare_recipe_sysroot[noexec] = True
INHIBIT_PACKAGE_STRIP = True
INHIBIT_PACKAGE_DEBUG_SPLIT = True
do_compile[noexec] = True
deltask do_populate_sysroot

INSANE_SKIP = "32bit-time"

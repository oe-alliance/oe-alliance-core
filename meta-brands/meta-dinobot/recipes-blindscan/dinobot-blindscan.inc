SUMMARY = "blindscan for dinobot"
SECTION = "base"
PRIORITY = "optional"
require conf/license/license-close.inc

PV = "${SRCDATE}"
PR = "r0"

SRC_URI  = "https://source.mynonpublic.com/dinobot/dinobot-blindscan-${SRCDATE}-${MACHINE}.tar.gz"

S = "${UNPACKDIR}"

do_install() {
    install -d ${D}${bindir}
    install -m 0755 ${S}/dinobot-blindscan ${D}/${bindir}
}

do_package_qa() {
}

FILES:${PN}  = "${bindir}/dinobot-blindscan"

do_prepare_recipe_sysroot[noexec] = True
INHIBIT_PACKAGE_STRIP = True
INHIBIT_PACKAGE_DEBUG_SPLIT = True
do_compile[noexec] = True
deltask do_populate_sysroot

INSANE_SKIP = "32bit-time"

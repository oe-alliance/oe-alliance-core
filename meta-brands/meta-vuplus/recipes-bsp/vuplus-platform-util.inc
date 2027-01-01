SUMMARY = "Platform Util drivers for ${MACHINE}"
SECTION = "base"
PRIORITY = "required"
PACKAGE_ARCH := "${MACHINEBUILD}"
require conf/license/license-close.inc

RDEPENDS:${PN} += "gptfdisk"
# The 4K receivers of this file; the init script loads it.
RRECOMMENDS:${PN} += "${@'truehd-hbr' if d.getVar('MACHINEBUILD').startswith('vu') and '4k' in d.getVar('MACHINEBUILD') else ''}"

PR = "${SRCDATE}.${SRCDATE_PR}"
VUPLUS_EARLY_INIT ?= "S05proxy"

SRC_URI = " \
    https://source.mynonpublic.com/vuplus/release/platform-util/platform-util-${MACHINEBUILD}-${PV}-${SRCDATE}.${SRCDATE_PR}.tar.gz \
    file://${INITSCRIPT_NAME}.sysvinit \
"

S = "${UNPACKDIR}/platform-util-${MACHINEBUILD}"

do_install() {
    install -d ${D}${bindir}
    install -m 0755 ${S}/* ${D}${bindir}
    install -d ${D}${sysconfdir}/init.d
    sed -e 's/@KERNEL@/${VUPLUS_KERNEL}/g' \
        -e 's/@CHIP@/${VUPLUS_CHIP}/g' \
        -e 's/@EARLY@/${VUPLUS_EARLY_INIT}/g' \
        -e 's/@MACHINE@/${MACHINEBUILD}/g' \
        ${UNPACKDIR}/${INITSCRIPT_NAME}.sysvinit > ${D}${sysconfdir}/init.d/${INITSCRIPT_NAME}
    chmod 0755 ${D}${sysconfdir}/init.d/${INITSCRIPT_NAME}
}

do_package_qa() {
}

FILES:${PN} = "/"

INITSCRIPT_NAME = "vuplus-platform-util"
PLATFORM_EARLY_INIT = "${VUPLUS_EARLY_INIT}"
require recipes-bsp/platform-startup/platform-startup.inc

INHIBIT_PACKAGE_STRIP = True
INHIBIT_PACKAGE_DEBUG_SPLIT = True
INSANE_SKIP:${PN} += "already-stripped"

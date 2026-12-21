SUMMARY = "Platform Util drivers for ${MACHINE}"
SECTION = "base"
PRIORITY = "required"
PACKAGE_ARCH := "${MACHINEBUILD}"
require conf/license/license-close.inc

RDEPENDS:${PN} += "gptfdisk"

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
    install -d ${D}${sysconfdir}/init.d ${D}${sysconfdir}/rcS.d
    sed -e 's/@KERNEL@/${VUPLUS_KERNEL}/g' \
        -e 's/@CHIP@/${VUPLUS_CHIP}/g' \
        -e 's/@EARLY@/${VUPLUS_EARLY_INIT}/g' \
        -e 's/@MACHINE@/${MACHINE}/g' \
        ${UNPACKDIR}/${INITSCRIPT_NAME}.sysvinit > ${D}${sysconfdir}/init.d/${INITSCRIPT_NAME}
    chmod 0755 ${D}${sysconfdir}/init.d/${INITSCRIPT_NAME}
    ln -s ../init.d/${INITSCRIPT_NAME} ${D}${sysconfdir}/rcS.d/${VUPLUS_EARLY_INIT}
}

do_package_qa() {
}

FILES:${PN} = "/"

inherit update-rc.d

INITSCRIPT_PARAMS = "start 65 S . stop 90 0 ."
INITSCRIPT_NAME = "vuplus-platform-util"

INHIBIT_PACKAGE_STRIP = "1"
INHIBIT_PACKAGE_DEBUG_SPLIT = "1"
INSANE_SKIP:${PN} += "already-stripped"

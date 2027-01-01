SUMMARY = "halt for dinobot Model ${MACHINE}"
SECTION = "base"
PRIORITY = "optional"
require conf/license/license-close.inc
PACKAGE_ARCH = "${MACHINE_ARCH}"

PV = "${SRCDATE}"
PR = "r3"

INITSCRIPT_NAME = "suspend"
INITSCRIPT_PARAMS = "start 89 0 ."
inherit update-rc.d

SRC_URI  = "https://source.mynonpublic.com/dinobot/${MACHINE}-hihalt-${SRCDATE}.tar.gz \
    file://suspend.sh \
    file://timerTask.py3 \
"

S = "${UNPACKDIR}"

do_install() {
    install -d ${D}${bindir}
    install -m 0755 ${S}/hihalt ${D}/${bindir}
    install -m 0755 ${S}/hipmoc ${D}/${bindir}
    install -m 0755 ${S}/timerTask.py3 ${D}/${bindir}/timerTask.py
    install -d ${D}${sysconfdir}/init.d
    install -m 0755 ${S}/suspend.sh ${D}${sysconfdir}/init.d/suspend
}

do_package_qa() {
}

INHIBIT_PACKAGE_STRIP = True
INHIBIT_PACKAGE_DEBUG_SPLIT = True
FILES:${PN}  = "${bindir} ${sysconfdir}/init.d"

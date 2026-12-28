# Ship both boot stages together. The old update-rc.d postrm removes links
# named [SK]??${INITSCRIPT_NAME}, even during a live package upgrade.
PLATFORM_EARLY_INIT ?= "S05nexus"
FILESEXTRAPATHS:prepend := "${THISDIR}/files:"
SRC_URI += "file://platform-framebuffer.sh"

do_install:append() {
    install -d ${D}${sysconfdir}/rcS.d ${D}${sysconfdir}/rc0.d ${D}${datadir}
    ln -s ../init.d/${INITSCRIPT_NAME} ${D}${sysconfdir}/rcS.d/${PLATFORM_EARLY_INIT}
    ln -s ../init.d/${INITSCRIPT_NAME} ${D}${sysconfdir}/rcS.d/S65${INITSCRIPT_NAME}-ready
    ln -s ../init.d/${INITSCRIPT_NAME} ${D}${sysconfdir}/rc0.d/K90${INITSCRIPT_NAME}-ready
    install -m 0644 ${UNPACKDIR}/platform-framebuffer.sh ${D}${datadir}/platform-framebuffer.sh
}

FILES:${PN} += " \
    ${sysconfdir}/rcS.d/${PLATFORM_EARLY_INIT} \
    ${sysconfdir}/rcS.d/S65${INITSCRIPT_NAME}-ready \
    ${sysconfdir}/rc0.d/K90${INITSCRIPT_NAME}-ready \
    ${datadir}/platform-framebuffer.sh \
"

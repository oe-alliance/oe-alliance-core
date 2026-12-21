# The X3 4K uses Nexus box mode 4, the Quad and UE models use mode 5.
NEXUS_BOXMODE ?= "5"

do_install:append() {
    install -d ${D}${sysconfdir}/init.d ${D}${sysconfdir}/rcS.d
    sed -e 's/@BOXMODE@/${NEXUS_BOXMODE}/g' ${UNPACKDIR}/${INITSCRIPT_NAME}.sysvinit > ${D}${sysconfdir}/init.d/${INITSCRIPT_NAME}
    chmod 0755 ${D}${sysconfdir}/init.d/${INITSCRIPT_NAME}
    ln -s ../init.d/${INITSCRIPT_NAME} ${D}${sysconfdir}/rcS.d/S05nexus
}

FILES:${PN} += "${sysconfdir}/rcS.d/S05nexus"

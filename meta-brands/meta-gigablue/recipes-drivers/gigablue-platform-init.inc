# The X3 4K uses Nexus box mode 4, the Quad and UE models use mode 5.
NEXUS_BOXMODE ?= "5"

INITSCRIPT_NAME = "gigablue-platform-util"
require recipes-bsp/platform-startup/platform-startup.inc

do_install:append() {
    install -d ${D}${sysconfdir}/init.d
    sed -e 's/@BOXMODE@/${NEXUS_BOXMODE}/g' ${UNPACKDIR}/${INITSCRIPT_NAME}.sysvinit > ${D}${sysconfdir}/init.d/${INITSCRIPT_NAME}
    chmod 0755 ${D}${sysconfdir}/init.d/${INITSCRIPT_NAME}
}

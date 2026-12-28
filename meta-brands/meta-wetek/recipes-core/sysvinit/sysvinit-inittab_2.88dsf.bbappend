# The OE-Alliance inittab has no serial getty. WeTek boxes get a login on
# the UART (ttyAML0, 115200) for bring-up and recovery.
do_install:append:wetek-gxbb() {
    printf '%s\n' "" "# serial console login (meta-wetek)" \
        "S0:12345:respawn:/sbin/getty -L 115200 ttyAML0 vt102" >> ${D}${sysconfdir}/inittab
}
do_install:append:wetek-linux310() {
    printf '%s\n' "" "# serial console login (meta-wetek)" \
        "S0:12345:respawn:/sbin/getty -L 115200 ttyS0 vt102" >> ${D}${sysconfdir}/inittab
    install -D -m 0755 ${UNPACKDIR}/rcS-check ${D}${sysconfdir}/init.d/rcS-check
    sed -i 's|^si::sysinit:/etc/init.d/rcS$|si::sysinit:/etc/init.d/rcS-check|' ${D}${sysconfdir}/inittab
    grep -q '^si::sysinit:/etc/init.d/rcS-check$' ${D}${sysconfdir}/inittab
}
FILESEXTRAPATHS:prepend:wetek-linux310 := "${THISDIR}/files:"
SRC_URI:append:wetek-linux310 = " file://rcS-check"
FILES:${PN}:append:wetek-linux310 = " ${sysconfdir}/init.d/rcS-check"

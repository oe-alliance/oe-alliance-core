# The OE-Alliance inittab has no serial getty. WeTek boxes get a login on
# the UART (ttyAML0, 115200) for bring-up and recovery.
do_install:append:wetek-gxbb() {
    printf '%s\n' "" "# serial console login (meta-wetek)" \
        "S0:12345:respawn:/sbin/getty -L 115200 ttyAML0 vt102" >> ${D}${sysconfdir}/inittab
}

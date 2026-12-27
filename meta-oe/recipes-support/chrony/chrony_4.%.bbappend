FILESEXTRAPATHS:prepend := "${THISDIR}/files:"

SRC_URI += "file://0001-add-status-log.patch"

INITSCRIPT_PARAMS = "defaults 12"

do_install:append() {
    sed -i 's/0.openembedded.pool.ntp.org iburst/pool.ntp.org iburst minpoll 11 maxpoll 15/g' ${D}${sysconfdir}/chrony.conf
    # chrony corrects the clock by up to 8 % of its speed: with the clocks of picture and sound that follow
    # it the sound breaks off for seconds. Set the clock at once at the start, later adjust it slowly
    sed -i -e 's/^makestep .*/makestep 0.1 3/' -e '/^makestep /a maxslewrate 100' ${D}${sysconfdir}/chrony.conf
    sed -i 's/--startas $DAEMON -- "$@"/--startas $DAEMON -- -s/g' ${D}${sysconfdir}/init.d/chronyd
}

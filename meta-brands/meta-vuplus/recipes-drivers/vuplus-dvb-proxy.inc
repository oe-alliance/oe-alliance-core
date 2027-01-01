SUMMARY = "Hardware drivers for ${MACHINEBUILD}"
SECTION = "base"
PRIORITY = "required"
require conf/license/license-close.inc

PR = "${SRCDATE}.${SRCDATE_PR}"

#SRC_URI = "https://source.mynonpublic.com/vuplus/release/vuplus-dvb-proxy/vuplus-dvb-proxy-${MACHINEBUILD}-${PV}-${PR}.tar.gz "
# Keep vendor archive names independent of local package revision bumps.
SRC_URI = "https://source.mynonpublic.com/vuplus/vuplus-dvb-proxy-${MACHINEBUILD}-${PV}-${SRCDATE}.${SRCDATE_PR}.tar.gz "

S = "${UNPACKDIR}"

INHIBIT_PACKAGE_STRIP = True
INHIBIT_PACKAGE_DEBUG_SPLIT = True

do_compile() {
}
do_populate_sysroot() {
}

do_install() {
    install -d ${D}/lib/modules/${KV}/extra
    for f in *.ko; do
        install -m 0644 ${S}/$f ${D}/lib/modules/${KV}/extra/$f;
    done
}

FILES:${PN} += "/lib/modules/${KV}/extra"

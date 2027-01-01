SUMMARY = "Inittab for sysvinit"

FILESEXTRAPATHS:prepend := "${THISDIR}/${PN}:"

require conf/license/license-gplv2.inc

SRC_URI = "file://inittab"

S = "${UNPACKDIR}"

INHIBIT_DEFAULT_DEPS = True

do_compile() {
    :
}

do_install() {
    install -d ${D}${sysconfdir}
    install -m 0644 ${S}/inittab ${D}${sysconfdir}/inittab
}

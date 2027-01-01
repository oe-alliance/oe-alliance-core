DESCRIPTION = "vhannibal autosettings plugin"
MAINTAINER = "opendroid-Team"
SECTION = "base"
PRIORITY = "required"
inherit allarch

require conf/license/license-gplv2.inc

inherit gitpkgv
SRCREV = "${AUTOREV}"
PV = "1.4+git${SRCPV}"
PKGV = "1.4+git${GITPKGV}"
PR = "r4"

SRC_URI = "git://github.com/opendroid-Team/vhannibal-autosettings.git;protocol=https;branch=master"

FILES:${PN} = "${libdir}"

do_install() {
    install -d ${D}${libdir}
    cp -r --no-preserve=ownership ${S}/usr/lib/* ${D}${libdir}/
}

do_populate_sysroot[noexec] = True
do_package_qa[noexec] = True

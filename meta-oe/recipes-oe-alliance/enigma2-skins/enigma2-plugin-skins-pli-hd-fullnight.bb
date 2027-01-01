SUMMARY = "PLi HD FullNight skin"
MAINTAINER = "littlesat"
LICENSE = "LicenseRef-Proprietary"
LIC_FILES_CHKSUM = "file://usr/share/enigma2/PLi-HD-FullNight/skin.xml;beginline=3;endline=8;md5=b116f43110ecf49187a08e984a564a70"
inherit allarch

inherit gitpkgv

PV = "0.1+git"
PKGV = "0.1+git${GITPKGV}"
PR = "r0"

SRCREV = "${AUTOREV}"

SRC_URI = "git://github.com/littlesat/PLi-HD-FullNight.git;protocol=https;branch=master"

FILES:${PN} = "/usr/share/enigma2/"

do_compile() {
}

do_install() {
	install -d ${D}/usr/share
	cp --no-preserve=ownership --recursive ${S}/usr/share/* ${D}/usr/share/
	chmod -R a+rX ${D}/usr/share/enigma2/
}

do_package_qa[noexec] = True

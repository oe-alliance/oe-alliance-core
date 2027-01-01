SUMMARY = "PLi HD skin"
MAINTAINER = "littlesat"
LICENSE = "LicenseRef-Proprietary"
LIC_FILES_CHKSUM = "file://usr/share/enigma2/PLi-HD/skin.xml;beginline=3;endline=8;md5=1d560d35b9194281a488eb3a32d9c8bf"

inherit gitpkgv

PV = "0.1+git"
PKGV = "0.1+git${GITPKGV}"
PR = "r0"
inherit allarch

SRC_URI = "git://github.com/littlesat/skin-PLiHD.git;protocol=https;branch=master"

FILES:${PN} = "/usr/share/enigma2/"

do_compile() {
}

do_install() {
    install -d ${D}/usr/share
    cp -r --no-preserve=ownership ${S}/usr/share/* ${D}/usr/share/
    chmod -R a+rX ${D}/usr/share/enigma2/
}

do_package_qa[noexec] = True

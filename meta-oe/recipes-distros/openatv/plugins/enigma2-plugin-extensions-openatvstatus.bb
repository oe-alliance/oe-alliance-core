SUMMARY = "openATV Status v2.7 - view status of OpenATV-buildserver"
MAINTAINER = "Mr.Servo"
SECTION = "extra"

require conf/license/license-gplv2.inc
require conf/python/python3-compileall.inc

RDEPENDS:${PN} = "python3-zoneinfo"

inherit gettext gittag
SRCREV = "${AUTOREV}"
PV = "git"
PKGV = "${GITPKGVTAG}"

SRC_URI = "git://github.com/openatv/openatvstatus.git;branch=main;protocol=https"

PLUGIN = "${libdir}/enigma2/python/Plugins/Extensions/OpenATVstatus"

FILES:${PN} = "${PLUGIN}"

do_compile() {
    # generate translation .mo files
	mkdir -p ${S}/po
	for f in $(find ${S}/po -name *.po ); do
		l=$(echo ${f%} | sed 's/\.po//' | sed 's/.*po\///')
		mkdir -p ${S}/locale/${l%}/LC_MESSAGES
		msgfmt -o ${S}/locale/${l%}/LC_MESSAGES/OpenATVstatus.mo ${S}/po/$l.po
	done
}

do_install() {
    install -d ${D}${PLUGIN}
    cp -r --no-preserve=ownership ${S}/src/* ${D}${PLUGIN}

    install -d ${D}${PLUGIN}/locale/
    cp -rf ${S}/locale/* ${D}${PLUGIN}/locale/
}

pkg_postrm:${PN}() {
#!/bin/sh
rm -r ${PLUGIN} > /dev/null 2>&1
exit 0
}

do_package_qa[noexec] = True

SUMMARY = "Alternative virtual keyboard for Enigma2"
HOMEPAGE = "https://github.com/oe-mirrors/NewVirtualKeyBoard"
MAINTAINER = "RAED - fairbird"
LICENSE = "GPL-3.0-only"
LIC_FILES_CHKSUM = "file://LICENSE;md5=1ebbd3e34237af26da5dc08a4e440464"
require conf/python/python3-compileall.inc

inherit gittag allarch

SRC_URI = "git://github.com/oe-mirrors/NewVirtualKeyBoard.git;protocol=https;branch=main"
SRCREV = "${AUTOREV}"
PV = "git"
PKGV = "${GITPKGVTAG}"

PLUGINPATH = "enigma2/python/Plugins/SystemPlugins/NewVirtualKeyBoard"
PLUGINDIR = "${libdir}/${PLUGINPATH}"

do_configure[noexec] = True
do_compile[noexec] = True

do_install() {
    install -d ${D}${PLUGINDIR}
    cp -R --no-preserve=ownership ${S}/usr/lib/${PLUGINPATH}/. ${D}${PLUGINDIR}/
    rm -f ${D}${PLUGINDIR}/locale/*.pot ${D}${PLUGINDIR}/locale/updateallpo.sh ${D}${PLUGINDIR}/locale/*/LC_MESSAGES/*.po
}

# Use the plugin's own activation and restore scripts. Leave other keyboards alone.
python do_package:prepend() {
    for hook in ("postinst", "prerm"):
        with open(os.path.join(d.getVar("S"), "CI", hook + ".sh"), encoding="utf-8") as script:
            header = script.readline()
            body = script.read().replace("/usr/lib/", d.getVar("libdir") + "/")
            d.setVar("pkg_%s:%s" % (hook, d.getVar("PN")), header + d.getVar("keyboard_guard") + "\n" + body)
}

keyboard_guard() {
    [ -z "$D" ] || exit 0
    for ext in py pyc; do
        file=${libdir}/enigma2/python/Screens/VirtualKeyBoard.$ext
        if [ -L "$file" ] && [ "$(readlink "$file")" != "${PLUGINDIR}/VirtualKeyBoard.$ext" ]; then
            exit 0
        fi
    done
}

FILES:${PN} = "${PLUGINDIR}"

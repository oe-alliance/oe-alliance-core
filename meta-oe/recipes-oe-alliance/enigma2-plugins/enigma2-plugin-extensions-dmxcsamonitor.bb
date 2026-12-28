SUMMARY = "dmxcsa Monitor: live status and settings of the dmxcsa module"
DESCRIPTION = "Enigma2 plugin by keggy6893 that shows the live state of the \
dmxcsa kernel module and sets its parameters."
MAINTAINER = "OE-Alliance Team"
SECTION = "extra"
LICENSE = "LicenseRef-Proprietary"
LIC_FILES_CHKSUM = "file://LICENSE;md5=a7127876eb19f62a396452207cd46a0e"
NO_GENERIC_LICENSE[LicenseRef-Proprietary] = "LICENSE"

require conf/python/python3-compileall.inc

inherit gittag allarch

# the plugin lives in the repository of the module, in plugin/
SRC_URI = "git://github.com/oe-alliance-kernels/dmxcsa-modules;protocol=https;branch=master"
SRCREV = "${AUTOREV}"
PV = "git"

S = "${UNPACKDIR}/${BP}/plugin"

# The version is VERSION in monitor.py, read once the source is unpacked,
# like gittag reads the commits; the commits after it keep the feed
# version rising between two versions of the plugin.
def dmxcsamonitor_version(d):
    import os
    import re
    path = os.path.join(d.getVar("S"), "monitor.py")
    if os.path.exists(path):
        with open(path, encoding="utf-8") as f:
            m = re.search(r'^\s+VERSION = "([^"]+)"', f.read(), re.M)
        if m:
            return m.group(1)
    return "0"

PKGV = "${@dmxcsamonitor_version(d)}+git${GITPKGV}"

DEPENDS = "gettext-native"

PLUGINDIR = "${libdir}/enigma2/python/Plugins/Extensions/DmxcsaMonitor"

do_compile() {
	for po in ${S}/po/*.po; do
		lang=$(basename $po .po)
		install -d ${B}/locale/$lang/LC_MESSAGES
		msgfmt -o ${B}/locale/$lang/LC_MESSAGES/DmxcsaMonitor.mo $po
	done
}

do_install() {
	install -d ${D}${PLUGINDIR}/images
	install -m 0644 ${S}/*.py ${S}/plugin.png ${S}/LICENSE ${D}${PLUGINDIR}/
	install -m 0644 ${S}/images/*.png ${D}${PLUGINDIR}/images/
	cp -r --no-preserve=ownership ${B}/locale ${D}${PLUGINDIR}/
}

FILES:${PN} = "${PLUGINDIR}"

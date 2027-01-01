SUMMARY = "Chromium and YoutubeTV"
SECTION = "base"
PRIORITY = "optional"
require conf/license/license-close.inc
PACKAGE_ARCH := "${MACHINEBUILD}"

PV = "1.3"
PR = "${SRCDATE}-r1"

SRC_URI = "https://source.mynonpublic.com/vuplus/chromium/chromium-vuplus_${MACHINEBUILD}_${SRCDATE}.tar.gz \
           file://run.patch;striplevel=0"

# Added very old NSS version need only for vuplus
PREFERRED_VERSION_nss = "3.17.3"

DEPENDS = "nss" 
RDEPENDS:${PN} = "libcrypto-compat-1.0.0 nspr nss libxslt libcurl libudev libxml2-qt"

S = "${UNPACKDIR}/chromium"

do_install() {
	install -d ${D}/usr/local/chromium
	cp -afR --no-preserve=ownership ${S}/* ${D}/usr/local/chromium/
	chmod 755 ${D}/usr/local/chromium/run.sh
	chmod 755 ${D}/usr/local/chromium/bin/browser_shell
	chmod 755 ${D}/usr/local/chromium/bin/chrome
	chmod 755 ${D}/usr/local/chromium/bin/chrome-sandbox
	chmod 755 ${D}/usr/local/chromium/bin/goexit
}

do_package_qa() {
}

PROVIDES += "virtual/chromium-browser"
RPROVIDES:${PN} += "virtual-chromium-browser"
PROVIDES += "chromium-browser"
RPROVIDES:${PN} += "chromium-browser"

FILES:${PN} = "/"

INHIBIT_PACKAGE_STRIP = True
INHIBIT_PACKAGE_DEBUG_SPLIT = True
INSANE_SKIP:${PN} += "already-stripped"

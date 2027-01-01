SUMMARY = "Blindscan dvb-s(2) satellites using stv090x devices"
SECTION = "base"
PRIORITY = "optional"
LICENSE = "LicenseRef-PD"
LIC_FILES_CHKSUM = "file://README.md;md5=f084bf390249474bef1b8817e83757fa"

SRC_URI = "git://bitbucket.org/majortom/blindscan-s2.git;protocol=http;branch=master \
    file://support-enigma2.patch \
    file://dvb-api3.patch \
"

SRC_URI:append:gtmedia-combo = " file://0001-montage-blindscan.patch \
    file://0002-montage-use-fft-spectrum-for-candidates.patch \
    file://0003-montage-fft-adjacent-feeds.patch \
    "

inherit gitpkgv
SRCREV = "2989816405c72af5beb5f354809566170a0755af"
PV = "1+git"
PKGV = "1+git${GITPKGV}"
# r1: carrier candidates from the M88RS6060 FFT spectrum (0002, 0003)
PR:gtmedia-combo = "r1"

# the Makefile hardcodes CFLG=-O -g -W, use the OE flags instead
EXTRA_OEMAKE += "CFLG='${CFLAGS} ${LDFLAGS}'"

do_install () {
	install -d ${D}/${bindir}
	install -m 755 ${S}/blindscan-s2 ${D}/${bindir}
}

INSANE_SKIP:${PN} += "ldflags"
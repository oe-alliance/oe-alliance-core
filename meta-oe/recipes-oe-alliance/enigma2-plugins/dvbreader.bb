SUMMARY = "DVB section reader for AutoBouquetsMaker and SatScanLcn"
DESCRIPTION = "Python module that reads NIT, SDT, BAT and fastscan tables from the demux."
MAINTAINER = "oe-alliance team"
LICENSE = "LicenseRef-Proprietary"
LIC_FILES_CHKSUM = "file://AutoBouquetsMaker/src/LICENSE;md5=0016b062a4165b52a1e49b925027de00"

inherit gittag python3-dir

SRCREV = "${AUTOREV}"
PV = "git"
PKGV = "${GITPKGVTAG}"
PR = "r0"

SRC_URI = "git://github.com/oe-alliance/AutoBouquetsMaker.git;protocol=https;branch=master"

DEPENDS = "python3"

do_compile() {
	${CC} ${CFLAGS} -Wall -fPIC -I${STAGING_INCDIR}/${PYTHON_DIR} -shared ${LDFLAGS} -o ${B}/dvbreader.so ${S}/AutoBouquetsMaker/lib/dvbreader.c
}

do_install() {
	install -D -m 0755 ${B}/dvbreader.so ${D}${libdir}/enigma2/python/dvbreader.so
}

FILES:${PN} = "${libdir}/enigma2/python/dvbreader.so"

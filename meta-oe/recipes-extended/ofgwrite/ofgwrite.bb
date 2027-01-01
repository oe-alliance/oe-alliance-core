SUMMARY = "Betacentauris couch flashing"
MAINTAINER = "Betacentauri"
LICENSE = "GPL-2.0-or-later"
LIC_FILES_CHKSUM = "file://COPYING;md5=0636e73ff0215e8d672dc4c32c317bb3 \
                    file://include/common.h;beginline=1;endline=17;md5=ba05b07912a44ea2bf81ce409380049c"

inherit gitpkgv
SRCREV = "${AUTOREV}"
PKGV = "5.x+git${GITPKGV}"
PV = "5.x+git"

DEPENDS = "openssl"

SRC_URI = "gitsm://github.com/oe-alliance/ofgwrite.git;protocol=https;branch=5.0"

inherit autotools-brokensep pkgconfig

CFLAGS += "-std=gnu17 -Wno-error=format-security"

EXTRA_OEMAKE = "'CC=${CC}' 'RANLIB=${RANLIB}' 'AR=${AR}' 'CFLAGS=${CFLAGS} -Wno-implicit-function-declaration -I${S}/include -I${S}/ubi-utils/include -I${S}/busybox/include -I=${includedir}/glib-2.0 -I=/usr/lib/glib-2.0/include -I=${includedir}/c++ -I=${includedir}/openssl -I=${includedir}/c++/mipsel-oe-linux -DWITHOUT_XATTR -D_FILE_OFFSET_BITS=64 -D_GNU_SOURCE' 'BUILDDIR=${S}'"

# Set by machines with another system (Android) in the eMMC: only slots are written, in the eMMC only in the
# partition with this name.
OFGWRITE_SLOTS_PARTITION ?= ""
EXTRA_OEMAKE:append = "${@' SLOTS_PARTITION=' + d.getVar('OFGWRITE_SLOTS_PARTITION') if d.getVar('OFGWRITE_SLOTS_PARTITION') else ''}"
PACKAGE_ARCH = "${@d.getVar('MACHINE_ARCH') if d.getVar('OFGWRITE_SLOTS_PARTITION') else d.getVar('TUNE_PKGARCH')}"

do_configure[noexec] = True

do_install() {
    install -d ${D}/usr/bin
    install -m 755 ${S}/ofgwrite ${D}/usr/bin
    install -m 755 ${S}/ofgwrite_bin ${D}/usr/bin
    install -m 755 ${S}/ofgwrite_test ${D}/usr/bin
}

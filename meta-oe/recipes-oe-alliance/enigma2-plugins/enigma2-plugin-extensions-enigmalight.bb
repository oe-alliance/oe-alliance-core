DESCRIPTION = "Ambient light behind the TV, in the colors of the picture"
HOMEPAGE = "https://github.com/oe-alliance-plugins/EnigmaLight"
LICENSE = "GPL-3.0-only"
LIC_FILES_CHKSUM = "file://../LICENSE.txt;md5=1ebbd3e34237af26da5dc08a4e440464"

require conf/python/python3-compileall.inc

DEPENDS = "autoconf-native automake-native libtool-native pkgconfig-native libusb1"

RDEPENDS:${PN} = "python3-core python3-crypt python3-ctypes python3-json python3-netclient python3-threading python3-twisted-web"
# grab delivers the picture, the modules are for the controllers at USB
RRECOMMENDS:${PN} = "aio-grab kernel-module-cdc-acm kernel-module-ch341 kernel-module-cp210x kernel-module-ftdi-sio kernel-module-pl2303 kernel-module-usbserial"

inherit gittag

S = "${UNPACKDIR}/${BP}/src"

SRCREV = "${AUTOREV}"
PV = "git"
PKGV = "V${GITPKGVTAG}"

inherit setuptools3-openplugins pkgconfig

SRC_URI = "git://github.com/oe-alliance-plugins/EnigmaLight.git;protocol=https;branch=main"

FILES:${PN} += "${bindir} /home/elight-addons"

do_configure:append() {
    cd ${S}
    autoreconf -fi
    ./configure \
        --build=${BUILD_SYS} \
        --host=${HOST_SYS} \
        --target=${TARGET_SYS} \
        --prefix=${prefix} \
        --exec_prefix=${exec_prefix} \
        --bindir=${bindir} \
        --sbindir=${sbindir} \
        --libdir=${libdir} \
        --includedir=${includedir}
}

do_compile:append() {
    oe_runmake -C ${S}
}

do_install:append() {
    oe_runmake -C ${S} DESTDIR=${D} install
}

pkg_preinst:${PN}() {
#!/bin/sh
[ -n "$D" ] && exit 0
killall -9 enigmalight 2>/dev/null || true
# The packages 1.42+git kept the own color profiles in the folder of the plugin
OLD=${libdir}/enigma2/python/Plugins/Extensions/EnigmaLight/profiles
OWN=/etc/enigma2/enigmalight
for FILE in $OLD/custom_*.profile; do
    [ -f "$FILE" ] || continue
    NAME=$(basename "$FILE")
    if [ ! -f "$OWN/$NAME" ] && ! cmp -s "$FILE" "/home/elight-addons/profiles_empty/$NAME"; then
        mkdir -p $OWN
        cp "$FILE" "$OWN/$NAME"
    fi
done
exit 0
}

pkg_postrm:${PN}() {
#!/bin/sh
[ -n "$D" ] && exit 0
[ "$1" = "upgrade" ] && exit 0
killall -9 enigmalight 2>/dev/null || true
rm -rf ${libdir}/enigma2/python/Plugins/Extensions/EnigmaLight
rm -rf /home/elight-addons
exit 0
}


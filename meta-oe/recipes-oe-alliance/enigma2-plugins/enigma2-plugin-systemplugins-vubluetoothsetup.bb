DESCRIPTION = "VuPLus bluetooth plugin"
require conf/license/license-gplv2.inc
require conf/python/python3-compileall.inc
PACKAGE_ARCH = "${MACHINEBUILD}"

COMPATIBLE_MACHINE = "^(vusolo4k|vuuno4k|vuzero4k|vuuno4kse|vuultimo4k|vuduo4k|vuduo4kse)$"

PN = "enigma2-plugin-systemplugins-bluetoothsetup"

DEPENDS = "libusb-compat"
RDEPENDS:${PN} = "libusb-compat vuplus-bluetooth-util-${MACHINEBUILD}"

inherit gittag

S = "${UNPACKDIR}/${BP}/src"

SRCREV = "${AUTOREV}"
PV = "git"
PR = "r1"
AUTO_LIBNAME_PKGS = ""
PKGV = "V${GITPKGVTAG}"

inherit setuptools3-openplugins

SRC_URI = "git://github.com/oe-alliance-plugins/VuBluetoothSetup.git;protocol=https;branch=main"

# These legacy USB hotplug clients pass a time32 timeval to libusb.
VUBT_SHA256:vuuno4kse = "e09ef55eabd35b3a9abafc6cc869fe8c1b0d3140b576c8bc06f8a7d126bd9cf6"
VUBT_SHA256:vuuno4k = "18fddb51d83f92c7084ec023e414140db0e5f1c3912d22f10b38f207114c8c7d"
VUBT_SHA256:vusolo4k = "233dec3ac55c09ea53347375cce88c264858ab308814c20150cad0c596b5c817"
VUBT_SHA256:vuzero4k = "48ce9037c90dc9f16407072374ad4a2d8e371d294f83f72b4323f8cfbbfcaf9a"
VUBT_TIME64 = "${@bb.utils.contains('TARGET_CC_ARCH', '-D_TIME_BITS=64', '1', '0', d) if d.getVar('VUBT_SHA256') else '0'}"
DEPENDS += "${@'libusb1 patchelf-native' if d.getVar('VUBT_TIME64') == '1' else ''}"
SRC_URI += "${@'file://vubt-time64.c' if d.getVar('VUBT_TIME64') == '1' else ''}"

do_compile:append() {
    if [ "${VUBT_TIME64}" = "1" ]; then
        ${CC} ${CPPFLAGS} ${CFLAGS} -fPIC -shared ${LDFLAGS} -Wl,-soname,libvubt-time64.so.0 \
            -o ${B}/libvubt-time64.so.0 ${UNPACKDIR}/vubt-time64.c -lusb-1.0
    fi
}

do_install:append() {
    plugin=${D}${libdir}/enigma2/python/Plugins/SystemPlugins/BluetoothSetup
    install -d "$plugin"
    install -m 0755 ${S}/VuBluetoothSetup/${MACHINEBUILD}/_vubt.so "$plugin/_vubt.so"

    if [ "${VUBT_TIME64}" = "1" ]; then
        echo "${VUBT_SHA256}  $plugin/_vubt.so" | sha256sum -c - || bbfatal "Recheck the Bluetooth time ABI for ${MACHINEBUILD}"
        install -m 0755 ${B}/libvubt-time64.so.0 ${D}${libdir}/
        echo 'libusb_handle_events_timeout vubt_handle_events_timeout32' > ${T}/vubt-symbols
        patchelf --rename-dynamic-symbols ${T}/vubt-symbols --add-needed libvubt-time64.so.0 "$plugin/_vubt.so"
    fi
}

FILES:${PN} += "${libdir}/enigma2/python/Plugins/SystemPlugins/BluetoothSetup/"

INHIBIT_PACKAGE_STRIP = True
INHIBIT_PACKAGE_DEBUG_SPLIT = True
INSANE_SKIP:${PN} += "ldflags already-stripped"
INSANE_SKIP = "32bit-time"

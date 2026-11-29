SUMMARY = "Two-stage Windows helper for starting C20 SD recovery from Android"
require conf/license/license-close.inc
COMPATIBLE_MACHINE = "^gtcombo$"
PACKAGE_ARCH = "${MACHINE_ARCH}"
inherit deploy
SRC_URI = "${AMLOGIC_SOURCE_MIRROR}/gtxcombo-c21-assets-1.tar.xz file://Start-SD-Recovery.cmd file://Copy-Helper.ps1 file://Start-Recovery.cmd file://Start-Recovery.ps1 file://SD-FIRST.txt"
SRC_URI[sha256sum] = "b5a6923454e4455c96e17067aea8cc1f6f524d17e9a6432d4cc55322ff674690"
S = "${UNPACKDIR}/gtxcombo-c21-assets-1"
do_deploy() {
    out="${DEPLOYDIR}/gtcombo-sd-helper"
    install -d "$out/C20-Helper/adb"
    install -m 0644 ${UNPACKDIR}/Start-SD-Recovery.cmd ${UNPACKDIR}/Copy-Helper.ps1 ${UNPACKDIR}/SD-FIRST.txt "$out/"
    install -m 0644 ${UNPACKDIR}/Start-Recovery.cmd ${UNPACKDIR}/Start-Recovery.ps1 "$out/C20-Helper/"
    for file in adb.exe AdbWinApi.dll AdbWinUsbApi.dll NOTICE.txt source.properties; do
        install -m 0644 "${S}/windows/adb/$file" "$out/C20-Helper/adb/"
    done
}
addtask deploy after do_unpack before do_build

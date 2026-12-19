SUMMARY = "Enigma2 MultiBoot and reboot policy of the generic S905X3 SD card"
LICENSE = "GPL-3.0-only"
LIC_FILES_CHKSUM = "file://${COMMON_LICENSE_DIR}/GPL-3.0-only;md5=c79ff39f19dfec6d293b95dea7b07891"
# SD images on the vendor kernel (amlsd) and on the mainline kernel (amlgx)
COMPATIBLE_MACHINE = "^(amlsd|amlgx)$"
PACKAGE_ARCH = "${MACHINE_ARCH}"
PR = "r6"
SRC_URI = "file://amlx3sd-multiboot file://amlx3sd-reboot"
S = "${UNPACKDIR}"
RDEPENDS:${PN} = "ofgwrite python3-ctypes"
AMLSD_DISPLAY_TYPE = "${@d.getVar('DISPLAY_TYPE').strip()}"

do_install() {
    install -Dm0755 ${S}/amlx3sd-multiboot ${D}${sysconfdir}/init.d/amlx3sd-multiboot
    # The image's own receiver name, when the box's Android gives none, and display type.
    sed -i -e 's/@DISPLAYBRAND@/${MACHINE_BRAND}/' -e 's/@DISPLAYMODEL@/${MACHINE_NAME}/' -e 's/@DISPLAYTYPE@/${AMLSD_DISPLAY_TYPE}/' -e 's/@TIMERWAKEUPMODE@/${TIMERWAKEUP_MODE}/' ${D}${sysconfdir}/init.d/amlx3sd-multiboot
    grep -qx 'brand="${MACHINE_BRAND}"' ${D}${sysconfdir}/init.d/amlx3sd-multiboot
    grep -qx 'model="${MACHINE_NAME}"' ${D}${sysconfdir}/init.d/amlx3sd-multiboot
    grep -qx 'display="${AMLSD_DISPLAY_TYPE}"' ${D}${sysconfdir}/init.d/amlx3sd-multiboot
    grep -qx 'timerwakeup="${TIMERWAKEUP_MODE}"' ${D}${sysconfdir}/init.d/amlx3sd-multiboot
    install -Dm0755 ${S}/amlx3sd-reboot ${D}${sysconfdir}/init.d/amlx3sd-reboot
    ln -s amlx3sd-reboot ${D}${sysconfdir}/init.d/amlx3sd-reboot-prepare
    install -d ${D}${sysconfdir}/rcS.d ${D}${sysconfdir}/rc6.d
    ln -s ../init.d/amlx3sd-multiboot ${D}${sysconfdir}/rcS.d/S41amlx3sd-multiboot
    ln -s ../init.d/amlx3sd-reboot-prepare ${D}${sysconfdir}/rc6.d/S35amlx3sd-reboot-prepare
    ln -s ../init.d/amlx3sd-reboot ${D}${sysconfdir}/rc6.d/S89amlx3sd-reboot
}
FILES:${PN} = "${sysconfdir}/init.d ${sysconfdir}/rcS.d ${sysconfdir}/rc6.d"

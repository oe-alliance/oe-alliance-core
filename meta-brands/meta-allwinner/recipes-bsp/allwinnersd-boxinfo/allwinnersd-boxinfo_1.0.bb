SUMMARY = "Brand and model of the box in Enigma2, and the board files of its WLAN/BT module"
DESCRIPTION = "Writes displaybrand and displaymodel of enigma.info at every start: those \
of the box the device tree of the box profile is made for, or those of the box's own \
Android (read only from the eMMC) when it is another box. Made after the Android names \
of amlx3sd-multiboot (meta-amlogic). Copies the NVRAM and Bluetooth patch of the box's \
WLAN/BT module once from that Android into /lib/firmware/updates (a UWE5622: its \
firmware and calibration into /lib/firmware/uwe5622 and /lib/firmware, where its drivers \
open them): the image does not carry them."
# r4: the firmware of the XR819 (T95 Max)
# r5: the same on the X96Q; Android partitions in several pieces (after an Android update)
# r6: the X96Q Pro, a profile of its own
# r7: the AP6334 of the Transpeed 8K618-T
PR = "r7"
LICENSE = "GPL-3.0-only"
LIC_FILES_CHKSUM = "file://${COMMON_LICENSE_DIR}/GPL-3.0-only;md5=c79ff39f19dfec6d293b95dea7b07891"

COMPATIBLE_MACHINE = "^allwinnersd$"
PACKAGE_ARCH = "${MACHINE_ARCH}"

SRC_URI = "file://allwinnersd-boxinfo"
S = "${UNPACKDIR}"
RDEPENDS:${PN} = "python3-core python3-crypt python3-fcntl"

do_install() {
    install -Dm0755 ${S}/allwinnersd-boxinfo ${D}${sysconfdir}/init.d/allwinnersd-boxinfo
    # The image's own receiver name, when neither the device tree nor Android name the box.
    sed -i -e 's/@DISPLAYBRAND@/${MACHINE_BRAND}/g' -e 's/@DISPLAYMODEL@/${MACHINE_NAME}/g' ${D}${sysconfdir}/init.d/allwinnersd-boxinfo
    grep -qx 'IMAGE_NAMES = ("${MACHINE_BRAND}", "${MACHINE_NAME}")' ${D}${sysconfdir}/init.d/allwinnersd-boxinfo
    # Before Enigma2 reads enigma.info, after the file systems are mounted.
    install -d ${D}${sysconfdir}/rcS.d
    ln -s ../init.d/allwinnersd-boxinfo ${D}${sysconfdir}/rcS.d/S41allwinnersd-boxinfo
}

FILES:${PN} = "${sysconfdir}/init.d ${sysconfdir}/rcS.d"

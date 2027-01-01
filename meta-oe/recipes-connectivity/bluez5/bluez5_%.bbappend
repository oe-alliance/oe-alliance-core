FILESEXTRAPATHS:prepend := "${THISDIR}/${PN}:"

# BlueZ ships attach drivers for ST, TI, Atheros, Qualcomm, Intel and Broadcom
# but none for Realtek, which receivers with a built-in Realtek module need.
SRC_URI:append = " file://0001-tools-Add-support-for-rtk_h5-type.patch \
                   file://0002-media-Fix-build-with-HFP-disabled.patch"
SRC_URI:append:gtmedia-combo = " file://bluez-40-Add-support-for-sprd-type-in-hciattach.patch"
SRC_URI:append:gtmedia-combo = " file://gtx-bluetooth-init.patch;apply=no"

# These libreader versions identify Bluetooth audio devices by their AVRCP
# input name, which must contain the remote Bluetooth address.
SRC_URI:append:sf8008 = " file://0002-avrcp-restore-address-input-name-for-libreader.patch"
SRC_URI:append:gbtrio4kpro = " file://0002-avrcp-restore-address-input-name-for-libreader.patch"
PACKAGE_ARCH:sf8008 = "${MACHINE_ARCH}"
PACKAGE_ARCH:gbtrio4kpro = "${MACHINEBUILD}"
PR:append:sf8008 = ".1"
PR:append:gbtrio4kpro = ".1"

# enigma2-plugin-extensions-btdevicesmanager depends on bluez-hcidump.
PROVIDES += "bluez-hcidump"
RPROVIDES:${PN} += "bluez-hcidump"

# Keep the profile set lean; oe-core enables the whole LE Audio stack by
# default, which no receiver uses. deprecated and tools are what build
# hciattach, so the Realtek driver above needs them.
PACKAGECONFIG ?= "\
    a2dp-profiles \
    avrcp-profiles \
    deprecated \
    hid-profiles \
    hog-profiles \
    network-profiles \
    obex-profiles \
    readline \
    tools \
    udev \
"

# oe-core 5.88 dropped this mapping although configure still supports it.
PACKAGECONFIG[deprecated] = "--enable-deprecated,--disable-deprecated"

do_install:append() {
    install -d ${D}${sysconfdir}/bluetooth/
    install -m 0644 ${S}/profiles/network/network.conf ${D}${sysconfdir}/bluetooth/
    install -m 0644 ${S}/profiles/input/input.conf ${D}${sysconfdir}/bluetooth/
    rm -f ${D}${sysconfdir}/bluetooth/main.conf
}

do_install:append:gtmedia-combo() {
    patch -p1 -d "${D}${sysconfdir}/init.d" < "${UNPACKDIR}/gtx-bluetooth-init.patch"
}

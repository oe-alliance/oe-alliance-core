SUMMARY = "Realtek RTL8812BU and RTL8822BU"
HOMEPAGE = "http://www.realtek.com.tw"
SECTION = "kernel/modules"
LICENSE = "GPL-2.0-only"
LIC_FILES_CHKSUM = "file://LICENSE;md5=ab842b299d0a92fb908d6eb122cd6de9"

DEPENDS = "bc-native"

# some of these sticks come up as a CD-ROM first
RDEPENDS:${PN} = "usb-modeswitch"

inherit gitpkgv module

PR = "r3"

SRCREV = "${AUTOREV}"
PV = "5.8.7+git"
PKGV = "5.8.7+git${GITPKGV}"
SRC_URI = "git://github.com/oe-alliance-drivers/rtl8822bu.git;protocol=https;branch=master;destsuffix=s"

# GTX vendor kernel compatibility.
# The GTX 5.15 kernel carries newer cfg80211 interfaces.
SRC_URI:append:gtmedia-combo = " file://0001-rtl88x2bu-gtx-cfg80211-backport.patch"
PR:append:gtmedia-combo = ".gtx1"
# The default unpack directory "sources" costs six more characters on every
# object path.
UNPACKDIR = "${WORKDIR}/u"

S = "${UNPACKDIR}/s"

require kcflags.inc

# WPA3-SAE; the driver leaves this path disabled unless we ask for it.
# USER_MODULE_NAME keeps the module named 8822bu, this tree would call it
# 88x2bu and rename the package with it.
EXTRA_OEMAKE = "KSRC=${STAGING_KERNEL_DIR} LINUX_SRC=${STAGING_KERNEL_DIR} KDIR=${STAGING_KERNEL_DIR} \
    USER_MODULE_NAME=8822bu USER_EXTRA_CFLAGS=-DCONFIG_KERNEL_PATCH_EXTERNAL_AUTH"

do_install() {
    install -d ${D}${nonarch_base_libdir}/modules/${KERNEL_VERSION}/kernel/drivers/net/wireless
    install -m 0644 ${S}/8822bu.ko ${D}${nonarch_base_libdir}/modules/${KERNEL_VERSION}/kernel/drivers/net/wireless
}

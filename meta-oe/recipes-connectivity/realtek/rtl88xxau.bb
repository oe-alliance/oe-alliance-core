SUMMARY = "Realtek RTL8811AU, RTL8812AU and RTL8821AU"
HOMEPAGE = "http://www.realtek.com.tw"
SECTION = "kernel/modules"
LICENSE = "GPL-2.0-only"
LIC_FILES_CHKSUM = "file://LICENSE;md5=b1918d7d89f091725a3188ff95f7c72b"

DEPENDS = "bc-native"

inherit gitpkgv module

PR = "r2"

SRCREV = "${AUTOREV}"
PV = "5.6.4.2+git"
PKGV = "5.6.4.2+git${GITPKGV}"
SRC_URI = "git://github.com/oe-alliance-drivers/rtl8812au.git;protocol=https;branch=master;destsuffix=s"

# GTX vendor kernel compatibility.
SRC_URI:append:gtmedia-combo = " file://0001-gtx-cfg80211-backport.patch"
# The default unpack directory "sources" costs six more characters on every
# object path.
UNPACKDIR = "${WORKDIR}/u"

S = "${UNPACKDIR}/s"

require kcflags.inc

# WPA3-SAE; the driver leaves this path disabled unless we ask for it.
EXTRA_OEMAKE = "KSRC=${STAGING_KERNEL_DIR} LINUX_SRC=${STAGING_KERNEL_DIR} KDIR=${STAGING_KERNEL_DIR} \
    USER_EXTRA_CFLAGS=-DCONFIG_KERNEL_PATCH_EXTERNAL_AUTH"

do_install() {
    install -d ${D}${nonarch_base_libdir}/modules/${KERNEL_VERSION}/kernel/drivers/net/wireless
    install -m 0644 ${S}/8812au.ko ${D}${nonarch_base_libdir}/modules/${KERNEL_VERSION}/kernel/drivers/net/wireless
}

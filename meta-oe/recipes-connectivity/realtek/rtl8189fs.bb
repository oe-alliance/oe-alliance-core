SUMMARY = "Realtek RTL8189FS/RTL8189FTV SDIO wireless driver"
DESCRIPTION = "Out-of-tree Realtek driver for the RTL8189FS and RTL8189FTV SDIO WLAN chips \
(8189fs.ko), as found in S905X boxes such as the Mutant Legend. Linux has no driver for them."
HOMEPAGE = "https://github.com/jwrdegoede/rtl8189ES_linux"
SECTION = "kernel/modules"
LICENSE = "GPL-2.0-only"
LIC_FILES_CHKSUM = "file://ifcfg-wlan0;md5=a84acae65af4b2d44d5035aa9f63cd85"

DEPENDS = "bc-native"

inherit module

PV = "5.7.9+git"
# Branch rtl8189fs, with the Linux 7.3 changes.
SRCREV = "13bbdbc750bfaa37ff47dff063edcc857fad0584"
SRC_URI = "git://github.com/jwrdegoede/rtl8189ES_linux.git;protocol=https;branch=rtl8189fs;destsuffix=s"
SRC_URI:append:gtmedia-combo = " file://0001-rtl8189fs-gtx-cfg80211-backport.patch file://0002-rtl8189fs-import-vfs-namespace.patch"

S = "${UNPACKDIR}/s"

require kcflags.inc

# No platform is selected in the Makefile: it takes the kernel tree and the toolchain from
# the make command line. Concurrent mode off (USER_EXTRA_CFLAGS comes after its -D): it adds
# a second interface, wlan1, which the Enigma2 network setup would offer as a second adapter.
EXTRA_OEMAKE = "KSRC=${STAGING_KERNEL_BUILDDIR} ARCH=${ARCH} CROSS_COMPILE=${TARGET_PREFIX} \
    CONFIG_RTW_DEBUG=n USER_EXTRA_CFLAGS=-UCONFIG_CONCURRENT_MODE"

do_install() {
    install -d ${D}${nonarch_base_libdir}/modules/${KERNEL_VERSION}/kernel/drivers/net/wireless
    install -m 0644 ${S}/8189fs.ko ${D}${nonarch_base_libdir}/modules/${KERNEL_VERSION}/kernel/drivers/net/wireless
}

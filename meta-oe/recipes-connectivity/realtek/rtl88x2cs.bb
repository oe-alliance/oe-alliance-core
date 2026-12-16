SUMMARY = "Realtek RTL8822CS SDIO wireless driver"
DESCRIPTION = "Out-of-tree Realtek driver for the RTL8822CS SDIO WLAN chip (88x2cs.ko), \
as found in S905X4 boxes. Linux 5.15 has no SDIO driver for it."
HOMEPAGE = "https://github.com/jethome-ru/rtl88x2cs"
SECTION = "kernel/modules"
LICENSE = "GPL-2.0-only"
LIC_FILES_CHKSUM = "file://ifcfg-wlan0;md5=a84acae65af4b2d44d5035aa9f63cd85"

DEPENDS = "bc-native"

inherit module

PV = "5.15.8+git"
SRCREV = "0f47a04a5d45245649dbe9030977d758a6de3713"
SRC_URI = "git://github.com/jethome-ru/rtl88x2cs.git;protocol=https;branch=tune_for_jethub;destsuffix=s"
SRC_URI:append:gtmedia-combo = " file://0001-rtl88x2cs-gtx-cfg80211-backport.patch file://0002-rtl88x2cs-import-vfs-namespace.patch"

UNPACKDIR = "${WORKDIR}/u"
S = "${UNPACKDIR}/s"

require kcflags.inc

# The I386_PC platform is the generic one: it only takes ARCH, CROSS_COMPILE and the
# kernel tree from the make command line. WPA3-SAE needs the external auth path.
EXTRA_OEMAKE = "KSRC=${STAGING_KERNEL_DIR} KERNEL_BUILD_PATH=${STAGING_KERNEL_BUILDDIR} \
    KVER=${KERNEL_VERSION} USER_EXTRA_CFLAGS=-DCONFIG_KERNEL_PATCH_EXTERNAL_AUTH"

do_install() {
    install -d ${D}${nonarch_base_libdir}/modules/${KERNEL_VERSION}/kernel/drivers/net/wireless
    install -m 0644 ${S}/88x2cs.ko ${D}${nonarch_base_libdir}/modules/${KERNEL_VERSION}/kernel/drivers/net/wireless
}

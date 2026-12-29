SUMMARY = "dmxcsa - in-kernel CSA-ALT descrambler"
DESCRIPTION = "The dmxcsa kernel module, built against the kernel of the box, \
and the init script that loads it at boot."
SECTION = "kernel/modules"
LICENSE = "GPL-2.0-or-later"
LIC_FILES_CHKSUM = "file://../LICENSE;md5=570a9b3749dd0463a1778803b12a6dce"

inherit module gittag update-rc.d

# one module per box, also where boxes share a machine
PACKAGE_ARCH = "${MACHINEBUILD}"

SRC_URI = "gitsm://github.com/oe-alliance-kernels/dmxcsa-modules.git;protocol=https;branch=master \
	file://dmxcsa.init \
"
SRCREV = "${AUTOREV}"
PV = "git"
PKGV = "${GITPKGVTAG}"

S = "${UNPACKDIR}/${BP}/src"

MAKE_TARGETS = "modules"
MODULES_INSTALL_TARGET = "modules_install"
MODULE_NAME = "dmxcsa"

EXTRA_OEMAKE += "KERNELDIR=${STAGING_KERNEL_DIR}"
# the box name and the machine it is built for, for the per-box exceptions in
# src/Makefile
EXTRA_OEMAKE += "DMXCSA_BOX=${MACHINEBUILD} DMXCSA_MACHINE=${MACHINE}"

# older kernels do not build with the C23 default of current gcc
export KCFLAGS = "-std=gnu17"

do_install:append() {
	install -d ${D}${sysconfdir}/init.d
	install -m 0755 ${UNPACKDIR}/dmxcsa.init ${D}${sysconfdir}/init.d/dmxcsa
}

# the module goes into kernel-module-dmxcsa-<kernel version>, the init script
# into ${PN}, which pulls the module in
KERNEL_MODULES_META_PACKAGE = "${PN}"
FILES:${PN} = "${sysconfdir}/init.d/dmxcsa"

# the monitor plugin from the same repository comes along; dmxcsa installs
# without it too
RRECOMMENDS:${PN} += "enigma2-plugin-extensions-dmxcsamonitor"

# takes over from the installer package of the release
RREPLACES:kernel-module-dmxcsa-${KERNEL_VERSION} = "kernel-module-dmxcsa"
RCONFLICTS:kernel-module-dmxcsa-${KERNEL_VERSION} = "kernel-module-dmxcsa"

INITSCRIPT_NAME = "dmxcsa"
INITSCRIPT_PARAMS = "start 66 S ."

# update-rc.d starts it only for the running runlevel, never for S
pkg_postinst:${PN}() {
if [ -z "$D" ] && [ -x /etc/init.d/dmxcsa ]; then
	/etc/init.d/dmxcsa start
fi
}

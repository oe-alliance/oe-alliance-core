SUMMARY = "crust, the SCP firmware for the AR100 of the Allwinner H6 (allwinnersd)"
DESCRIPTION = "crust runs on the AR100 management processor next to the ARM cores. BL31 \
(tf-a-allwinnersd) hands it PSCI system suspend, power off and reset over SCPI when it finds \
crust in SRAM A2. After power off crust keeps watching the remote control and the RTC alarm \
and starts the box again on a power key or the alarm: the deep standby of Enigma2 with \
wakeup (allwinnersd-wakeup). One scp.bin per box profile that has a crust config \
allwinnersd_<profile>_defconfig here; u-boot-allwinnersd puts it into the FIT image next to \
BL31. The OpenRISC toolchain of Bootlin is used for the build only."
HOMEPAGE = "https://github.com/crust-firmware/crust"
LICENSE = "BSD-3-Clause OR GPL-2.0-only"
LIC_FILES_CHKSUM = "file://LICENSE.md;md5=067c70adcecb42b71c442bd4bcde626c"

COMPATIBLE_MACHINE = "^allwinnerh6$"
PACKAGE_ARCH = "${MACHINE_ARCH}"
# A firmware for another CPU (or1k): no target toolchain or C library. Kconfig needs flex
# and bison on the build host.
INHIBIT_DEFAULT_DEPS = True
DEPENDS = "bison-native flex-native"

# Release 0.6 (as LibreELEC) and "Makefile: Disable stack protector", which compilers that
# enable it by default need.
PV = "0.6+git"
SRCREV = "499a362645e6ce6ac1fd8ea8d0f25d4df6690688"
OR1K_TOOLCHAIN = "openrisc--musl--stable-2026.08-1"
SRC_URI = "git://github.com/crust-firmware/crust.git;protocol=https;branch=master \
    https://toolchains.bootlin.com/downloads/releases/toolchains/openrisc/tarballs/${OR1K_TOOLCHAIN}.tar.xz;name=or1k;subdir=or1k \
    file://0001-cir-wake-on-NEC-frames-and-on-scan-codes-kept-in-the.patch \
    file://0002-debug-keep-the-NUL-of-the-digit-table.patch \
    file://0003-system-make-the-PMIC-reboot-optional.patch \
    file://allwinnersd_infinity_dark_defconfig \
    "
SRC_URI[or1k.sha256sum] = "5ab8ecde0742bb0e80eafeebf6bdefb3685e8832f744e286689e47ee51db955d"
S = "${UNPACKDIR}/${BB_GIT_DEFAULT_DESTSUFFIX}"
B = "${WORKDIR}/build"

inherit deploy

# The box profiles (ALLWINNERSD_PROFILES) with a crust config; the others boot without SCP
# firmware, and BL31 then powers the cores and the PMIC itself.
CRUST_PROFILES ??= "infinity-dark"

# crust sets its own flags; the build host compiles Kconfig.
CFLAGS[unexport] = True
CPPFLAGS[unexport] = True
LDFLAGS[unexport] = True
AS[unexport] = True
LD[unexport] = True
OR1K_PREFIX = "${UNPACKDIR}/or1k/${OR1K_TOOLCHAIN}/bin/or1k-buildroot-linux-musl-"
EXTRA_OEMAKE = 'CROSS_COMPILE=${OR1K_PREFIX} BUILDCC="${BUILD_CC}" BUILDAR="${BUILD_AR}" \
    LEX=flex YACC=bison V=1'

do_configure[noexec] = True
do_compile[cleandirs] = "${B}"

# Kconfig keeps .config in the folder make runs in: one copy of the source per profile.
do_compile() {
    for profile in ${CRUST_PROFILES}; do
        config=allwinnersd_$(echo $profile | tr - _)_defconfig
        mkdir -p ${B}/$profile
        cp -r ${S}/. ${B}/$profile/
        install -m 0644 ${UNPACKDIR}/$config ${B}/$profile/configs/$config
        oe_runmake -C ${B}/$profile $config
        oe_runmake -C ${B}/$profile scp
        test -s ${B}/$profile/build/scp/scp.bin
    done
}

# u-boot-allwinnersd takes scp.bin from its sysroot.
do_install() {
    for profile in ${CRUST_PROFILES}; do
        install -D -m 0644 ${B}/$profile/build/scp/scp.bin ${D}/firmware/allwinnersd/crust/$profile/scp.bin
    done
}
SYSROOT_DIRS += "/firmware"
FILES:${PN} = "/firmware"

do_deploy() {
    for profile in ${CRUST_PROFILES}; do
        install -D -m 0644 ${B}/$profile/build/scp/scp.bin ${DEPLOYDIR}/allwinnersd-crust/$profile/scp.bin
    done
}
addtask deploy after do_compile

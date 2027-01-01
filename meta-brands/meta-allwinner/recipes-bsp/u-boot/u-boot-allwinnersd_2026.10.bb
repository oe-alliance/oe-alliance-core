SUMMARY = "U-Boot for the Allwinner SD image, one boot loader per box profile"
DESCRIPTION = "U-Boot ${PV} with the LibreELEC Allwinner patches (LibreELEC.tv ${LIBREELEC_REV}) \
and the allwinnersd boards. A box profile is a defconfig allwinnersd_<profile>_defconfig: DRAM \
setup and PMIC voltages of the box for the SPL, and in preboot the profile name and the device \
tree of the box for the SD boot script. Each profile gives a u-boot-sunxi-with-spl.bin (SPL, \
TF-A BL31, crust for the AR100 if the profile has a crust config, U-Boot) for 8 KiB into the \
SD card. The U-Boot environment is never stored: the \
boot loader does not write to the eMMC of the box."
HOMEPAGE = "https://u-boot-project.org"
SECTION = "bootloaders"
LICENSE = "GPL-2.0-or-later"
LIC_FILES_CHKSUM = "file://Licenses/README;md5=2ca5f2c35c8cc335f0a19756634782f1"

COMPATIBLE_MACHINE = "^allwinnersd$"
PACKAGE_ARCH = "${MACHINE_ARCH}"
PROVIDES = "virtual/bootloader"

LIBREELEC_REV = "1049dcc"
# the release of OE-core's u-boot_2026.10, with its OpenSSL patch (the host tools would
# otherwise link against the ENGINE API, which OpenSSL no longer has)
FILESEXTRAPATHS:prepend := "${COREBASE}/meta/recipes-bsp/u-boot/files:"
SRCREV = "5508406582f6f7120dce0c4b3059819a41788db2"
SRC_URI = "git://git.u-boot-project.org/u-boot/u-boot.git;protocol=https;branch=main;tag=v${PV} \
    file://0001-Add-support-for-OpenSSL-Provider-API.patch \
    file://libreelec/0001-sunxi-Enable-SPL-FIT-loading-for-32-bit-SoCs.patch \
    file://libreelec/0002-sunxi-psci-Avoid-hanging-when-CPU-0-is-hot-unplugged.patch \
    file://libreelec/0003-remoteproc-Add-a-driver-for-the-Allwinner-AR100.patch \
    file://libreelec/0004-arm-dts-sunxi-h3-Add-nodes-for-AR100-remoteproc.patch \
    file://libreelec/0005-arm-psci-Add-definitions-for-PSCI-v1.1.patch \
    file://libreelec/0006-DO-NOT-MERGE-sunxi-Enable-remoteproc-on-H3.patch \
    file://libreelec/0007-sunxi-Add-OrangePi-3-LTS-board.patch \
    file://libreelec/0008-sunxi-mmc-increase-stabilization-delay-from-1ms-to-20ms.patch \
    file://libreelec/0009-sunxi-x96-mate-Ignore-microSD-card-detect.patch \
    file://libreelec/0010-sunxi-dram-only-probe-DRAM-inside-the-addressable-range.patch \
    file://libreelec/0011-sunxi-h616-Select-the-integrated-EPHY-from-the-SID.patch \
    file://0100-sunxi-H6-program-the-AXP805-in-SPL-add-the-Maxytec-Infinity-Dark.patch \
    "
SRC_URI:append:allwinnerh6 = " \
    file://0103-sunxi-H6-add-the-T95-Max.patch \
    "
# The H616 boxes (machine allwinnerh616); the boot loader of the H6 stays as it is.
SRC_URI:append:allwinnerh616 = " \
    file://0101-sunxi-H616-add-the-Mutant-XtreamZ.patch \
    file://0102-sunxi-H616-add-the-Axas-A1-HD-4K.patch \
    file://0104-sunxi-H616-add-the-X96Q-and-X96Q-Pro.patch \
    file://0105-sunxi-H616-add-the-Transpeed-8K618-T.patch \
    "
# The A523 boxes (machine allwinnera523)
SRC_URI:append:allwinnera523 = " \
    file://0106-sunxi-A523-add-the-X96Q-Pro-plus.patch \
    "
S = "${UNPACKDIR}/${BB_GIT_DEFAULT_DESTSUFFIX}"
B = "${WORKDIR}/build"

inherit deploy python3native pkgconfig

# binman (FIT image with BL31) and pylibfdt need pyelftools, setuptools and swig; the host
# tools (mkimage) build against OpenSSL and GnuTLS.
DEPENDS += "bc-native bison-native flex-native dtc-native python3-pyelftools-native \
    python3-setuptools-native swig-native openssl-native gnutls-native tf-a-allwinnersd"
# crust only on the H6: the H616 has no AR100, the A523 another core (RISC-V).
DEPENDS:append:allwinnerh6 = " crust-allwinnersd"

ALLWINNERSD_PROFILES ??= "infinity-dark"

EXTRA_OEMAKE = 'CROSS_COMPILE=${TARGET_PREFIX} V=1'
EXTRA_OEMAKE += 'CC="${TARGET_PREFIX}gcc ${TOOLCHAIN_OPTIONS} ${DEBUG_PREFIX_MAP}"'
EXTRA_OEMAKE += 'HOSTCC="${BUILD_CC} ${BUILD_CFLAGS} ${BUILD_LDFLAGS}"'
EXTRA_OEMAKE += 'STAGING_INCDIR=${STAGING_INCDIR_NATIVE} STAGING_LIBDIR=${STAGING_LIBDIR_NATIVE}'

do_configure[noexec] = True
do_compile[cleandirs] = "${B}"

do_compile() {
    unset LDFLAGS CFLAGS CPPFLAGS
    for profile in ${ALLWINNERSD_PROFILES}; do
        defconfig=allwinnersd_$(echo $profile | tr - _)_defconfig
        oe_runmake -C ${S} O=${B}/$profile $defconfig
        if grep -q '^CONFIG_MACH_SUN50I_H616=y' ${B}/$profile/.config; then
            plat=sun50i_h616
        elif grep -q '^CONFIG_MACH_SUN55I_A523=y' ${B}/$profile/.config; then
            plat=sun55i_a523
        else
            plat=sun50i_h6
        fi
        # The U-Boot environment of a profile must never go to a disk (eMMC).
        grep -q '^CONFIG_ENV_IS_NOWHERE=y' ${B}/$profile/.config
        if grep -q '^CONFIG_ENV_IS_IN_' ${B}/$profile/.config; then
            bbfatal "$profile: the U-Boot environment would be stored on a disk"
        fi
        # crust (crust-allwinnersd) for the profiles with a crust config: SPL loads it into
        # SRAM A2 (CONFIG_SUNXI_SCP_BASE, H6 only), BL31 finds it there and starts the AR100.
        scp=${RECIPE_SYSROOT}/firmware/allwinnersd/crust/$profile/scp.bin
        [ -s $scp ] || scp=/dev/null
        bbnote "$profile: SCP firmware $scp"
        oe_runmake -C ${S} O=${B}/$profile BL31=${RECIPE_SYSROOT}/firmware/allwinnersd/$plat/bl31.bin SCP=$scp
        test -s ${B}/$profile/u-boot-sunxi-with-spl.bin
    done
}

do_install[noexec] = True
ALLOW_EMPTY:${PN} = "1"

do_deploy() {
    for profile in ${ALLWINNERSD_PROFILES}; do
        install -D -m 0644 ${B}/$profile/u-boot-sunxi-with-spl.bin \
            ${DEPLOYDIR}/allwinnersd-u-boot/$profile/u-boot-sunxi-with-spl.bin
    done
}
addtask deploy after do_compile

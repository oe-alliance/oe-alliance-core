SUMMARY = "U-Boot for the GTMedia GTX Combo, started by the factory boot loader"
LICENSE = "GPL-2.0-or-later"
LIC_FILES_CHKSUM = "file://Licenses/README;md5=c7383a594871c03da76b3707929d2919"
COMPATIBLE_MACHINE = "^gtxcombo$"
PACKAGE_ARCH = "${MACHINE_ARCH}"

inherit gitpkgv python3native

# gtx-uboot-install is gtxuboot.py of gtx-recovery, which also uses it for the boot command.
SRC_URI = "git://github.com/oe-alliance-kernels/gtx-u-boot.git;protocol=https;branch=2015.01;name=uboot \
           git://github.com/oe-alliance/gtx-recovery.git;protocol=https;branch=master;name=recovery;destsuffix=gtx-recovery"
SRCREV_uboot = "${AUTOREV}"
SRCREV_recovery = "${AUTOREV}"
SRCREV_FORMAT = "uboot+recovery"
PKGV = "${PV}+git${GITPKGV}"
PR = "r1"

DEPENDS = "bison-native flex-native"

B = "${S}"
EXTRA_OEMAKE = 'CROSS_COMPILE=${TARGET_PREFIX} CC="${TARGET_PREFIX}gcc ${TOOLCHAIN_OPTIONS}" HOSTCC="${BUILD_CC} ${BUILD_CFLAGS} ${BUILD_LDFLAGS}"'

do_configure() {
    oe_runmake g12a_u212_v1_defconfig
}

do_compile() {
    unset LDFLAGS CFLAGS CPPFLAGS
    libgcc=$(${CC} -print-libgcc-file-name)
    oe_runmake PLATFORM_LIBGCC="$libgcc" PLATFORM_LIBS="$libgcc" u-boot.bin
    # 2 MiB image plus its CRC32 (big endian), as the factory boot loader checks it.
    ${PYTHON} -c 'import sys, zlib; d = open(sys.argv[1], "rb").read().ljust(0x200000, b"\0"); open(sys.argv[2], "wb").write(d + zlib.crc32(d).to_bytes(4, "big"))' build/u-boot.bin build/u-boot.img
}

do_install() {
    install -Dm0644 ${B}/build/u-boot.img ${D}${datadir}/gtx-uboot/u-boot.img
    install -Dm0755 ${UNPACKDIR}/gtx-recovery/gtxuboot.py ${D}${sbindir}/gtx-uboot-install
}

FILES:${PN} = "${datadir}/gtx-uboot ${sbindir}/gtx-uboot-install"
RDEPENDS:${PN} = "python3-core"
INSANE_SKIP:${PN} = "arch"

pkg_postinst_ontarget:${PN}() {
${sbindir}/gtx-uboot-install
}

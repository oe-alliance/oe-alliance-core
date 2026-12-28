SUMMARY = "Trusted Firmware-A (BL31) for the Allwinner SD image"
DESCRIPTION = "BL31 of TF-A ${PV} for the Allwinner SoCs of the allwinnersd image, with the \
LibreELEC patch (LibreELEC.tv ${LIBREELEC_REV}, projects/Allwinner/patches/atf). U-Boot \
(u-boot-allwinnersd) puts it into the FIT image next to itself. With crust in SRAM A2 \
(crust-allwinnersd, box profiles with a crust config) BL31 starts the AR100 and hands it \
system suspend, power off and reset over SCPI; without it PSCI powers the cores and the PMIC \
from BL31."
HOMEPAGE = "https://www.trustedfirmware.org/projects/tf-a/"
LICENSE = "BSD-3-Clause"
LIC_FILES_CHKSUM = "file://docs/license.rst;md5=6ed7bace7b0bc63021c6eba7b524039e"

COMPATIBLE_MACHINE = "^allwinnersd$"
PACKAGE_ARCH = "${MACHINE_ARCH}"

LIBREELEC_REV = "1049dcc"
# the release LibreELEC builds (as archive v2.15.0, sha256 67b772aa...)
SRC_URI = "git://github.com/TrustedFirmware-A/trusted-firmware-a.git;protocol=https;nobranch=1;tag=v${PV} \
    file://libreelec/0001-sunxi-Don-t-enable-referenced-regulators.patch \
    file://allwinnersd/0001-feat-allwinner-h616-wake-from-power-off-on-the-remote-and-the-RTC.patch \
    "
SRCREV = "da738d5eae93af342fdc4995dd3c05acb4c9d757"
# r1: the H616 (no AR100 for crust) wakes from power off on the keys of the remote in
#     the RTC and on the RTC alarm, as the BL31 of the vendor
# r2: the wait leaves in the RTC how far it came and what woke the board, the
#     watchdog starts the board again from a wait that hangs
PR = "r2"
S = "${UNPACKDIR}/${BB_GIT_DEFAULT_DESTSUFFIX}"
B = "${WORKDIR}/build"

inherit deploy

# H6 now, H616/H618 for the later profiles
TFA_PLATFORMS ?= "sun50i_h6 sun50i_h616"

# A standalone firmware: TF-A sets its own flags. The linker comes from the C compiler,
# objcopy and objdump would otherwise be the host's.
CFLAGS[unexport] = "1"
CPPFLAGS[unexport] = "1"
LDFLAGS[unexport] = "1"
AS[unexport] = "1"
LD[unexport] = "1"
EXTRA_OEMAKE = "CROSS_COMPILE=${TARGET_PREFIX} OC=${TARGET_PREFIX}objcopy OD=${TARGET_PREFIX}objdump \
    DEBUG=0 V=1 BUILD_BASE=${B}"

do_configure[noexec] = "1"
do_compile[cleandirs] = "${B}"

do_compile() {
    for plat in ${TFA_PLATFORMS}; do
        oe_runmake -C ${S} PLAT=$plat bl31
        test -s ${B}/$plat/release/bl31.bin
    done
}

# u-boot-allwinnersd takes BL31 from its sysroot.
do_install() {
    for plat in ${TFA_PLATFORMS}; do
        install -D -m 0644 ${B}/$plat/release/bl31.bin ${D}/firmware/allwinnersd/$plat/bl31.bin
    done
}
SYSROOT_DIRS += "/firmware"
FILES:${PN} = "/firmware"

do_deploy() {
    for plat in ${TFA_PLATFORMS}; do
        install -D -m 0644 ${B}/$plat/release/bl31.bin ${DEPLOYDIR}/allwinnersd-tf-a/$plat/bl31.bin
    done
}
addtask deploy after do_compile

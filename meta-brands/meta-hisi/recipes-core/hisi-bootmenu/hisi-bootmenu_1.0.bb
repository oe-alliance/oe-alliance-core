SUMMARY = "Boot menu of the HiSilicon SD kernels on the TV and on the front display"
DESCRIPTION = "Runs in the initramfs. The screens are those of OpenRecoveryManager (LVGL), the display and HDMI \
part is the one of hisi-reader. The package hisi-recovery-ui has the same screens as a library for the recovery."
LICENSE = "GPL-3.0-only"
LIC_FILES_CHKSUM = "file://LICENSE;md5=1ebbd3e34237af26da5dc08a4e440464"
COMPATIBLE_MACHINE = "^(abcomtwo|xsariusq8)$"
PACKAGE_ARCH = "${MACHINE_ARCH}"
DEPENDS = "hisi-libs hisi-dvb"
RDEPENDS:${PN} = "hisi-libs"

FILESEXTRAPATHS:prepend := "${THISDIR}/../../recipes-multimedia/hisi-reader/hisi-reader/src:"

# A fixed revision like wetek-recovery and gtx-recovery, the first one with the switch TITLE.
SRC_URI = "gitsm://github.com/oe-alliance/OpenRecoveryManager.git;protocol=https;nobranch=1 \
    file://hisi-bootmenu.c \
    file://hisi-recovery-ui.c \
    file://hisi-screen.c \
    file://hisi-screen.h \
    file://sdk_display.c \
    file://sdk_display.h \
"
SRCREV = "167f8cef26ed776de788eee5589c0231dd10ab13"
PV = "1.0+git"
S = "${UNPACKDIR}/${BB_GIT_DEFAULT_DESTSUFFIX}"
B = "${S}"

HISI_RECEIVER_NAME ?= "${MACHINE_NAME}"
HISI_RECEIVER_NAME:abcomtwo = "AB-COM Two"
HISI_RECEIVER_NAME:xsariusq8 = "Xsarius Q8"

do_configure() {
    for file in hisi-bootmenu.c hisi-recovery-ui.c hisi-screen.c hisi-screen.h sdk_display.c sdk_display.h; do
        install -m 0644 ${UNPACKDIR}/$file ${S}/src/
    done
}

do_compile() {
    # in the environment, the Makefile adds its own ones
    export CPPFLAGS="-I${STAGING_INCDIR}/hisi -I${STAGING_INCDIR}/hisi-dvb"
    # one set of object files for the program and the library
    export CFLAGS="${CFLAGS} -Os -fPIC -fvisibility=hidden"
    screen="src/hisi-screen.c src/sdk_display.c src/ui.c src/i18n.c src/process.c"
    sdk="-Wl,--no-as-needed -lhi_msp -lhi_common -Wl,--as-needed"
    export LDFLAGS="${LDFLAGS} $sdk"
    oe_runmake TITLE="${HISI_RECEIVER_NAME}" PROGRAM=hisi-bootmenu SOURCES="src/hisi-bootmenu.c $screen" hisi-bootmenu
    export LDFLAGS="$LDFLAGS -shared -Wl,-z,defs -Wl,-soname,libhisi-recovery-ui.so"
    oe_runmake TITLE="${HISI_RECEIVER_NAME}" PROGRAM=libhisi-recovery-ui.so SOURCES="src/hisi-recovery-ui.c $screen" libhisi-recovery-ui.so
}

do_install() {
    install -Dm0755 ${B}/hisi-bootmenu ${D}${sbindir}/hisi-bootmenu
    install -Dm0755 ${B}/libhisi-recovery-ui.so ${D}${libdir}/libhisi-recovery-ui.so
}

SYSROOT_DIRS += "${sbindir}"
PACKAGES =+ "hisi-recovery-ui"
FILES_SOLIBSDEV = ""
FILES:hisi-recovery-ui = "${libdir}/libhisi-recovery-ui.so"
RDEPENDS:hisi-recovery-ui = "hisi-libs"

SUMMARY = "Boot menu screens of the generic Allwinner SD card"
LICENSE = "GPL-3.0-only"
LIC_FILES_CHKSUM = "file://LICENSE;md5=1ebbd3e34237af26da5dc08a4e440464"
COMPATIBLE_MACHINE = "^allwinnersd$"
PACKAGE_ARCH = "${MACHINE_ARCH}"
DEPENDS = "gettext-native"

# Same OpenRecoveryManager (LVGL) revision as gtx-recovery and amlx3sd-recovery-ui.
SRC_URI = "gitsm://github.com/oe-alliance/OpenRecoveryManager.git;protocol=https;nobranch=1 \
    file://allwinnersd-ui.c"
SRCREV = "fa5c8b14f5fff3e409ffa768b2763db3c6688197"
PV = "1.0+git"
S = "${UNPACKDIR}/${BB_GIT_DEFAULT_DESTSUFFIX}"
B = "${S}"

ALLWINNERSD_RECEIVER_NAME ?= "${MACHINE_NAME}"

do_compile() {
    install -m 0644 ${UNPACKDIR}/allwinnersd-ui.c ${S}/src/allwinnersd-ui.c
    sed -i 's/^#define RECEIVER_NAME "@RECEIVER@"$/#define RECEIVER_NAME "${ALLWINNERSD_RECEIVER_NAME}"/' ${S}/src/allwinnersd-ui.c
    grep -qx '#define RECEIVER_NAME "${ALLWINNERSD_RECEIVER_NAME}"' ${S}/src/allwinnersd-ui.c
    oe_runmake PROGRAM=libawsd-ui.so SOURCES="src/allwinnersd-ui.c src/ui.c src/i18n.c src/process.c" \
        CFLAGS="${CFLAGS} -Os -fPIC -fvisibility=hidden -std=c11" LIBRARY_CFLAGS="${CFLAGS} -Os -fPIC -fvisibility=hidden -std=gnu11" \
        LDFLAGS="${LDFLAGS} -shared -Wl,-z,defs,-soname,libawsd-ui.so" libawsd-ui.so
}
do_install() {
    install -Dm0755 ${B}/libawsd-ui.so ${D}${libdir}/libawsd-ui.so
}
FILES_SOLIBSDEV = ""
FILES:${PN} += "${libdir}/libawsd-ui.so"

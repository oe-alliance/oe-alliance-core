SUMMARY = "Boot menu and recovery screens for the generic Amlogic SD images"
LICENSE = "GPL-3.0-only"
LIC_FILES_CHKSUM = "file://LICENSE;md5=1ebbd3e34237af26da5dc08a4e440464"
# SD images on the vendor kernel (amlsd) and on the mainline kernel (amlgx)
COMPATIBLE_MACHINE = "^(amlsd|amlgx)$"
PACKAGE_ARCH = "${MACHINE_ARCH}"
DEPENDS = "gettext-native"

# Same OpenRecoveryManager (LVGL) revision as gtx-recovery.
SRC_URI = "gitsm://github.com/oe-alliance/OpenRecoveryManager.git;protocol=https;nobranch=1 \
    file://amlx3sd-ui.c"
SRCREV = "fa5c8b14f5fff3e409ffa768b2763db3c6688197"
PV = "1.0+git"
PR = "r2"
S = "${UNPACKDIR}/${BB_GIT_DEFAULT_DESTSUFFIX}"
B = "${S}"

do_compile() {
    install -m 0644 ${UNPACKDIR}/amlx3sd-ui.c ${S}/src/amlx3sd-ui.c
    sed -i 's/^#define RECEIVER_NAME "@RECEIVER@"$/#define RECEIVER_NAME "${AMLSD_RECEIVER_NAME}"/' ${S}/src/amlx3sd-ui.c
    grep -qx '#define RECEIVER_NAME "${AMLSD_RECEIVER_NAME}"' ${S}/src/amlx3sd-ui.c
    oe_runmake PROGRAM=libamlx3sd-ui.so SOURCES="src/amlx3sd-ui.c src/ui.c src/i18n.c src/process.c" \
        CFLAGS="${CFLAGS} -Os -fPIC -fvisibility=hidden -std=c11" LIBRARY_CFLAGS="${CFLAGS} -Os -fPIC -fvisibility=hidden -std=gnu11" \
        LDFLAGS="${LDFLAGS} -shared -Wl,-z,defs,-soname,libamlx3sd-ui.so" libamlx3sd-ui.so
}
do_install() {
    install -Dm0755 ${B}/libamlx3sd-ui.so ${D}${libdir}/libamlx3sd-ui.so
}
FILES_SOLIBSDEV = ""
FILES:${PN} += "${libdir}/libamlx3sd-ui.so"

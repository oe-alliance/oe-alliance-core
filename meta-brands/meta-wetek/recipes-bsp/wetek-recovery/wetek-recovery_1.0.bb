SUMMARY = "Recovery of the WeTek Play2 and Hub: eMMC backup and restore, Enigma2 installation, multiboot"
DESCRIPTION = "Runs from RAM out of recovery.img (wetek-recovery-image). The screen \
is the user interface of OpenRecoveryManager (LVGL on /dev/fb0) as in the \
recovery of the GT Combo (oe-alliance/gtx-recovery), the menus are \
wetek-recovery.py. docs/RECOVERY.md"
LICENSE = "GPL-3.0-only AND GPL-3.0-or-later"
LIC_FILES_CHKSUM = "file://${UNPACKDIR}/orm/LICENSE;md5=1ebbd3e34237af26da5dc08a4e440464 \
    file://${COMMON_LICENSE_DIR}/GPL-3.0-only;md5=c79ff39f19dfec6d293b95dea7b07891"
COMPATIBLE_MACHINE = "^wetek-gxbb$"
PACKAGE_ARCH = "${MACHINE_ARCH}"
PR = "r4"

# The interface library of OpenRecoveryManager with its LVGL submodule, at
# the revision the GT recovery uses
SRC_URI = "gitsm://github.com/oe-alliance/OpenRecoveryManager.git;protocol=https;nobranch=1;name=orm;destsuffix=orm \
    file://wetek-ui.c \
    file://wetek-recovery.py \
    file://rcteach.py \
    file://recovery-init.sh \
    file://recovery-network.sh \
"
SRCREV_orm = "fa5c8b14f5fff3e409ffa768b2763db3c6688197"
S = "${UNPACKDIR}/orm"

DEPENDS = "gettext-native"

do_configure[noexec] = True

do_compile() {
    sed 's/WeTek Play2/${WETEK_NAME}/' ${UNPACKDIR}/wetek-ui.c > ${S}/src/wetek-ui.c
    oe_runmake PROGRAM=libwetek-recovery-ui.so SOURCES="src/wetek-ui.c src/ui.c src/i18n.c src/process.c" \
        CFLAGS="${CFLAGS} -Os -fPIC -fvisibility=hidden -std=c11" \
        LIBRARY_CFLAGS="${CFLAGS} -Os -fPIC -fvisibility=hidden -std=gnu11" \
        LDFLAGS="${LDFLAGS} -shared -Wl,-z,defs,-soname,libwetek-recovery-ui.so" libwetek-recovery-ui.so
}

do_install() {
    install -D -m 0755 ${S}/libwetek-recovery-ui.so ${D}${libdir}/libwetek-recovery-ui.so
    install -D -m 0755 ${UNPACKDIR}/wetek-recovery.py ${D}${libdir}/wetek-recovery/wetek-recovery.py
    install -m 0644 ${UNPACKDIR}/rcteach.py ${D}${libdir}/wetek-recovery/rcteach.py
    # written for the Play2: name and machine of this box
    sed -i 's/WeTek Play2/${WETEK_NAME}/g; s/wetekplay2/${MACHINE}/g' ${D}${libdir}/wetek-recovery/wetek-recovery.py
    install -D -m 0755 ${UNPACKDIR}/recovery-init.sh ${D}${base_sbindir}/wetek-recovery-init
    install -D -m 0755 ${UNPACKDIR}/recovery-network.sh ${D}${sbindir}/wetek-recovery-network
}

FILES_SOLIBSDEV = ""
FILES:${PN} += "${libdir}/libwetek-recovery-ui.so ${libdir}/wetek-recovery"
RDEPENDS:${PN} = "python3-core python3-misc python3-crypt python3-ctypes python3-json python3-compression python3-netclient \
    python3-shell python3-threading python3-datetime python3-fcntl python3-io \
    busybox kmod tar bzip2 util-linux-blkid util-linux-sfdisk util-linux-addpart wetek-bootsync ir-keytable \
    dosfstools e2fsprogs-mke2fs e2fsprogs-e2fsck ca-certificates"

SUMMARY = "Remote controls of the first WeTek Play and WeTek Core"
DESCRIPTION = "remoteload puts the key tables of the remotes into the IR \
receiver driver of the kernel: that of the Play and that of the Play2, both \
at the same time. The tables have the key codes of Enigma2."
LICENSE = "GPL-2.0-only"
LIC_FILES_CHKSUM = "file://${COMMON_LICENSE_DIR}/GPL-2.0-only;md5=801f80980d171dd6425610833a22dbe6"

COMPATIBLE_MACHINE = "^wetek-linux310$"
PACKAGE_ARCH = "${MACHINE_ARCH}"
PR = "r2"

SRC_URI = " \
    file://remoteload.c \
    file://wetek.conf \
    file://wetek_play2.conf \
    file://wetekplay-remote.init \
"
S = "${UNPACKDIR}"

inherit update-rc.d

INITSCRIPT_NAME = "wetekplay-remote"
INITSCRIPT_PARAMS = "start 05 S ."

do_compile() {
    ${CC} ${CFLAGS} -Wall ${LDFLAGS} -o remoteload ${S}/remoteload.c
}

do_install() {
    install -D -m 0755 remoteload ${D}${bindir}/remoteload
    install -D -m 0644 ${S}/wetek.conf ${D}${sysconfdir}/amremote/wetek.conf
    install -m 0644 ${S}/wetek_play2.conf ${D}${sysconfdir}/amremote/wetek_play2.conf
    install -D -m 0755 ${S}/wetekplay-remote.init ${D}${sysconfdir}/init.d/wetekplay-remote
}

CONFFILES:${PN} = "${sysconfdir}/amremote/wetek.conf ${sysconfdir}/amremote/wetek_play2.conf"

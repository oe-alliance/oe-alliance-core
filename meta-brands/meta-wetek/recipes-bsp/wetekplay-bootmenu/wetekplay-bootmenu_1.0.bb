SUMMARY = "Boot menu of the first WeTek Play and WeTek Core"
DESCRIPTION = "bootmenu, a program for the initramfs in kernel.img, shows the \
images in the slots of the SD card with a countdown on the default one. It has \
the look of the menu of the WeTek Play2 (wetek-bootmenu): the wheel of \
oe-alliance/gtx-bootmenu, drawing and font of oe-alliance/dreambox-bootmenu. \
It also teaches other remote controls."
LICENSE = "GPL-3.0-only AND Apache-2.0"
LIC_FILES_CHKSUM = "file://${UNPACKDIR}/dream/LICENSE;md5=c79ff39f19dfec6d293b95dea7b07891 \
    file://${UNPACKDIR}/dream/fonts/LICENSE;md5=89aea4e17d99a7cacdbeed46a0096b10"
COMPATIBLE_MACHINE = "^wetek-linux310$"
PACKAGE_ARCH = "${MACHINE_ARCH}"
PR = "r2"

inherit python3native
DEPENDS = "python3-pillow-native"

SRC_URI = "git://github.com/oe-alliance/dreambox-bootmenu.git;protocol=https;nobranch=1;name=dream;destsuffix=dream \
    file://bootmenu.c \
"
SRCREV_dream = "e951143d33d2b7a16c2c781e77bae8186a8f34df"
S = "${UNPACKDIR}"
B = "${WORKDIR}/build"

do_configure[noexec] = True

do_compile() {
    ${PYTHON} ${S}/dream/mkfont.py --ascii ${S}/dream/fonts/Roboto-Regular.ttf ${B}/bootmenu-fonts.h \
        menu_active:40 menu_near:24 menu_far:20 menu_hint:16
    ${CC} ${CFLAGS} -std=gnu11 -Wall -I${B} -DRECEIVER_NAME='"${WETEK_NAME}"' ${LDFLAGS} -o bootmenu ${S}/bootmenu.c
}

do_install() {
    install -D -m 0755 ${B}/bootmenu ${D}${bindir}/bootmenu
}

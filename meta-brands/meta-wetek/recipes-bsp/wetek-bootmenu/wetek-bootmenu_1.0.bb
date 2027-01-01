SUMMARY = "Infrared boot menu of the WeTek Play2 and Hub"
DESCRIPTION = "bootmenu.bin, a standalone application for go of the WeTek \
U-Boot, shows the Enigma2 slots, the recovery and the other medium with a \
countdown on the default slot. Taken from the GT Combo (oe-alliance/gtx-bootmenu), \
drawing and font of oe-alliance/dreambox-bootmenu. docs/RECOVERY.md"
LICENSE = "GPL-3.0-only AND Apache-2.0"
LIC_FILES_CHKSUM = "file://${UNPACKDIR}/dream/LICENSE;md5=c79ff39f19dfec6d293b95dea7b07891 \
    file://${UNPACKDIR}/dream/fonts/LICENSE;md5=89aea4e17d99a7cacdbeed46a0096b10"
COMPATIBLE_MACHINE = "^wetek-gxbb$"
PACKAGE_ARCH = "${MACHINE_ARCH}"
PR = "r2"
inherit deploy nopackages python3native
DEPENDS = "python3-pillow-native"

SRC_URI = "git://github.com/oe-alliance/dreambox-bootmenu.git;protocol=https;nobranch=1;name=dream;destsuffix=dream \
    file://menu.c \
    file://startup.h \
    file://wheel.h \
    file://fat.h \
"
SRCREV_dream = "e951143d33d2b7a16c2c781e77bae8186a8f34df"
S = "${UNPACKDIR}"
B = "${WORKDIR}/build"

# Below the secure monitor carve-outs (0x5000000..0x7300000, BL31 and BL32),
# clear of the kernel (0x1200000, 0x8000000) and the boot script buffers
# (0x20000000 and up, make-bootscript.py)
WETEK_BOOTMENU_ADDR = "0x03000000"

do_configure[noexec] = True

do_compile() {
    python3 ${S}/dream/mkfont.py ${S}/dream/fonts/Roboto-Regular.ttf ${B}/wetek-fonts.h \
        wheel_active:60 wheel_near:36 wheel_far:29 wheel_hint:23
    ${CC} -Os -Wall -Wextra -Werror -Wno-unused-function -ffreestanding -fno-builtin \
        -fno-pic -fno-pie -fno-stack-protector -mgeneral-regs-only -mstrict-align -ffixed-x18 \
        -fno-asynchronous-unwind-tables -fno-unwind-tables -ffunction-sections -fdata-sections \
        -fno-tree-loop-distribute-patterns -mbranch-protection=none \
        -DRECEIVER_NAME='"${WETEK_NAME}"' -I${S}/dream/src -I${B} -nostdlib -static -no-pie -Wl,--build-id=none -Wl,--gc-sections \
        -Wl,-T,${S}/dream/src/menu.lds -Wl,--defsym,LOAD_ADDR=${WETEK_BOOTMENU_ADDR} \
        -o ${B}/bootmenu.elf ${S}/menu.c
    ${OBJCOPY} -O binary ${B}/bootmenu.elf ${B}/bootmenu.bin
    test $(stat -c %s ${B}/bootmenu.bin) -lt 1048576
}

do_install[noexec] = True

do_deploy() {
    install -D -m 0644 ${B}/bootmenu.bin ${DEPLOYDIR}/wetek-boot/bootmenu.bin
}
addtask deploy after do_compile before do_build

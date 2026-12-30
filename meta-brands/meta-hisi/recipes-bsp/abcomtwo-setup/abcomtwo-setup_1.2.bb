SUMMARY = "update.zip for the Android recovery of the AB-COM Two: sets up Enigma2 next to Android"
DESCRIPTION = "Shows a window on the TV, writes the boot image and the recovery to the eMMC and goes back to Android. \
No image needs it, build it with: bitbake abcomtwo-setup"
LICENSE = "GPL-3.0-only"
LIC_FILES_CHKSUM = "file://LICENSE;md5=1ebbd3e34237af26da5dc08a4e440464"
COMPATIBLE_MACHINE = "^abcomtwo$"
PACKAGE_ARCH = "${MACHINE_ARCH}"
EXCLUDE_FROM_WORLD = "1"
inherit deploy nopackages python3native
DEPENDS = "openssl-native"

# The screens of OpenRecoveryManager in the revision of hisi-bootmenu. testkey is the public test key of Android
# (platform/build, android-8.0.0_r36), the recovery of the box accepts packages signed with it.
SRC_URI = "gitsm://github.com/oe-alliance/OpenRecoveryManager.git;protocol=https;nobranch=1 \
    file://0001-ui-framebuffer-of-Android.patch \
    file://mkupdate.py \
    file://setup.c \
    file://setup-disk.c \
    file://setup-disk.h \
    file://testkey.pk8;unpack=0 \
    file://testkey.x509.pem \
"
SRCREV = "167f8cef26ed776de788eee5589c0231dd10ab13"
S = "${UNPACKDIR}/${BB_GIT_DEFAULT_DESTSUFFIX}"
B = "${S}"

SETUP_IMAGES = "${DEPLOY_DIR_IMAGE}/exrootfs-${MACHINE}.img=abcom-kernel.img ${DEPLOY_DIR_IMAGE}/recovery-${MACHINE}.img=abcom-recovery.img"

do_configure() {
    install -m 0644 ${UNPACKDIR}/setup.c ${UNPACKDIR}/setup-disk.c ${UNPACKDIR}/setup-disk.h ${S}/src/
}

# setup_program NAME TITLE [OPTION]: static, the recovery has no libraries for it
setup_program() {
    rm -f ${S}/src/*.o
    CPPFLAGS="-DVERSION='\"${PV}\"' $3" LDFLAGS="${LDFLAGS} -static" oe_runmake TITLE="$2" PROGRAM=$1 \
        SOURCES="src/setup.c src/setup-disk.c src/ui.c src/i18n.c src/process.c" $1
    ${STRIP} $1
}

do_compile[depends] += "abcomtwo-bootimage:do_deploy hisi-recovery-image:do_image_complete"
do_compile() {
    export CFLAGS="${CFLAGS} -Os"
    setup_program setup "AB-COM Two   Enigma2 setup"
    setup_program setup-test "AB-COM Two   Test, nothing is written" -DDRY_RUN
    for name in setup setup-test; do
        install -d ${B}/out/$name
        ${PYTHON} ${UNPACKDIR}/mkupdate.py build ${B}/out/$name/update.zip --binary ${B}/$name \
            --cert ${UNPACKDIR}/testkey.x509.pem --key ${UNPACKDIR}/testkey.pk8 ${SETUP_IMAGES}
        ${PYTHON} ${UNPACKDIR}/mkupdate.py verify ${B}/out/$name/update.zip --cert ${UNPACKDIR}/testkey.x509.pem
        (cd ${B}/out/$name && sha256sum update.zip > update.zip.sha256)
    done
}

do_install[noexec] = "1"

# The name on the USB stick has to be update.zip, so both packages have a directory of their own.
do_deploy() {
    for name in setup setup-test; do
        install -d ${DEPLOYDIR}/${MACHINE}-$name
        install -m 0644 ${B}/out/$name/update.zip ${B}/out/$name/update.zip.sha256 ${DEPLOYDIR}/${MACHINE}-$name/
    done
}
addtask deploy after do_compile before do_build

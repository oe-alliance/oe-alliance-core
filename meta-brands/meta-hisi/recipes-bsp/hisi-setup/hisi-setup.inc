# update.zip for the Android recovery of a HiSilicon receiver. The recipe of the machine sets SUMMARY, COMPATIBLE_MACHINE,
# SETUP_BOARD, SETUP_FILES and setup_packages(), and it has the version that the window shows.
DESCRIPTION = "Shows a window on the TV, writes the boot image and the recovery to the eMMC or goes back to Android. \
No image needs it, build it with: bitbake ${BPN}"
LICENSE = "GPL-3.0-only"
LIC_FILES_CHKSUM = "file://LICENSE;md5=1ebbd3e34237af26da5dc08a4e440464"
PACKAGE_ARCH = "${MACHINE_ARCH}"
EXCLUDE_FROM_WORLD = True
inherit deploy nopackages python3native
DEPENDS = "openssl-native"

# The screens of OpenRecoveryManager in the revision of hisi-bootmenu. testkey is the public test key of Android
# (platform/build, android-8.0.0_r36), the recovery of these receivers accepts packages signed with it.
SRC_URI = "gitsm://github.com/oe-alliance/OpenRecoveryManager.git;protocol=https;nobranch=1 \
    file://0001-ui-framebuffer-of-Android.patch \
    file://mkupdate.py \
    file://setup.c \
    file://setup-board.h \
    file://setup-disk.c \
    file://setup-disk.h \
    file://testkey.pk8;unpack=0 \
    file://testkey.x509.pem \
"
SRCREV = "167f8cef26ed776de788eee5589c0231dd10ab13"
S = "${UNPACKDIR}/${BB_GIT_DEFAULT_DESTSUFFIX}"
B = "${S}"

# SETUP_BOARD: BOARD_... in setup-board.h, which also has SETUP_FILES, the start of the names in the package
SETUP_IMAGES = "${DEPLOY_DIR_IMAGE}/exrootfs-${MACHINE}.img=${SETUP_FILES}kernel.img ${DEPLOY_DIR_IMAGE}/recovery-${MACHINE}.img=${SETUP_FILES}recovery.img"

do_configure() {
    install -m 0644 ${UNPACKDIR}/setup.c ${UNPACKDIR}/setup-board.h ${UNPACKDIR}/setup-disk.c ${UNPACKDIR}/setup-disk.h ${S}/src/
}

# setup_package NAME TITLE OPTIONS [FILE=NAME...]: the program is static, the recovery has no libraries for it
setup_package() {
    name=$1 title=$2 options=$3
    shift 3
    rm -f ${S}/src/*.o
    CPPFLAGS="-DVERSION='\"${PV}\"' -D${SETUP_BOARD} $options" LDFLAGS="${LDFLAGS} -static" oe_runmake TITLE="$title" \
        PROGRAM=$name SOURCES="src/setup.c src/setup-disk.c src/ui.c src/i18n.c src/process.c" $name
    ${STRIP} $name
    install -d ${B}/out/$name
    ${PYTHON} ${UNPACKDIR}/mkupdate.py build ${B}/out/$name/update.zip --binary ${B}/$name \
        --cert ${UNPACKDIR}/testkey.x509.pem --key ${UNPACKDIR}/testkey.pk8 "$@"
    ${PYTHON} ${UNPACKDIR}/mkupdate.py verify ${B}/out/$name/update.zip --cert ${UNPACKDIR}/testkey.x509.pem
    (cd ${B}/out/$name && sha256sum update.zip > update.zip.sha256)
}

# setup_packages of the recipe makes them
do_compile[depends] += "${HISI_BOOTIMAGE}:do_deploy hisi-recovery-image:do_image_complete"
do_compile() {
    export CFLAGS="${CFLAGS} -Os"
    rm -rf ${B}/out
    setup_packages
}

do_install[noexec] = True

# The name on the USB stick has to be update.zip, so every package has a directory of its own.
do_deploy() {
    for name in $(ls ${B}/out); do
        install -d ${DEPLOYDIR}/${MACHINE}-$name
        install -m 0644 ${B}/out/$name/update.zip ${B}/out/$name/update.zip.sha256 ${DEPLOYDIR}/${MACHINE}-$name/
    done
}
addtask deploy after do_compile before do_build

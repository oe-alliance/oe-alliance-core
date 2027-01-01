SUMMARY = "Multiboot support for the first WeTek Play and WeTek Core: slot initramfs init and slot detection"
DESCRIPTION = "wetekplay-slot-init is the /init of the initramfs in \
kernel.img: it picks the slot from the STARTUP files of the boot partition, \
since the vendor U-Boot knows nothing of them, and starts it. \
wetekplay-multiboot tells Enigma2 the running slot (cmdline.txt)."
LICENSE = "MIT"
LIC_FILES_CHKSUM = "file://${COMMON_LICENSE_DIR}/MIT;md5=0835ade698e0bcf8506ecda2f7b4f302"
COMPATIBLE_MACHINE = "^wetek-linux310$"
PACKAGE_ARCH = "${MACHINE_ARCH}"
PR = "r10"

DEPENDS += "python3-pillow-native"
SRC_URI = "file://slot-init.sh file://wetekplay-multiboot file://make-splash.py"
S = "${UNPACKDIR}"

inherit python3native update-rc.d

PACKAGES =+ "wetekplay-slot-init"

do_configure[noexec] = True

# The splash artwork of the distribution's bootlogo recipe: openATV deploys
# splash1280.jpg for this box, the others have splash576.bmp only
do_compile[depends] += "${DISTRO_NAME}-bootlogo:do_deploy"
do_compile() {
    art="${DEPLOY_DIR_IMAGE}/splash1280.jpg"
    [ -f "$art" ] || art="${DEPLOY_DIR_IMAGE}/${@d.getVar('BOOTLOGO_FILENAME') or 'splash576.bmp'}"
    ${PYTHON} ${S}/make-splash.py "$art" ${B}/splash.bgra
}

do_install() {
    install -D -m 0755 ${S}/slot-init.sh ${D}/init
    install -m 0644 ${B}/splash.bgra ${D}/splash.bgra
    install -D -m 0755 ${S}/wetekplay-multiboot ${D}${sysconfdir}/init.d/wetekplay-multiboot
}

FILES:wetekplay-slot-init = "/init /splash.bgra"
RDEPENDS:wetekplay-slot-init = "busybox wetekplay-bootmenu wetekplay-amremote"
RDEPENDS:${PN} = "util-linux-blkid"

INITSCRIPT_NAME = "wetekplay-multiboot"
# after the root resize (S37 wetek-resizerootfs is in the same level) and
# before Enigma2 reads the slots
INITSCRIPT_PARAMS = "start 41 S ."

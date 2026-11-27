SUMMARY = "Boot files for the GTMedia GT Combo SD card"
LICENSE = "GPL-3.0-only"
LIC_FILES_CHKSUM = "file://LICENSE;md5=1ebbd3e34237af26da5dc08a4e440464"
COMPATIBLE_MACHINE = "^gtcombo$"
PACKAGE_ARCH = "${MACHINE_ARCH}"
inherit gitpkgv deploy python3native

# The shared bootImage helper produces the Android v0 header expected by BL33.
SRC_URI = "git://github.com/oe-alliance/gtx-recovery.git;protocol=https;branch=master file://sdboot.cmd.in"
SRCREV = "${AUTOREV}"
PV = "git"
PKGV = "git${GITPKGV}"
PR = "r1"
S = "${UNPACKDIR}/${BB_GIT_DEFAULT_DESTSUFFIX}"
B = "${WORKDIR}/build"

do_compile[depends] += "virtual/kernel:do_deploy"
do_compile() {
    PYTHONPATH="${S}" ${PYTHON} - "${DEPLOY_DIR_IMAGE}/${KERNEL_IMAGETYPE}" <<'PY'
from gzip import compress
from pathlib import Path
from sys import argv
from bootimage import bootImage

kernel = Path(argv[1]).read_bytes()
if kernel[56:60] != b"ARM\x64":
    raise SystemExit("Expected an uncompressed arm64 Image")
Path("kernel.img").write_bytes(bootImage(compress(kernel, compresslevel=9, mtime=0), b""))
PY
}

do_deploy() {
    install -d "${DEPLOYDIR}/gtcombo-sdboot"
    install -m 0644 "${B}/kernel.img" "${UNPACKDIR}/sdboot.cmd.in" "${DEPLOYDIR}/gtcombo-sdboot/"
}
addtask deploy after do_compile before do_build

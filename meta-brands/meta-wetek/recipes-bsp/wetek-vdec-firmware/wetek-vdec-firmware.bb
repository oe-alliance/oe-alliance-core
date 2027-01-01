SUMMARY = "Video decoder microcode for amvdec on the WeTek Play2"
DESCRIPTION = "The stateless Amlogic decoder amvdec (LibreELEC kernel patches) loads microcode that linux-firmware does not carry: the multi-instance H.264 and MPEG-1/2 firmware, the VC-1 firmware and the single-instance AVS firmware (extracted from the video_ucode.bin package). The remaining files amvdec needs on GXBB (HEVC) come from linux-firmware-amlogic-vdec, in the same version. Taken from the LibreELEC meson-firmware collection."
LICENSE = "LicenseRef-Amlogic"
LIC_FILES_CHKSUM = "file://LICENSE;md5=dc44f59bf64a81643e500ad3f39a468a"
NO_GENERIC_LICENSE[Amlogic] = "LICENSE"

COMPATIBLE_MACHINE = "^wetek-gxbb$"
PACKAGE_ARCH = "${MACHINE_ARCH}"
INHIBIT_DEFAULT_DEPS = True

# The amrisc branch carries the same blobs as the commit LibreELEC packages
# (d77a42f, reachable from no branch) for the files installed here.
SRCREV = "86dcd831ec9c9beba7368cb3a28c27303697c825"
SRC_URI = "git://github.com/LibreELEC/meson-firmware.git;protocol=https;branch=amrisc \
           file://ucode-extract.py"
S = "${UNPACKDIR}/${BP}"

# The script lives in the layer's scripts directory
FILESEXTRAPATHS:prepend := "${THISDIR}/../../scripts:"

inherit python3native

do_configure[noexec] = True

# AVS+ (aec_enable) needs the software AEC path, which on GXBB only the
# single-instance AVS firmware supports; it is shipped inside the package only.
do_compile() {
    ${PYTHON} -I ${UNPACKDIR}/ucode-extract.py ${S}/meson/vdec/video_ucode.bin ${B} gxl_avs.bin
    test -s ${B}/gxl_avs.bin
}

do_install() {
    install -d ${D}${nonarch_base_libdir}/firmware/meson/vdec ${D}${nonarch_base_libdir}/firmware/amrisc
    for fw in gxl_h264_multi.bin gxl_mpeg12_multi.bin; do
        install -m 0644 ${S}/meson/vdec/$fw ${D}${nonarch_base_libdir}/firmware/meson/vdec/
    done
    install -m 0644 ${B}/gxl_avs.bin ${D}${nonarch_base_libdir}/firmware/meson/vdec/
    install -m 0644 ${S}/amrisc/amrisc_vc1.bin ${D}${nonarch_base_libdir}/firmware/amrisc/
}

FILES:${PN} = "${nonarch_base_libdir}/firmware"

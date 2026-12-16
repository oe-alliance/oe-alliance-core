SUMMARY = "USB CEC Adaptor communication Library"
HOMEPAGE = "https://github.com/Pulse-Eight/libcec"

LICENSE = "GPL-2.0-or-later AND MIT"
LIC_FILES_CHKSUM = "file://LICENSE.md;md5=7e2296699f9e8b8a60c83540688ae774"

DEPENDS = "p8platform udev ncurses swig-native python3"

DEPENDS += "${@bb.utils.contains('DISTRO_FEATURES', 'x11', 'libx11 libxrandr', '', d)}"
DEPENDS:append:rpi = "${@bb.utils.contains('MACHINE_FEATURES', 'vc4graphics', '', ' userland', d)}"

SRCREV = "d68c4b2c7b1e657be827856ec5d9ca90d8d988c7"
SRC_URI = "git://github.com/Pulse-Eight/libcec.git;branch=release;protocol=https;tag=${BPN}-${PV}"

inherit cmake pkgconfig

# Use the upstream reproducibility option instead of patching SetBuildInfo.cmake.
PLATFORM_CMAKE_FLAGS ?= "-DHAVE_LINUX_API=1 -DHAVE_RPI_API=0 -DSKIP_PYTHON_WRAPPER=1"
EXTRA_OECMAKE += "${PLATFORM_CMAKE_FLAGS} -DDISABLE_BUILDINFO=ON"

# Put client examples into separate packages.
PACKAGE_BEFORE_PN += "${PN}-examples-python ${PN}-examples"
FILES:${PN}-examples-python = "${bindir}/py*"
FILES:${PN}-examples = "${bindir}"
# cec-client loads libcec dynamically, so shlib scanning cannot add this dependency.
RDEPENDS:${PN}-examples = "${PN}"
RDEPENDS:${PN}-examples-python = "python3-${BPN} python3-core"

PACKAGES += "python3-${BPN}"
FILES:python3-${BPN} = "${libdir}/python3* ${bindir}/py*"
RDEPENDS:${PN} = "python3-core"

# Keep the unversioned library for clients using dlopen().
FILES:${PN} += "${libdir}/*.so"
INSANE_SKIP:${PN} = "dev-so"

# Adapter shows up as a CDC-ACM device.
RRECOMMENDS:${PN} = "kernel-module-cdc-acm"

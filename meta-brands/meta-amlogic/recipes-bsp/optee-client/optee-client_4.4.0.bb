SUMMARY = "OP-TEE client library (libteec) and tee-supplicant"
DESCRIPTION = "Normal world side of OP-TEE: the GlobalPlatform TEE client API and the daemon that loads trusted applications for the secure OS. amlx3sd uses it to hand the signed video decoder firmware to the Amlogic BL32."
HOMEPAGE = "https://github.com/OP-TEE/optee_client"
LICENSE = "BSD-2-Clause"
LIC_FILES_CHKSUM = "file://LICENSE;md5=69663ab153298557a59c67a60a743e5b"

SRC_URI = "git://github.com/OP-TEE/optee_client.git;protocol=https;branch=master \
    file://0001-tee-supplicant-a-second-one-that-reads-the-RPMB-of-the-eMMC.patch"
SRCREV = "d221676a58b305bddbf97db00395205b3038de8e"
# r1: tee-supplicant-rpmb for a secure OS that keeps the versions of its applications there
PR = "r1"

inherit cmake pkgconfig

# RPMB_EMU: replay protected storage stays in memory; tee-supplicant never touches
# the eMMC RPMB partition of the box (Android's eMMC is not written).
# tee-supplicant-rpmb takes the one of the eMMC, but refuses to write to it (0001).
# CMakeLists.txt asks for CMake 3.4, which CMake 4 refuses.
EXTRA_OECMAKE = " \
    -DCMAKE_POLICY_VERSION_MINIMUM=3.5 \
    -DCFG_WERROR=OFF \
    -DWITH_TEEACL=OFF \
    -DRPMB_EMU=ON \
    -DCFG_TEE_SUPP_PLUGINS=OFF \
    -DCFG_TEE_CLIENT_LOAD_PATH=${nonarch_base_libdir} \
    -DCFG_TEE_FS_PARENT_PATH=${localstatedir}/lib/tee \
"

do_install:append() {
    # Started by the image's own init scripts as root: no systemd unit, and the
    # udev rule would need the groups tee/teepriv.
    rm -rf ${D}${libdir}/systemd ${D}${sysconfdir}/udev
    rmdir --ignore-fail-on-non-empty ${D}${sysconfdir} 2>/dev/null || true
}

# The libraries are static (BUILD_SHARED_LIBS off): tee-supplicant and its users
# link libteec in, the archives are in ${PN}-staticdev.
PACKAGES =+ "tee-supplicant"
FILES:tee-supplicant = "${sbindir}/tee-supplicant ${sbindir}/tee-supplicant-rpmb"
RDEPENDS:${PN} = "tee-supplicant"
ALLOW_EMPTY:${PN} = "1"

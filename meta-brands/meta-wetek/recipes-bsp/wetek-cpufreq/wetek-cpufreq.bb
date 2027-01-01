SUMMARY = "Run the WeTek Play2 CPU at the top speed the S905 delivers"
DESCRIPTION = "udev rule that caps the cpufreq policy at 1.536 GHz and selects the performance governor. The SCP firmware lists 1.75 and 2.0 GHz steps, which run at 1.536 GHz; the thermal zone still throttles from 80 C."
LICENSE = "MIT"
LIC_FILES_CHKSUM = "file://${COMMON_LICENSE_DIR}/MIT;md5=0835ade698e0bcf8506ecda2f7b4f302"

COMPATIBLE_MACHINE = "^wetek-gxbb$"
PACKAGE_ARCH = "${MACHINE_ARCH}"
INHIBIT_DEFAULT_DEPS = True

SRC_URI = "file://70-wetek-cpufreq.rules"
S = "${UNPACKDIR}"

do_install() {
    install -Dm 0644 ${S}/70-wetek-cpufreq.rules ${D}${nonarch_base_libdir}/udev/rules.d/70-wetek-cpufreq.rules
}

FILES:${PN} = "${nonarch_base_libdir}/udev/rules.d"

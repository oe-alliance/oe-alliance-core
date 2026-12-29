
SRC_URI += " \
    file://0001-sanity-check-provides.patch \
    file://0002-stop_deprecated_version_message.patch \
    file://0003-make_insane_checks_nonfatal.patch \
    file://0004-busybox_workaround.patch \
    file://0005-symlinks-can-be-valid-directories-too.patch \
    file://0006-reuse-the-installed_files-list-when-possible.patch \
    file://0007-Revert-libopkg-track-the-number-of-packages-installi.patch \
    file://0008-fix-installed-time-not-written-with-libsolv.patch \
    file://filter.patch \
    file://timeout.patch \
    file://0011-add-continue-on-error.patch \
    file://0012-libsolv-ignore-Replaces-of-installed-packages.patch \
    file://modprobe \
    "

FILESEXTRAPATHS:prepend := "${THISDIR}/${PN}:"

do_install:prepend() {
    install -d ${D}${datadir}/opkg/intercept
    install -m 755 ${UNPACKDIR}/modprobe ${D}${datadir}/opkg/intercept/
}

SRC_URI:append:openatv:class-target = " file://0009-protect-picon-storage.patch"
SRC_URI:append:class-native = " file://0010-opkg-keep-solver-job-name-stable.patch"

PR = "r16"

SUMMARY = "BoxDeck: a web page to set up and use the receiver"
DESCRIPTION = "Dishes, channels, IPTV, softcam, plugins, images, watching and a remote, from a browser on port 8099"
HOMEPAGE = "https://github.com/sferhah/boxdeck"
MAINTAINER = "sferhah"
SECTION = "extra"
# BoxDeck is MIT; the video player it includes (web/vendor/mpegts.js) is Apache-2.0
LICENSE = "Apache-2.0 AND MIT"
LIC_FILES_CHKSUM = "file://LICENSE;md5=4329b13c609a08ee3a1311ccd9c86382 \
                    file://plugin/BoxDeck/web/vendor/mpegts.js.LICENSE;md5=175792518e4ac015ab6696d16c4f607e"

inherit allarch gittag

# The branch "release" only moves when a version is published; the version of the package is its tag
SRCREV = "${AUTOREV}"
PV = "git"
PKGV = "${GITPKGVTAG}"

SRC_URI = "git://github.com/sferhah/boxdeck.git;protocol=https;branch=release"

RDEPENDS:${PN} = " \
    python3-compression \
    python3-core \
    python3-crypt \
    python3-ctypes \
    python3-fcntl \
    python3-html \
    python3-io \
    python3-json \
    python3-misc \
    python3-netclient \
    python3-shell \
    python3-threading \
    python3-twisted-web \
    python3-xml \
    "
# HTTPS and its certificates, and the remote's TV picture: BoxDeck works without them
RRECOMMENDS:${PN} = "aio-grab openssl-bin python3-cryptography python3-pyopenssl"

PLUGINDIR = "${libdir}/enigma2/python/Plugins/Extensions/BoxDeck"

do_configure[noexec] = True
do_compile[noexec] = True

# Without python3-compileall.inc on purpose: the .py files must be in the package. BoxDeck runs some
# of them by their path, and copies itself into other images, whose Python may be another version.
do_install() {
    install -d ${D}${PLUGINDIR}
    cp -R ${S}/plugin/BoxDeck/. ${D}${PLUGINDIR}/
    install -m 0644 ${S}/LICENSE ${D}${PLUGINDIR}/LICENSE
}

FILES:${PN} = "${PLUGINDIR}"

# Python compiles the files on the receiver: remove what it made of the version before
pkg_postinst:${PN}() {
    if [ -z "$D" ]; then
        rm -rf ${PLUGINDIR}/*.pyc ${PLUGINDIR}/__pycache__
    fi
}

pkg_postrm:${PN}() {
    if [ -z "$D" ] && [ "$1" = remove ]; then
        rm -rf ${PLUGINDIR}
    fi
}

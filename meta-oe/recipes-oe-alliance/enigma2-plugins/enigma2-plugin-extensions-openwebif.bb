MODULE = "OpenWebif"
DESCRIPTION = "Control your receiver with a browser"
LICENSE = "GPL-3.0-only"
LIC_FILES_CHKSUM = "file://README;firstline=10;lastline=12;md5=eb66cb719ed579d6523cf9c3e000d811"

FILESEXTRAPATHS:prepend := "${THISDIR}/${PN}:"

BRANCH = "main"

DEPENDS += "python3-cheetah-native"
RDEPENDS:${PN} = "\
	aio-grab \
	python3-cheetah \
	python3-compression \
	python3-ipaddress \
	python3-json \
	python3-misc \
	python3-numbers \
	python3-pyopenssl \
	python3-pprint \
	python3-shell \
	python3-twisted-web \
	python3-unixadmin \
	"

inherit gittag setuptools3-openplugins gettext

DISTUTILS_INSTALL_ARGS = "--root=${D} --install-lib=${libdir}/enigma2/python/Plugins"

SRCREV = "${AUTOREV}"
PV = "git"
PKGV = "${GITPKGVTAG}"

SRC_URI = "git://github.com/oe-alliance/${MODULE}.git;protocol=https;branch=${BRANCH} \
           file://setuptools-auto-discovery.patch"

# Just a quick hack to "compile" it
do_compile() {
	# cheetah encodes the generated modules as ASCII unless the template
	# declares the encoding, but some templates contain UTF-8 characters
	${PYTHON} - ${S}/plugin <<'EOF'
import pathlib, sys
for tmpl in pathlib.Path(sys.argv[1]).rglob('*.tmpl'):
    data = tmpl.read_bytes()
    if any(b > 127 for b in data):
        tmpl.write_bytes(b'#encoding utf-8\n' + data)
EOF
	cheetah-compile -R --nobackup ${S}/plugin
}

PLUGINPATH = "${libdir}/enigma2/python/Plugins/Extensions/${MODULE}"
do_install:append() {
	install -d ${D}${PLUGINPATH}
	cp -r ${S}/plugin/* ${D}${PLUGINPATH}
	chmod a+rX ${D}${PLUGINPATH}
	# drop the build path cheetah embeds in the generated sources
	find ${D}${PLUGINPATH} -name "*.py" -exec sed -i '/^__CHEETAH_src__ = /d' {} +
}

require conf/python/python3-compileall.inc

python populate_packages:prepend() {
    enigma2_plugindir = bb.data.expand('${libdir}/enigma2/python/Plugins', d)
    do_split_packages(d, enigma2_plugindir, '^(\w+/\w+)/public/themes/.*$', 'enigma2-plugin-%s-themes', '%s (Additional themes for OpenWebif)', recursive=True, match_path=True, prepend=True, extra_depends="${PN}")
    do_split_packages(d, enigma2_plugindir, '^(\w+/\w+)/[a-zA-Z0-9_]+.*$', 'enigma2-plugin-%s', '%s', recursive=True, match_path=True, prepend=True, extra_depends="enigma2")
    do_split_packages(d, enigma2_plugindir, '^(\w+/\w+)/(.*/)?\.debug/.*$', 'enigma2-plugin-%s-dbg', '%s (debug)', recursive=True, match_path=True, prepend=True)
    do_split_packages(d, enigma2_plugindir, '^(\w+/\w+)/.*\/.*\.po$', 'enigma2-plugin-%s-po', '%s (translations)', recursive=True, match_path=True, prepend=True)
    do_split_packages(d, enigma2_plugindir, '^(\w+/\w+)/controllers/views/.*\.tmpl$', 'enigma2-plugin-%s-src', '%s (Template sources for OpenWebif)', recursive=True, match_path=True, prepend=True)
}

FILES:${PN}-themes += " ${libdir}/enigma2/python/Plugins/Extensions/OpenWebif/public/modern \
                        ${libdir}/enigma2/python/Plugins/Extensions/OpenWebif/controllers/views/responsive \
"

RPROVIDES:${PN}  = "${PN}-terminal ${PN}-webtv ${PN}-vxg"
RREPLACES:${PN}  = "${PN}-terminal ${PN}-webtv ${PN}-vxg"
RCONFLICTS:${PN} = "${PN}-terminal ${PN}-webtv ${PN}-vxg"

INSANE_SKIP:${PN} += "build-deps"

PACKAGES =+ "${PN}-themes"
RDEPENDS:${PN}-themes = "${PN}"
ALLOW_EMPTY:${PN}-themes = "1"

SUMMARY = "E2games - games for Enigma2 receivers"
DESCRIPTION = "Games: Pinball, Solitaire, Bubble Shooter, Sudoku, Blocks, \
2048, Diamond Mine, LCD Runner, Snake, Four in a Row, Mouse Maze, Star Defense, \
Chess, Backgammon, Bowling and Billiards."
HOMEPAGE = "https://github.com/onni-k/e2games"
SECTION = "extra"
LICENSE = "GPL-3.0-or-later"
LIC_FILES_CHKSUM = "file://LICENSE;md5=1ebbd3e34237af26da5dc08a4e440464"

require conf/python/python3-compileall.inc

inherit allarch gittag

SRC_URI = "git://github.com/onni-k/e2games.git;protocol=https;branch=main"
SRCREV = "${AUTOREV}"
PV = "git"
PKGV = "${GITPKGVTAG}"

DEPENDS = "gettext-native"

RDEPENDS:${PN} = "python3-json python3-math"

PLUGINDIR = "${libdir}/enigma2/python/Plugins/Extensions/E2games"

do_compile() {
	for po in ${S}/plugin/po/*.po; do
		lang=$(basename ${po} .po)
		install -d ${S}/locale/${lang}/LC_MESSAGES
		msgfmt -o ${S}/locale/${lang}/LC_MESSAGES/E2games.mo ${po}
	done
}

do_install() {
	install -d ${D}${PLUGINDIR}
	install -m 0644 ${S}/plugin/*.py ${S}/plugin/plugin.png ${D}${PLUGINDIR}/
	cp -R ${S}/plugin/images ${D}${PLUGINDIR}/
	cp -R ${S}/locale ${D}${PLUGINDIR}/
}

FILES:${PN} = "${PLUGINDIR}"

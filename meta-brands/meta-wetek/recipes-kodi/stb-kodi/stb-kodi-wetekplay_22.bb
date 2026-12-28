require recipes-mediacenter/kodi/stb-kodi_${PV}.bb

SUMMARY:append = " for the first WeTek Play and WeTek Core"
COMPATIBLE_MACHINE = "^wetek-linux310$"
PROVIDES += "virtual/kodi kodi"
RPROVIDES:${PN} += "virtual-kodi kodi"

# The patches of the common recipe (its FILESEXTRAPATHS names ${PN}-22)
FILESEXTRAPATHS:prepend := "${@os.path.dirname(bb.utils.which(d.getVar('BBPATH'), 'recipes-mediacenter/kodi/stb-kodi_22.bb'))}/stb-kodi-22:"
FILESEXTRAPATHS:prepend := "${THISDIR}/files:"

# Mali-400 on the framebuffer (OpenGL ES 2.0) as on the HiSilicon boxes with a
# Mali-450, but for a Cortex-A9: it has neither VFPv4 nor a divider. Video
# goes to the DVB decoder device that Enigma2 uses.
SRC_URI:append = " \
    file://0001-stb-Mali-with-a-Cortex-A9.patch \
    file://0002-stb-volume-through-the-ALSA-Master-control-on-more-b.patch \
    file://0003-stb-do-not-run-the-main-loop-without-a-break.patch \
    file://0004-stb-feed-the-decoder-of-the-first-WeTek-Play-ahead.patch \
    file://kodi-wetekplay-wrapper \
"
PR:append = ".3"
EXTRA_OECMAKE += " \
    -DWITH_PLATFORM=mali-cortexa9 \
    -DOPENGLES_FORCE_GLES2=ON \
"
RDEPENDS:${PN} += "wetekplay-mali libstbplayer-backend-bcm-dvb"

do_install:append() {
    install -m 0755 ${UNPACKDIR}/kodi-wetekplay-wrapper ${D}${bindir}/kodi
}

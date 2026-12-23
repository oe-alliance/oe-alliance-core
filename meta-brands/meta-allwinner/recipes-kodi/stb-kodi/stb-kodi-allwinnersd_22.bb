require recipes-mediacenter/kodi/stb-kodi_${PV}.bb

SUMMARY:append = " for the Allwinner SD image (allwinnersd)"
COMPATIBLE_MACHINE = "^allwinnersd$"
PROVIDES += "virtual/kodi kodi"
RPROVIDES:${PN} += "virtual-kodi kodi"

# The patches of the common recipe (its FILESEXTRAPATHS names ${PN}-22)
FILESEXTRAPATHS:prepend := "${@os.path.dirname(bb.utils.which(d.getVar('BBPATH'), 'recipes-mediacenter/kodi/stb-kodi_22.bb'))}/stb-kodi-22:"

# A copy of stb-kodi-amlgx (meta-amlogic) and stb-kodi-wetek (meta-wetek): keep them in step.
# Mainline kernel, no vendor stack: Kodi runs like on LibreELEC for Allwinner.
# GBM/EGL on Mesa (Panfrost) with the display through KMS, video decoded by the
# V4L2 request hwaccel of ffmpeg on Cedrus and the Hantro G2 (VP9) and shown as
# DRM PRIME frames. Enigma2 exits for Kodi (STBKodiLauncher), the DRM master is
# free then.
WINDOWSYSTEM = "gbm"
DEPENDS:append = " libdrm virtual/libgbm libdisplay-info udev allwinnersd-kodi-ffmpeg"
DEPENDS:remove = "ffmpeg libstbplayer"
RDEPENDS:${PN}:remove = "libstbplayer"
EXTRA_OECMAKE:append = " \
    -DENABLE_STBPLAYER=OFF \
    -DFFMPEG_PATH=${RECIPE_SYSROOT}${libdir}/kodi-ffmpeg \
"

# DRM PRIME decoding to the video plane by default; dreamvideod gives the
# video plane and the decoders free for Kodi's lifetime
FILESEXTRAPATHS:prepend := "${THISDIR}/files:"
SRC_URI += "file://kodi-allwinnersd-wrapper file://kodi-allwinnersd-appliance.xml"

do_install:append() {
    install -m 0755 ${UNPACKDIR}/kodi-allwinnersd-wrapper ${D}${bindir}/kodi
    install -d ${D}${datadir}/kodi/system/settings
    install -m 0644 ${UNPACKDIR}/kodi-allwinnersd-appliance.xml \
        ${D}${datadir}/kodi/system/settings/appliance.xml
}

# allwinnersd2: sound on HDMI and the GUI in 1080p by default (appliance.xml)
PR:append = ".allwinnersd2"

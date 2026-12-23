require recipes-mediacenter/kodi/stb-kodi_${PV}.bb

SUMMARY:append = " for the generic GXL SD image (amlgxlsd)"
COMPATIBLE_MACHINE = "^amlgx$"
PROVIDES += "virtual/kodi kodi"
RPROVIDES:${PN} += "virtual-kodi kodi"

# The patches of the common recipe (its FILESEXTRAPATHS names ${PN}-22)
FILESEXTRAPATHS:prepend := "${@os.path.dirname(bb.utils.which(d.getVar('BBPATH'), 'recipes-mediacenter/kodi/stb-kodi_22.bb'))}/stb-kodi-22:"

# A copy of stb-kodi-wetek (meta-wetek): keep both in step.
# Mainline kernel, no vendor stack: Kodi runs like on LibreELEC for Amlogic.
# GBM/EGL on Mesa (Lima) with the display through KMS, video decoded by the
# V4L2 request hwaccel of ffmpeg on amvdec and shown as DRM PRIME frames.
# Enigma2 exits for Kodi (STBKodiLauncher), the DRM master is free then.
WINDOWSYSTEM = "gbm"
DEPENDS:append = " libdrm virtual/libgbm libdisplay-info udev amlgx-kodi-ffmpeg"
DEPENDS:remove = "ffmpeg libstbplayer"
RDEPENDS:${PN}:remove = "libstbplayer"
EXTRA_OECMAKE:append = " \
    -DENABLE_STBPLAYER=OFF \
    -DFFMPEG_PATH=${RECIPE_SYSROOT}${libdir}/kodi-ffmpeg \
"

# DRM PRIME decoding to the video plane by default; dreamvideod gives the
# video plane free for Kodi's lifetime
FILESEXTRAPATHS:prepend := "${THISDIR}/files:"
SRC_URI += "file://kodi-amlgx-wrapper file://kodi-amlgx-appliance.xml"

do_install:append() {
    install -m 0755 ${UNPACKDIR}/kodi-amlgx-wrapper ${D}${bindir}/kodi
    install -d ${D}${datadir}/kodi/system/settings
    install -m 0644 ${UNPACKDIR}/kodi-amlgx-appliance.xml \
        ${D}${datadir}/kodi/system/settings/appliance.xml
}

# amlgx2: the GUI in 1080p by default (appliance.xml)
PR:append = ".amlgx2"

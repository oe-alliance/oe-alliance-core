require recipes-mediacenter/kodi/stb-kodi_${PV}.bb

SUMMARY:append = " for GTMedia Combo receivers"
COMPATIBLE_MACHINE = "^gtmedia-combo$"
PROVIDES += "virtual/kodi kodi"
RPROVIDES:${PN} += "virtual-kodi kodi"

DREAM_AMLOGIC_STB = "1"
EXTRA_OECMAKE += "-DWITH_PLATFORM=amlogic-meson64"

PR:append = ".1"
SRC_URI:append:gtmedia-combo = " file://0001-gtx-kodi-playback.patch"
# S905X4: Kodi hands AV1 to the STB backend (dream-aml in libstbplayer decodes it).
SRC_URI:append:amlx4sd = " file://0002-stb-av1-on-dream-aml.patch"

require recipes-mediacenter/kodi/stb-kodi_${PV}.bb
# kodi-hisi-reader for our hisi-reader, kodi-hisi-appliance.xml with a pause after a change of the HDMI mode
FILESEXTRAPATHS:prepend := "${THISDIR}/files:"

COMPATIBLE_MACHINE = "^abcomtwo$"
PROVIDES += "virtual/kodi kodi"
RPROVIDES:${PN} += "virtual-kodi kodi"
RDEPENDS:${PN} += "hisi-mali hisi-reader"

SRC_URI:append = " file://eglwrapper-22.patch"

EXTRA_OECMAKE += "-DWITH_PLATFORM=mali-cortexa15"

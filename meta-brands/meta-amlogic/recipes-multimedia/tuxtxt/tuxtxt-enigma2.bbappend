FILESEXTRAPATHS:prepend := "${THISDIR}/files:"
SRC_URI:append:gtmedia-combo = " file://0001-gtx-select-receiver-remote.patch"
EXTRA_OECONF:append:gtmedia-combo = " --with-fbdev=/dev/fb0"

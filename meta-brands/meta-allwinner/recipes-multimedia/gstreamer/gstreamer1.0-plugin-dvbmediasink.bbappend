FILESEXTRAPATHS:prepend := "${THISDIR}/files:"

# the A523 decodes H.265 up to 8K
SRC_URI:append:allwinnera523 = " file://0001-dvbvideosink-accept-H.265-up-to-8K.patch"
PR:append:allwinnera523 = ".1"

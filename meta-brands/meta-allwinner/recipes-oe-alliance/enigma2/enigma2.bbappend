# Allwinner H6: the stream server transcodes on the H.264 encoder of Cedrus through
# h6-transcode, like the GTX through gtx-transcode. h6-transcode only on the H6 (allwinnerh6);
# the H616 (allwinnerh616) has another encoder, the backend of Enigma2 looks for it at run time.
RDEPENDS:${PN}:append:allwinnerh6 = " h6-transcode"
# .1: the volume on the Master of the sunxi-hdmi card (allwinnersd.inc), not on card 0,
#     the analog codec of the H616
PR:append:allwinnersd = ".1"

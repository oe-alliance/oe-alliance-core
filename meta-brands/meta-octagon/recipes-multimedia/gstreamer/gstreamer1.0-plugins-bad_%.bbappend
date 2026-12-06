# The 6.18 kernel decodes H.264 through the stateless V4L2 interface
# (histb-vdec), which GStreamer drives with the v4l2codecs plugin, and
# shows the pictures on the display processor's video plane through
# kmssink.
PACKAGECONFIG:append:sf8008 = " v4l2codecs kms"

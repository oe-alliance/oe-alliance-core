# Global task signature stabilisation.
#
# Variable flags cannot be set from a layer.conf: bitbake only passes the
# variable values listed in LAYER_PASSTHROUGH_VARS_PREFIXES into the global
# configuration, so assignments like IMAGE_VER_STRING[vardepsexclude] there are
# silently dropped. Without the exclusions DATE is hashed through
# IMAGE_VER_STRING (and BUILD_VERSION), so a daily date change alters cached
# basehashes and causes taskhash mismatch errors at task write time, e.g. for
# do_image_uclanemmc.

BUILD_VERSION[vardepsexclude] += "DATE"
IMAGE_VER_STRING[vardepsexclude] += "DATE"

# Only the resulting version matters for sstate, not the kernel variables used to pick it
PREFERRED_VERSION_upx-native[vardepvalue] = "${PREFERRED_VERSION_upx-native}"

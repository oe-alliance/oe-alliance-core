PR = "r1"

GLIBC_64BIT_TIME_FLAGS = ""

INSANE_SKIP = "32bit-time"

# The volume of the first WeTek Play goes through the mmap emulation (asound.conf)
FILESEXTRAPATHS:prepend := "${THISDIR}/alsa-lib:"
SRC_URI:append:wetek-linux310 = " file://0001-pcm-mmap_emul-ask-the-slave-for-its-position.patch"
PR:append:wetek-linux310 = ".1"

SUMMARY = "Decoder daemon for the dvb-av-compat kernel driver"
DESCRIPTION = "On the 6.18 kernel the DVB video0 and audio0 devices that \
enigma2 drives are presented by the dvb-av-compat driver, which passes \
everything sent to them on to this daemon.  It decodes the streams with \
GStreamer: H.264 through the stateless V4L2 decoder onto the video plane, \
audio through ALSA."

require conf/license/license-gplv2.inc

COMPATIBLE_MACHINE = "^(sf8008)$"

PV = "1.0"

SRC_URI = " \
    file://avcompatd \
    file://avcompatd.init \
"

S = "${UNPACKDIR}"

inherit allarch update-rc.d

INITSCRIPT_NAME = "avcompatd"
# Before enigma2, which runlevel 3 starts from inittab.
INITSCRIPT_PARAMS = "start 60 2 3 4 5 . stop 40 0 1 6 ."

do_install() {
    install -d ${D}${bindir} ${D}${sysconfdir}/init.d
    install -m 0755 ${UNPACKDIR}/avcompatd ${D}${bindir}/avcompatd
    install -m 0755 ${UNPACKDIR}/avcompatd.init ${D}${sysconfdir}/init.d/avcompatd
}

RDEPENDS:${PN} = " \
    python3-core \
    python3-syslog \
    python3-pygobject \
    gstreamer1.0 \
    gstreamer1.0-plugins-base-app \
    gstreamer1.0-plugins-base-audioconvert \
    gstreamer1.0-plugins-base-audioresample \
    gstreamer1.0-plugins-base-playback \
    gstreamer1.0-plugins-base-alsa \
    gstreamer1.0-plugins-good-audioparsers \
    gstreamer1.0-plugins-bad-mpegtsdemux \
    gstreamer1.0-plugins-bad-videoparsersbad \
    gstreamer1.0-plugins-bad-v4l2codecs \
    gstreamer1.0-plugins-bad-kms \
    gstreamer1.0-libav \
"

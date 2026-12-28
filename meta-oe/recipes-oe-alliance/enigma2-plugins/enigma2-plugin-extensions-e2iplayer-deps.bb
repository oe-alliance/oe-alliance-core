SUMMARY = "Native tools and the subtitle parser for E2iPlayer"
DESCRIPTION = "hlsdl, e2ipow, exteplayer3png, lsdir, cmdwrap, f4mdump and the _subparser module of the oe-mirrors E2iPlayer, based on the E2iPlayer tools by samsamsam"
HOMEPAGE = "https://github.com/oe-mirrors/e2iplayer-deps"
MAINTAINER = "openATV team"
# GPLv3 for the E2iPlayer tools, MIT for hlsdl and the vendored Expat, LGPL for the vendored
# VLC/FFmpeg snippets and librtmp, zlib for the vendored TinyXML-2
LICENSE = "GPL-3.0-only AND LGPL-2.1-or-later AND MIT AND Zlib"
LIC_FILES_CHKSUM = "file://${COMMON_LICENSE_DIR}/GPL-3.0-only;md5=c79ff39f19dfec6d293b95dea7b07891"
require conf/python/python3-compileall.inc

inherit gitpkgv python3-dir

DEPENDS = "python3 curl ffmpeg openssl zlib libpng"
RRECOMMENDS:${PN} = " \
    ffmpeg \
    exteplayer3 \
    gstplayer \
    gstplayer2 \
    wget \
    gst-ifdsrc \
    rtmpdump \
    duktape \
    quickjs \
    uchardet \
    python3-pycurl \
    curl-impersonate \
    "
RRECOMMENDS:${PN}:remove:openvix = "exteplayer3"

SRCREV = "${AUTOREV}"
PV = "1.0+git"
PKGV = "1.0+git${GITPKGV}"
PR = "r8"

SRC_URI = "git://github.com/oe-mirrors/e2iplayer-deps.git;protocol=https;branch=master"

S1 = "${UNPACKDIR}/${PN}-${PV}/e2isubparser"
SOURCE_FILES1 = "src/subparsermodule.c"
SOURCE_FILES1 =+ "src/vlc/src/subtitle.c"
SOURCE_FILES1 =+ "src/ffmpeg/src/htmlsubtitles.c"
SOURCE_FILES1 =+ "$EXPAT/xmlparse.c"
SOURCE_FILES1 =+ "$EXPAT/xmlrole.c"
SOURCE_FILES1 =+ "$EXPAT/xmltok.c"
SOURCE_FILES1 =+ "$EXPAT/xmltok_impl.c"
SOURCE_FILES1 =+ "$EXPAT/xmltok_ns.c"
# shell variables set in do_compile (no braces, so bitbake leaves them alone)
SOURCE_FILES1 =+ "$EXPAT_RANDOM"
SOURCE_FILES1 =+ "src/ttml/src/ttmlparser.c"
SOURCE_FILES1 =+ "src/html/src/htmlcleaner.c"

S2 = "${UNPACKDIR}/${PN}-${PV}/hlsdl"
SOURCE_FILES2 = "src/main.c"
SOURCE_FILES2 =+ "src/aes_openssl.c"
SOURCE_FILES2 =+ "src/curl.c"
SOURCE_FILES2 =+ "src/hls.c"
SOURCE_FILES2 =+ "src/misc.c"
SOURCE_FILES2 =+ "src/msg.c"
SOURCE_FILES2 =+ "src/mpegts.c"

S3 = "${UNPACKDIR}/${PN}-${PV}/lsdir"
SOURCE_FILES3 = "src/lsdir.c"

S4 = "${UNPACKDIR}/${PN}-${PV}/cmdwrap"
SOURCE_FILES4 = "src/cmdwrap.c"

S5 = "${UNPACKDIR}/${PN}-${PV}/f4mdump"
SOURCE_FILES5 =+ "ext/librtmp/amf.c"
SOURCE_FILES5 =+ "ext/librtmp/hashswf.c"
SOURCE_FILES5 =+ "ext/librtmp/log.c"
SOURCE_FILES5 =+ "ext/librtmp/parseurl.c"
SOURCE_FILES5 =+ "ext/librtmp/rtmp.c"

S6 = "${UNPACKDIR}/${PN}-${PV}/f4mdump"
SOURCE_FILES6 = "src/b64.c"
SOURCE_FILES6 =+ "src/F4mDownloader.cpp"
SOURCE_FILES6 =+ "src/F4mProcessor.cpp"
SOURCE_FILES6 =+ "src/ManifestParser.cpp"
SOURCE_FILES6 =+ "src/RTMPTypes.cpp"
SOURCE_FILES6 =+ "src/RTMPWrapper.cpp"
SOURCE_FILES6 =+ "src/SimpleFunctions.cpp"
SOURCE_FILES6 =+ "src/StreamReader.cpp"
SOURCE_FILES6 =+ "src/StringHelper.cpp"
SOURCE_FILES6 =+ "src/UdsDownloader.cpp"
SOURCE_FILES6 =+ "src/console.cpp"
SOURCE_FILES6 =+ "src/main.cpp"
SOURCE_FILES6 =+ "src/parser.cpp"
SOURCE_FILES6 =+ "src/tinyxml2.cpp"

S7 = "${UNPACKDIR}/${PN}-${PV}/e2ipow"
SOURCE_FILES7 = "src/e2ipow.c"

S8 = "${UNPACKDIR}/${PN}-${PV}/exteplayer3png"
SOURCE_FILES8 = "src/png.c"

do_compile() {
    cd ${S1}
    # Expat lives in src/expat since e2iplayer-deps ships Expat 2.8 (was src/expat-2.2.0);
    # 2.8 also needs its /dev/urandom entropy source compiled as a separate file
    EXPAT=src/expat
    [ -d "$EXPAT" ] || EXPAT=src/expat-2.2.0
    EXPAT_RANDOM=""
    [ -f "$EXPAT/random_dev_urandom.c" ] && EXPAT_RANDOM="$EXPAT/random_dev_urandom.c"
    ${CC} ${SOURCE_FILES1} -shared -pipe -D_FILE_OFFSET_BITS=64 -D_LARGEFILE64_SOURCE -D_LARGEFILE_SOURCE -D_GNU_SOURCE=1 -DNDEBUG -Os -shared -Wall -Wstrict-prototypes -fPIC -DMAJOR_VERSION=0 -DMINOR_VERSION=2 -DHAVE_EXPAT_CONFIG_H -I${S1}/src -I${S1}/src/vlc/include -I${S1}/src/ffmpeg/include -I${S1}/$EXPAT -I${S1}/src/ttml/include -I${S1}/src/html/include -I${D}/${libdir} -I${D}/${includedir} -I${STAGING_DIR_TARGET}/${includedir}/${PYTHON_DIR} -lm -l${PYTHON_DIR} -o _subparser.so -Wl,--gc-sections -Wl,-Bsymbolic ${LDFLAGS}
    cd ${S2}
    ${CC} ${SOURCE_FILES2} -D_FILE_OFFSET_BITS=64 -D_LARGEFILE64_SOURCE -D_LARGEFILE_SOURCE -D_GNU_SOURCE=1 -DWITH_FFMPEG -Wall -Wstrict-prototypes -Wmissing-prototypes -Wmissing-declarations -Wno-deprecated-declarations -Wshadow -Wpointer-arith -Wcast-qual -Wsign-compare -DPREFIX="/usr" -std=gnu99 -I${S2}/src -I${D}/${libdir} -I${D}/${includedir} -lrt -lpthread -lz -lssl -lcrypto -lcurl -lavcodec -lavformat -lavutil -o hlsdl ${LDFLAGS}
    cd ${S3}
    ${CC} ${SOURCE_FILES3} -D_FILE_OFFSET_BITS=64 -D_LARGEFILE64_SOURCE=1 -D_LARGEFILE_SOURCE -I${S3}/src -I${D}/${libdir} -I${D}/${includedir} -o lsdir ${LDFLAGS}
    cd ${S4}
    ${CC} ${SOURCE_FILES4} -D_FILE_OFFSET_BITS=64 -D_LARGEFILE64_SOURCE=1 -D_LARGEFILE_SOURCE -I${S4}/src -I${D}/${libdir} -I${D}/${includedir} -o cmdwrap ${LDFLAGS}
    cd ${S5}
    ${CC} ${SOURCE_FILES5} -c -fdata-sections -ffunction-sections -Os -Wno-incompatible-pointer-types -Wl,--gc-sections -I${D}/${libdir} -I${D}/${includedir} -I${S5}/ext/librtmp -lz ${LDFLAGS}
    cd ${S6}
    ${CXX} ${SOURCE_FILES6} -Os -Wno-narrowing -lssl -lcrypto -lz -std=c++0x -I${S6}/inc -I${S5}/ext -I${S5}/ext/librtmp *.o -o f4mdump ${LDFLAGS}
    # proof of work solvers (Byse player, ...) and the PNG plugin exteplayer3 loads for
    # graphic subtitles (PGS/DVB); only built when the e2iplayer-deps checkout has them
    if [ -d ${S7} ]; then
        cd ${S7}
        ${CC} ${SOURCE_FILES7} -O2 -Wall -o e2ipow ${LDFLAGS}
    fi
    if [ -d ${S8} ]; then
        cd ${S8}
        ${CC} ${SOURCE_FILES8} -shared -fPIC -O2 -Wall -lpng -o exteplayer3png.so ${LDFLAGS}
    fi
}

do_install() {
    install -d ${D}${libdir}/enigma2/python/Plugins/Extensions/IPTVPlayer/libs/iptvsubparser
    install -m 0777 ${S1}/_subparser.so ${D}${libdir}/enigma2/python/Plugins/Extensions/IPTVPlayer/libs/iptvsubparser/
    install -d ${D}${bindir}
    install -m 0755 ${S2}/hlsdl ${D}${bindir}/
    install -m 0755 ${S3}/lsdir ${D}${bindir}/
    install -m 0755 ${S4}/cmdwrap ${D}${bindir}/
    install -m 0755 ${S6}/f4mdump ${D}${bindir}/
    if [ -f ${S7}/e2ipow ]; then
        install -m 0755 ${S7}/e2ipow ${D}${bindir}/
    fi
    if [ -f ${S8}/exteplayer3png.so ]; then
        install -d ${D}${libdir}
        install -m 0755 ${S8}/exteplayer3png.so ${D}${libdir}/
    fi
}

FILES:${PN} = "${libdir}/enigma2/python/Plugins/Extensions/IPTVPlayer/libs/iptvsubparser ${bindir} ${libdir}/exteplayer3png.so"

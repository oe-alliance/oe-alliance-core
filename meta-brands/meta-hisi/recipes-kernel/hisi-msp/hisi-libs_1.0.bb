SUMMARY = "HiSilicon media libraries built from the SDK (HiSTBLinuxV100R005C00SPC050)"
DESCRIPTION = "libhi_common and libhi_msp: the user space side of the SDK drivers (hisi-msp)."
SECTION = "libs"
require hisi-sdk.inc

SRC_URI += "file://0001-msp-avplay-work-without-the-standby-controller.patch \
    file://0002-msp-vdec-decoders-in-user-space-without-pauses.patch  \
    file://0003-msp-vdec-status-without-stream-buffer.patch \
"

RDEPENDS:${PN} = "hisi-msp"

do_configure() {
    # hisi-reader needs this function, it is an addition to the SDK
    grep -q HI_UNF_AVPLAY_GetVideoFrame ${S}/source/msp/api/avplay/mpi_avplay.c
    sh ${UNPACKDIR}/make-config.sh ${S} ${HISI_SDK_CFG} ${SOC_FAMILY_SDK}
    # The SDK calls its tools by this name, prebuilt parts are in directories of the same name.
    install -d ${B}/bin
    printf '#!/bin/sh\ncase " $* " in *" -c "*) ;; *) set -- "$@" %s ;; esac\nexec %s "$@"\n' \
        '${LDFLAGS}' '${CC} ${CFLAGS} -w -std=gnu90 -fcommon' > ${B}/bin/arm-histbv320-linux-gcc
    for tool in ar nm strip ld as cpp objcopy objdump; do
        printf '#!/bin/sh\nexec %s "$@"\n' "${TARGET_PREFIX}$tool" > ${B}/bin/arm-histbv320-linux-$tool
    done
    chmod 0755 ${B}/bin/*
}

# Switches of the SDK:
# - FILTER, FLOAT_OPTIONS: compiler flags of the image instead of those of the SDK, warnings do not stop the build
# - CFG_HI_VDEC_MJPEG_SUPPORT: MJPEG in the video path needs the libjpeg of the SDK
hisi_make() {
    dir=$1; libs=$2
    env -u CFLAGS -u CPPFLAGS -u CXXFLAGS -u LDFLAGS -u CC -u LD -u AR PATH="${B}/bin:$PATH" HISI_LINUX_ENV=ok \
        make ${PARALLEL_MAKE} -C ${S}/$dir SDK_DIR=${S} SDK_CFGFILE=${HISI_SDK_CFG} CFG_HI_OUT_DIR=${MACHINE} \
        FILTER="-Werror -Wall -mcpu=cortex-a53" FLOAT_OPTIONS= CFG_HI_VDEC_MJPEG_SUPPORT=n \
        LDFLAGS32="-Wl,-soname,\$(LIB_NAME).so $libs" all
}

SDK_OUT = "${S}/out/${SOC_FAMILY_SDK}/${MACHINE}"

do_compile() {
    hisi_make source/common/api "-lpthread -ldl -lrt"
    hisi_make source/msp/api "-L${SDK_OUT}/lib/share -lhi_common -lpthread -ldl -lm -lrt"
}

do_install() {
    install -d ${D}${libdir} ${D}${includedir}/hisi
    install -m 0755 ${SDK_OUT}/lib/share/libhi_common.so ${SDK_OUT}/lib/share/libhi_msp.so ${D}${libdir}/
    install -m 0644 ${SDK_OUT}/include/*.h ${S}/source/component/ha_codec/include/*.h ${D}${includedir}/hisi/
}

# no version in the names
FILES_SOLIBSDEV = ""
FILES:${PN} = "${libdir}/*.so"
INSANE_SKIP:${PN} += "dev-so"

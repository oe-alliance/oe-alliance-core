SUMMARY = "HiSilicon media drivers built from the SDK (HiSTBLinuxV100R005C00SPC050)"
DESCRIPTION = "Common, display, HDMI, audio, demux and decoder drivers of the SoC as kernel modules."
SECTION = "kernel/modules"
require hisi-sdk.inc
require hisi-msp-modules.inc
inherit module update-rc.d

# ".sh": the rc of OE-Alliance starts all other scripts of runlevel 3 at the same time. Enigma2 waits for these.
INITSCRIPT_NAME = "hisi-msp.sh"
# after dropbear (10), so that a box with a driver problem can still be reached
INITSCRIPT_PARAMS = "start 20 2 3 4 5 ."

SRC_URI += "file://0001-msp-otp-read-only.patch \
    file://0002-msp-interfaces-for-the-receiver-software.patch \
    file://0003-msp-vo-no-kernel-message-per-picture-without-HDMI.patch \
    file://0004-vfmw-check-the-size-of-a-VP9-tile.patch \
    file://0005-msp-vdec-data-of-user-pictures.patch \
    file://0006-msp-hdmi-no-message-while-the-CEC-bus-is-busy.patch \
    file://0007-common-userproc-no-deadlock-on-removal.patch \
    file://0008-msp-vdec-check-the-format-of-live-TV.patch \
    file://0009-msp-sci-dev-sci0-for-softcams.patch \
    file://0010-msp-demux-keys-in-non-secure-mode.patch \
    file://0011-msp-venc-choose-the-pictures-by-their-time.patch \
    file://0012-msp-ao-delay-the-outputs-by-up-to-400-ms.patch \
    file://0013-msp-ao-PCM-with-8-channels-next-to-a-bitstream.patch \
    file://0014-msp-ao-volume-for-PCM-with-8-channels.patch \
    file://0015-msp-pq-tables-for-HLG-when-the-PQ-data-has-none.patch \
    file://0016-msp-vo-no-green-screen-after-an-HDR-channel.patch \
    file://0017-msp-vpss-HDR-channels-in-the-PiP-window.patch \
    file://0018-msp-hifb-OSD-with-2560x1440.patch \
    file://0019-msp-hifb-palette-in-the-framebuffer-memory.patch \
    file://0020-msp-ao-build-the-DAC-of-the-MV300-without-a-mute-GPIO.patch \
    file://0021-msp-vfmw-HDR-for-VP9.patch \
    file://0022-msp-hifb-show-the-menu-from-the-vertical-blanking-on.patch \
    file://hisi-msp.init \
"

# Order matters: a target may use symbols of the ones before it.
HISI_MSP_TARGETS = "gpio i2c/gpio_i2c i2c pdm pq hdmi vo hifb tde jpeg png cipher otp ddr advca pm \
    demux sync adsp aiao adec vfmw vdec vpss mce omxvdec jpge pwm gfx2d ir spi sci aenc venc pvr gpu dbe"

# Mali-T720 and Mali-450
HISI_GPU_MODULES:hisi3798cv200 = "midgard/drivers/base/kds/kds.ko midgard/drivers/gpu/arm/midgard/mali_kbase.ko"
HISI_GPU_MODULES:hisi3798mv200 = "utgard/mali.ko"

do_configure() {
    sh ${UNPACKDIR}/make-config.sh ${S} ${HISI_SDK_CFG} ${SOC_FAMILY_SDK}
}

hisi_collect_symbols() {
    find "$1" -name Module.symvers 2>/dev/null | sort | while read -r table; do
        awk '!seen[$2]++' "$symbols" "$table" > "$symbols.next"
        mv "$symbols.next" "$symbols"
    done
}

# KCFLAGS: the SDK was written for GCC 4.9, new warnings must not stop the build.
hisi_build() {
    bbnote "Building $1"
    make ${PARALLEL_MAKE} -C "${S}/$1" SDK_DIR=${S} SDK_CFGFILE=${HISI_SDK_CFG} \
        CFG_HI_OUT_DIR=${MACHINE} HI_MODULE_DIR=${B}/kmod LINUX_DIR=${STAGING_KERNEL_BUILDDIR} \
        HI_KERNEL_TOOLCHAINS_NAME=${TARGET_SYS} KCFLAGS="-w -std=gnu89" KBUILD_EXTRA_SYMBOLS="$symbols" all > "${B}/build.log" 2>&1 || {
        tail -n 60 "${B}/build.log"
        bbfatal "$1 failed"
    }
    if grep -a 'undefined!' "${B}/build.log"; then
        bbfatal "$1 has unresolved symbols"
    fi
    hisi_collect_symbols "${S}/out/${SOC_FAMILY_SDK}/${MACHINE}/obj/$1"
    hisi_collect_symbols "${S}/$1"
}

do_compile[cleandirs] = "${B}"
do_compile() {
    unset CFLAGS CPPFLAGS CXXFLAGS LDFLAGS
    export HISI_LINUX_ENV=ok
    symbols=${B}/hisi.symvers
    : > "$symbols"
    install -d ${B}/kmod
    hisi_build source/common/drv
    for target in ${HISI_MSP_TARGETS}; do
        hisi_build source/msp/drv/$target
    done
    # these are built in the source directory and not copied by "all"
    for module in ${HISI_GPU_MODULES}; do
        install -m 0644 ${S}/source/msp/drv/gpu/$module ${B}/kmod/
    done
    install -m 0644 ${S}/source/msp/drv/dbe/hi_dbe.ko ${B}/kmod/
    # the kernel does not load modules with common symbols
    for module in ${B}/kmod/*.ko; do
        if ${NM} $module | grep -q ' C '; then
            bbfatal "$module has common symbols"
        fi
    done
}

do_install() {
    install -d ${D}${nonarch_base_libdir}/modules/${KERNEL_VERSION}/hisi
    install -m 0644 ${B}/kmod/*.ko ${D}${nonarch_base_libdir}/modules/${KERNEL_VERSION}/hisi/
    install -Dm0755 ${UNPACKDIR}/hisi-msp.init ${D}${sysconfdir}/init.d/hisi-msp.sh
    sed -i 's/@MODULES@/${HISI_MSP_LOAD}/' ${D}${sysconfdir}/init.d/hisi-msp.sh
    install -Dm0644 ${B}/hisi.symvers ${D}${includedir}/${BPN}/Module.symvers
    # headers for the drivers and programs above
    cd ${S}
    find source/common/include source/common/drv/include source/msp/include source/msp/drv/include \
        source/msp/api/include -name '*.h' -exec install -Dm0644 {} ${D}${includedir}/${BPN}/{} \;
}

# hi_media, hi_common ... are one package: they only work together.
KERNEL_SPLIT_MODULES = "0"
# the class appends the module directories without a space in front, so end with one
FILES:${PN} += "${sysconfdir}/init.d "
INSANE_SKIP:${PN} += "already-stripped"

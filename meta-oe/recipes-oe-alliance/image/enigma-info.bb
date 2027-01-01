SUMMARY = "enigma.info used by BoxInfo"
PRIORITY = "required"
MAINTAINER = "oe-alliance team"

require conf/license/license-gplv2.inc

deltask fetch
deltask unpack
deltask patch
deltask prepare_recipe_sysroot
deltask configure
deltask compile
deltask source_date_epoch

RCONFLICTS:${PN} = "enigma-kernel-module"
RREPLACES:${PN} = "enigma-kernel-module"

SSTATE_SKIP_CREATION = True

PACKAGE_ARCH = "${MACHINEBUILD}"
PV = "${IMAGE_VERSION}"
PR = "${@bb.utils.contains_any("DISTRO_NAME", "openvix openbh", "${IMAGE_BUILD}", "r${DATE}-${MACHINEBUILD}", d)}"
PR[vardepsexclude] = "DATE"
BUILD_VERSION[vardepsexclude] += "DATE"

PACKAGES = "${PN}"

S = "${UNPACKDIR}"

inherit python3-dir 

INFOFILE = "${libdir}/enigma.info"

RUST_VER = "${@d.getVar('RUSTVERSION').replace('%', '')}"
UPX_VER = "${@d.getVar('PREFERRED_VERSION_upx').replace('%', '')}"

do_install[nostamp] = True

do_install() {
    if [ "${MACHINEBUILD}" = "vusolo4k" -o "${MACHINE}" = "vusolo2" -o "${MACHINE}" = "vusolose" -o "${MACHINE}" = "vuduo2" -o "${MACHINE}" = "vuuno4k" -o "${MACHINE}" = "vuuno4kse" -o "${MACHINEBUILD}" = "vuultimo4k" -o "${MACHINE}" = "vuzero4k" -o "${MACHINEBUILD}" = "vuduo4k" -o "${MACHINEBUILD}" = "vuduo4kse" ]; then
        DRIVERSDATE=`grep "SRCDATE = " ${LAYERDIR_vuplus-layer}/recipes-drivers/vuplus-dvb-proxy-${MACHINEBUILD}.bb | cut -b 12-19`
    elif [ "${MACHINE}" = "vuduo4klite" ]; then
        DRIVERSDATE=`grep "SRCDATE = " ${LAYERDIR_vuplusde-layer}/recipes-drivers/vuplus-platform-util-${MACHINE}.bb | cut -b 12-19`
    elif [ "${BRAND_OEM}" = "vuplus" ]; then
        DRIVERSDATE=`grep "SRCDATE = " ${LAYERDIR_vuplus-layer}/recipes-drivers/vuplus-dvb-modules-${MACHINEBUILD}.bb | cut -b 12-19`
    elif [ "${BRAND_OEM}" = "amiko" ]; then
        DRIVERSDATE=`grep "SRCDATE = " ${LAYERDIR_amiko-layer}/recipes-drivers/amiko-dvb-modules-${MACHINE}.bb | cut -b 12-19`
    elif [ "${BRAND_OEM}" = "beyonwiz" ]; then
        DRIVERSDATE=`grep "SRCDATE = " ${LAYERDIR_beyonwiz-layer}/recipes-drivers/beyonwiz-dvb-modules-${MACHINE}.bb | cut -b 12-19`
    elif [ "${BRAND_OEM}" = "qviart" ]; then
        DRIVERSDATE=`grep "SRCDATE = " ${LAYERDIR_qviart-layer}/recipes-drivers/qviart-dvb-modules-${MACHINE}.bb | cut -b 12-19`
    elif [ "${BRAND_OEM}" = "fulan" ]; then
        DRIVERSDATE=`grep "SRCDATE = " ${LAYERDIR_fulan-layer}/recipes-drivers/fulan-dvb-modules-${MACHINE}.bb | cut -b 12-19`
    elif [ "${BRAND_OEM}" = "LinkDroid" ]; then
        DRIVERSDATE=`grep "SRCDATE = " ${LAYERDIR_linkdroid-layer}/recipes-drivers/linkdroid-stb-${MACHINE}.bb | cut -b 12-19`
    elif [ "${BRAND_OEM}" = "xtrend" ]; then
        DRIVERSDATE=`grep -h "SRCDATE = " ${LAYERDIR_xtrend-layer}/recipes-drivers/et-dvb-modules-${MACHINEBUILD}.bb ${LAYERDIR_xtrend-layer}/recipes-drivers/et-dvb-modules-${MACHINE}.bb 2>/dev/null | head -n 1 | cut -b 12-19`
    elif [ "${BRAND_OEM}" = "entwopia" ]; then
        DRIVERSDATE=`grep "SRCDATE = " ${LAYERDIR_entwopia-layer}/recipes-drivers/entwopia-dvb-modules-${MACHINE}.bb | cut -b 12-19`
    elif [ "${BRAND_OEM}" = "dinobot" ]; then
        DRIVERSDATE=`grep "SRCDATE = " ${LAYERDIR_dinobot-layer}/recipes-drivers/dinobot-dvb-modules-${MACHINE}.bb | cut -b 12-19`
    elif [ "${BRAND_OEM}" = "dags" ]; then
        DRIVERSDATE=`grep "SRCDATE = " ${LAYERDIR_dags-layer}/recipes-drivers/dags-dvb-modules-${MACHINE_DRIVER}.bb | cut -b 12-19`
    elif [ "${MACHINE}" = "gb7252" -o "${MACHINE}" = "gb72604" ]; then
        DRIVERSDATE=`grep "SRCDATE = " ${LAYERDIR_gigablue-layer}/recipes-drivers/gigablue-platform-util-${MACHINE_DRIVER}.bb | cut -b 12-19`
    elif [ "${BRAND_OEM}" = "gigablue" ]; then
        DRIVERSDATE=`grep "SRCDATE = " ${LAYERDIR_gigablue-layer}/recipes-drivers/gigablue-dvb-modules-${MACHINE_DRIVER}.bb | cut -b 12-19`
    elif [ "${BRAND_OEM}" = "odin" ]; then
        DRIVERSDATE=`grep "SRCDATE = " ${LAYERDIR_odin-layer}/recipes-drivers/odin-dvb-modules-${MACHINE_DRIVER}.bb | cut -b 12-19`
    elif [ "${BRAND_OEM}" = "octagon" ]; then
        DRIVERSDATE=`grep -h "SRCDATE = " ${LAYERDIR_octagon-layer}/recipes-drivers/octagon-dvb-modules-${MACHINEBUILD}.bb ${LAYERDIR_octagon-layer}/recipes-drivers/octagon-dvb-modules-${MACHINE}.bb 2>/dev/null | head -n 1 | cut -b 12-19`
    elif [ "${BRAND_OEM}" = "uclan" ]; then
        DRIVERSDATE=`grep "SRCDATE = " ${LAYERDIR_uclan-layer}/recipes-drivers/uclan-dvb-modules-${MACHINE}.bb | cut -b 12-19`
    elif [ "${BRAND_OEM}" = "ini" ]; then
        DRIVERSDATE=`grep "SRCDATE = " ${LAYERDIR_ini-layer}/recipes-drivers/ini-dvb-modules-${MACHINE_DRIVER}.bb | cut -b 12-19`
    elif [ "${BRAND_OEM}" = "xp" ]; then
        DRIVERSDATE=`grep "SRCDATE = " ${LAYERDIR_xp-layer}/recipes-drivers/xp-dvb-modules-${MACHINE}.bb | cut -b 12-19`
    elif [ "${BRAND_OEM}" = "cube" ]; then
        DRIVERSDATE=`grep "SRCDATE = " ${LAYERDIR_cube-layer}/recipes-drivers/e2bmc-dvb-modules-cube.bb | cut -b 12-19`
    elif [ "${BRAND_OEM}" = "ebox" ]; then
        DRIVERSDATE=`grep "SRCDATE = " ${LAYERDIR_ebox-layer}/recipes-drivers/ebox-dvb-modules-${MACHINE}.bb | cut -b 12-19`
    elif [ "${BRAND_OEM}" = "ixuss" ]; then
        DRIVERSDATE=`grep "SRCDATE = " ${LAYERDIR_ixuss-layer}/recipes-drivers/ixuss-dvb-modules-${MACHINE}.bb | cut -b 12-19`
    elif [ "${BRAND_OEM}" = "azbox" ]; then
        DRIVERSDATE=`grep "SRCDATE = " ${LAYERDIR_azbox-layer}/recipes-drivers/azbox-dvb-modules.bb | cut -b 12-19`
    elif [ "${MACHINE}" = "blackbox7405" ]; then
        DRIVERSDATE=`grep "SRCDATE = " ${LAYERDIR_blackbox-layer}/recipes-drivers/blackbox-dvb-modules-blackbox7405.bb | cut -b 12-19`
    elif [ "${BRAND_OEM}" = "formuler" ]; then
        if [ "${MACHINEBUILD}" = "formuler1" ] || [ "${MACHINEBUILD}" = "formuler3" ] || [ "${MACHINEBUILD}" = "formuler4" ]; then
            DRIVERSDATE=`grep "SRCDATE = " ${LAYERDIR_formuler-layer}/recipes-drivers/formuler-dvb-modules-${MACHINEBUILD}.bb | cut -b 12-19`
        else
            DRIVERSDATE=`grep "SRCDATE = " ${LAYERDIR_formuler-layer}/recipes-drivers/formuler-dvb-modules-al-${MACHINEBUILD}.bb | cut -b 12-19`
        fi
    elif [ "${BRAND_OEM}" = "skylake" ]; then
        DRIVERSDATE=`grep "SRCDATE = " ${LAYERDIR_skylake-layer}/recipes-drivers/skylake-dvb-modules-${MACHINE}.bb | cut -b 12-19`
    elif [ "${BRAND_OEM}" = "tiviar" ]; then
        DRIVERSDATE=`grep "SRCDATE = " ${LAYERDIR_tiviar-layer}/recipes-drivers/tiviar-dvb-modules-${MACHINE}.bb | cut -b 12-19`
    elif [ "${BRAND_OEM}" = "gfutures" ]; then
        DRIVERSDATE=`grep "SRCDATE = " ${LAYERDIR_gfutures-layer}/recipes-drivers/gfutures-dvb-modules-${MACHINE_DRIVER}.bb | cut -b 12-19`
    elif [ "${BRAND_OEM}" = "tripledot" ]; then
        DRIVERSDATE=`grep "SRCDATE = " ${LAYERDIR_tripledot-layer}/recipes-drivers/tripledot-dvb-modules-${MACHINE}.bb | cut -b 12-19`
    elif [ "${BRAND_OEM}" = "airdigital" ]; then
        DRIVERSDATE=`grep "SRCDATE = " ${LAYERDIR_airdigital-layer}/recipes-drivers/airdigital-dvb-modules-${MACHINE_DRIVER}.bb | cut -b 12-19`
    elif [ "${BRAND_OEM}" = "ceryon" ]; then
        DRIVERSDATE=`grep "SRCDATE = " ${LAYERDIR_ceryon-layer}/recipes-drivers/ceryon-dvb-modules-${MACHINE_DRIVER}.bb | cut -b 12-19`
    elif [ "${BRAND_OEM}" = "broadmedia" ]; then
        DRIVERSDATE=`grep "SRCDATE = " ${LAYERDIR_broadmedia-layer}/recipes-drivers/broadmedia-dvb-modules-${MACHINE_DRIVER}.bb | cut -b 12-19`
    elif [ "${BRAND_OEM}" = "xcore" ]; then
        DRIVERSDATE=`grep "SRCDATE = " ${LAYERDIR_xcore-layer}/recipes-drivers/xcore-dvb-modules-${MACHINE_DRIVER}.bb | cut -b 12-19`
    elif [ "${BRAND_OEM}" = "ax" ]; then
        DRIVERSDATE=`grep "SRCDATE = " ${LAYERDIR_ax-layer}/recipes-drivers/ax-dvb-modules-${MACHINE}.bb | cut -b 12-19`
    elif [ "${BRAND_OEM}" = "ultramini" ]; then
        DRIVERSDATE=`grep "SRCDATE = " ${LAYERDIR_ultramini-layer}/recipes-drivers/ultramini-dvb-modules-${MACHINE_DRIVER}.bb | cut -b 12-19`
    elif [ "${BRAND_OEM}" = "wetek" ]; then
        DRIVERSDATE="${@d.getVar('WETEK_DRIVERSDATE') or 'N/A'}"
    elif [ "${BRAND_OEM}" = "protek" ]; then
        DRIVERSDATE=`grep "SRCDATE = " ${LAYERDIR_protek-layer}/recipes-drivers/protek-dvb-modules-${MACHINE}.bb | cut -b 12-19`
    elif [ "${BRAND_OEM}" = "edision" ]; then
        DRIVERSDATE=`grep "SRCDATE = " ${LAYERDIR_edision-layer}/recipes-drivers/edision-dvb-modules-${MACHINEBUILD}.bb | cut -b 12-19`
    elif [ "${BRAND_OEM}" = "maxytec" ]; then
        DRIVERSDATE=`grep "SRCDATE = " ${LAYERDIR_maxytec-layer}/recipes-drivers/maxytec-dvb-modules-${MACHINE}.bb | cut -b 12-19`
    elif [ "${BRAND_OEM}" = "abcom" ]; then
        DRIVERSDATE=`grep "SRCDATE = " ${LAYERDIR_abcom-layer}/recipes-drivers/abcom-dvb-modules-${MACHINEBUILD}.bb | cut -b 12-19`
    elif [ "${BRAND_OEM}" = "anadol" ]; then
        DRIVERSDATE=`grep "SRCDATE = " ${LAYERDIR_anadol-layer}/recipes-drivers/anadol-dvb-modules-${MACHINE}.bb | cut -b 12-19`
    elif [ "${BRAND_OEM}" = "dreambox" ]; then
        if [ "${MACHINEBUILD}" = "dm7080" ]; then
            DRIVERSDATE="20190502"
        elif [ "${MACHINEBUILD}" = "dm820" ]; then
            DRIVERSDATE="20181018"
        elif [ "${MACHINE}" = "dm520" ]; then
            DRIVERSDATE="20180222"
        elif [ "${MACHINE}" = "dm800" ]; then
            DRIVERSDATE="20131228"
        elif [ "${MACHINE}" = "dm8000" ]; then
            DRIVERSDATE="20140604"
        elif [ "${MACHINE}" = "dm7020hd" ] || [ "${MACHINEBUILD}" = "dm7020hdv2" ]; then
            DRIVERSDATE="20161019"
        elif [ "${MACHINEBUILD}" = "dm800se" ]; then
            DRIVERSDATE="20151201"
        elif [ "${MACHINEBUILD}" = "dm800sev2" ]; then
            DRIVERSDATE="20151201"
        elif [ "${MACHINEBUILD}" = "dm900" ]; then
            DRIVERSDATE="20200226"
        elif [ "${MACHINEBUILD}" = "dm920" ]; then
            DRIVERSDATE="20200321"
        elif [ "${MACHINEBUILD}" = "dreamone" ]; then
            DRIVERSDATE="20230404"
        elif [ "${MACHINEBUILD}" = "dreamtwo" ]; then
            DRIVERSDATE="20230404"
        else
            DRIVERSDATE="20150618"
        fi
    else
        DRIVERSDATE='N/A'
    fi
    install -d ${D}${libdir}
    printf "architecture='${DEFAULTTUNE}'\n" > ${D}${INFOFILE}
    printf "avjack=${HAVE_AV_JACK}\n" >> ${D}${INFOFILE}
    printf "blindscanbinary='${BLINDSCAN_BINARY}'\n" >> ${D}${INFOFILE}
    printf "brand='${BRAND_OEM}'\n" >> ${D}${INFOFILE}
    printf "chkrootmb=${HAVE_CHKROOTMB}\n" >> ${D}${INFOFILE}
    printf "ci=${HAVE_CI}\n" >> ${D}${INFOFILE}
    printf "compiledate='${DATE}'\n" >> ${D}${INFOFILE}
    printf "dboxlcd=${SUPPORT_DBOXLCD}\n" >> ${D}${INFOFILE}
    printf "developername='${DEVELOPER_NAME}'\n" >> ${D}${INFOFILE}
    printf "displaybrand='${MACHINE_BRAND}'\n" >> ${D}${INFOFILE}
    printf "displaydistro='${DISPLAY_DISTRO}'\n" >> ${D}${INFOFILE}
    printf "displaymodel='${MACHINE_NAME}'\n" >> ${D}${INFOFILE}
    printf "displaytype='${DISPLAY_TYPE}'\n" >> ${D}${INFOFILE}
    printf "distro='${DISTRO_NAME}'\n" >> ${D}${INFOFILE}
    printf "driversdate='${DRIVERSDATE}'\n" >> ${D}${INFOFILE}
    printf "dvi=${HAVE_DVI}\n" >> ${D}${INFOFILE}
    printf "e2egl=${HAVE_E2EGL}\n" >> ${D}${INFOFILE}
    printf "feedsurl='${DISTRO_FEED_URI}'\n" >> ${D}${INFOFILE}
    printf "fhdskin=${HAVE_FHDSKIN}\n" >> ${D}${INFOFILE}
    printf "fpu='${TARGET_FPU}'\n" >> ${D}${INFOFILE}
    printf "friendlyfamily='${FRIENDLY_FAMILY}'\n" >> ${D}${INFOFILE}
    printf "hasUBIMB=${HAVE_UBIMB}\n" >> ${D}${INFOFILE}
    printf "hdmi=${HAVE_HDMI}\n" >> ${D}${INFOFILE}
    printf "hdmifhdin=${HAVE_HDMI_IN_FHD}\n" >> ${D}${INFOFILE}
    printf "hdmihdin=${HAVE_HDMI_IN_HD}\n" >> ${D}${INFOFILE}
    printf "hdmistandbymode=${HDMISTANDBY_MODE}\n" >> ${D}${INFOFILE}
    printf "imagebuild='${BUILD_VERSION}'\n" >> ${D}${INFOFILE}
    printf "imagedevbuild='${DEVELOPER_BUILD_VERSION}'\n" >> ${D}${INFOFILE}
    printf "imagedir='${IMAGEDIR}'\n" >> ${D}${INFOFILE}
    printf "imagefs='${IMAGE_FSTYPES}'\n" >> ${D}${INFOFILE}
    printf "imagetype='${DISTRO_TYPE}'\n" >> ${D}${INFOFILE}
    printf "imageversion='${DISTRO_VERSION}'\n" >> ${D}${INFOFILE}
    printf "imglanguage='${LANGUAGE}'\n" >> ${D}${INFOFILE}
    printf "imgrevision='${BUILD_VERSION}'\n" >> ${D}${INFOFILE}
    printf "imgversion='${IMAGE_VERSION}'\n" >> ${D}${INFOFILE}
    variable="${PREFERRED_VERSION_${PREFERRED_PROVIDER_virtual/kernel}}"
    cleaned_variable="${variable//.%/}"
    printf "kernel='%s'\n" "$cleaned_variable" >> ${D}${INFOFILE}
    printf "kexecmb=${HAVE_KEXECMB}\n" >> ${D}${INFOFILE}
    printf "kernelfile='${KERNEL_FILE}'\n" >> ${D}${INFOFILE}
    printf "machinebuild='${MACHINEBUILD}'\n" >> ${D}${INFOFILE}
    printf "mediaservice='${MEDIASERVICE}'\n" >> ${D}${INFOFILE}
    printf "middleflash=${HAVE_MIDDLEFLASH}\n" >> ${D}${INFOFILE}
    printf "mkubifs='${MKUBIFS_ARGS}'\n" >> ${D}${INFOFILE}
    printf "model='${MACHINE}'\n" >> ${D}${INFOFILE}
    printf "mtdbootfs='${MTD_BOOTFS}'\n" >> ${D}${INFOFILE}
    printf "mtdkernel='${MTD_KERNEL}'\n" >> ${D}${INFOFILE}
    printf "mtdrootfs='${MTD_ROOTFS}'\n" >> ${D}${INFOFILE}
    if [ -z "${MTD_BLACK}" ]; then
        MTD_BLACK="mtd"
    fi
    printf "mtdblack='${MTD_BLACK}'\n" >> ${D}${INFOFILE}
    printf "multilib=${HAVE_MULTILIB}\n" >> ${D}${INFOFILE}
    printf "multitranscoding=${HAVE_MULTITRANSCODING}\n" >> ${D}${INFOFILE}
    printf "oe='${OE_VER}'\n" >> ${D}${INFOFILE}
    printf "platform='${STB_PLATFORM}'\n" >> ${D}${INFOFILE}
    printf "python='${PYTHON_BASEVERSION}'\n" >> ${D}${INFOFILE}
    printf "rca=${HAVE_RCA}\n" >> ${D}${INFOFILE}
    printf "rcidnum=${RCIDNUM}\n" >> ${D}${INFOFILE}
    printf "rcname='${RCNAME}'\n" >> ${D}${INFOFILE}
    printf "rctype=${RCTYPE}\n" >> ${D}${INFOFILE}
    printf "rootfile='${ROOTFS_FILE}'\n" >> ${D}${INFOFILE}
    printf "rust='${RUST_VER}'\n" >> ${D}${INFOFILE}
    printf "scart=${HAVE_SCART}\n" >> ${D}${INFOFILE}
    printf "noscartswitch=${HAVE_NO_SCART_SWITCH}\n" >> ${D}${INFOFILE}
    printf "scartyuv=${HAVE_SCART_YUV}\n" >> ${D}${INFOFILE}
    if [ "${DISTRO}" = "openatv" ]; then
        printf "singlecore=${@bb.utils.contains('MACHINE_FEATURES', 'singlecore', 'True', 'False', d)}\n" >> ${D}${INFOFILE}
    fi
    printf "smallflash=${HAVE_SMALLFLASH}\n" >> ${D}${INFOFILE}
    printf "socfamily='${SOC_FAMILY}'\n" >> ${D}${INFOFILE}
    printf "svideo=${HAVE_SVIDEO}\n" >> ${D}${INFOFILE}
    printf "timerwakeupmode=${TIMERWAKEUP_MODE}\n" >> ${D}${INFOFILE}
    printf "transcoding=${HAVE_TRANSCODING}\n" >> ${D}${INFOFILE}
    printf "ubinize='${UBINIZE_ARGS}'\n" >> ${D}${INFOFILE}
    grep -q "inherit.*upx-compress" ${OEA-META-OE-BASE}/recipes-oe-alliance/enigma2/enigma2.bb && printf "upx='${UPX_VER}'\n" >> ${D}${INFOFILE}
    printf "vfdsymbol=${HAVE_VFDSYMBOL}\n" >> ${D}${INFOFILE}
    printf "wol=${HAVE_WOL}\n" >> ${D}${INFOFILE}
    printf "wwol=${HAVE_WWOL}\n" >> ${D}${INFOFILE}
    printf "wqhdskin=${HAVE_WQHDSKIN}\n" >> ${D}${INFOFILE}
    printf "yocto='${YOCTO_VERSION}'\n" >> ${D}${INFOFILE}
    printf "yuv=${HAVE_YUV}\n" >> ${D}${INFOFILE}
    printf "checksum=%s\n" $(md5sum "${D}${INFOFILE}" | awk '{print $1}') >> ${D}${INFOFILE}
}

# PREFERRED_VERSION_upx-native is a lazy expression with a :mipsarch override.
# Its expansion depends on the parse context (raw expression versus the resolved
# version), which flips do_install's signature and triggers taskhash mismatches
# at task write time. Exclude UPX_VER so that subtree is not hashed; the upx
# version is informational only and not used to build anything here.
do_install[vardepsexclude] += " DATE DATETIME IMAGE_BUILD MACHINEBUILD UPX_VER"

FILES:${PN}:append = " /usr"

do_deploy() {
	install -d ${DEPLOY_DIR_IMAGE}
	install -m 0644 ${D}${INFOFILE} ${DEPLOY_DIR_IMAGE}/enigma-${MACHINEBUILD}.txt
}

addtask deploy before do_package after do_install

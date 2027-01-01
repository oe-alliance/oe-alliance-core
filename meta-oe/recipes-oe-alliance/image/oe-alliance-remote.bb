DESCRIPTION = "OE-Alliance remote control and box image files for Enimga2 and OpenWebIF."
MAINTAINER = "OE-Alliance"
require conf/license/license-gplv2.inc
PACKAGE_ARCH = "${MACHINEBUILD}"

inherit gitpkgv

SRCREV = "${AUTOREV}"

PV = "${IMAGE_VERSION}+git"
PKGV = "${IMAGE_VERSION}+git${GITPKGV}"
# r4: universal images choose the pictures of the box at every start
PR = "r4-${MACHINEBUILD}"

do_configure[nostamp] = True

SRC_URI = "git://github.com/oe-alliance/remotes.git;protocol=https;branch=master \
    file://box-pictures \
"

do_install() {
    install -d ${D}${datadir}/enigma2
    install -d ${D}${datadir}/enigma2/hardware
    install -d ${D}${datadir}/enigma2/rc
    install -m 0644 ${S}/remotes.xml ${D}${datadir}/enigma2
    if [ ${RCNAME} != "dmm1" ] ; then
        install -m 0644 ${S}/png/${RCNAME}.png ${D}${datadir}/enigma2/hardware
        install -m 0644 ${S}/xml/${RCNAME}.xml ${D}${datadir}/enigma2/hardware
        install -m 0644 ${S}/png/${RCNAME}.png ${D}${datadir}/enigma2/rc
        install -m 0644 ${S}/xml/${RCNAME}.xml ${D}${datadir}/enigma2/rc
    fi
    install -m 0644 ${S}/png/dmm1.png ${D}${datadir}/enigma2/hardware
    install -m 0644 ${S}/xml/dmm1.xml ${D}${datadir}/enigma2/hardware
    install -m 0644 ${S}/png/dmm1.png ${D}${datadir}/enigma2/rc
    install -m 0644 ${S}/xml/dmm1.xml ${D}${datadir}/enigma2/rc
    if [ ${RCHARDWARE} == "VU" ] ; then
        for i in vu1 vu2 vu3 vu4 vu5 vu6 ; do
            install -m 0644 ${S}/png/${i}.png ${D}${datadir}/enigma2/hardware
            install -m 0644 ${S}/xml/${i}.xml ${D}${datadir}/enigma2/hardware
        done
        install -m 0644 ${S}/hardware/vu.xml ${D}${datadir}/enigma2/hardware/hardware.xml
    elif [ ${RCHARDWARE} == "GB" ] ; then
        for i in gb0 gb1 gb2 gb3 gb4 gb5 gb6 gb7 ; do
            install -m 0644 ${S}/png/${i}.png ${D}${datadir}/enigma2/hardware
            install -m 0644 ${S}/xml/${i}.xml ${D}${datadir}/enigma2/hardware
        done
        install -m 0644 ${S}/hardware/gb.xml ${D}${datadir}/enigma2/hardware/hardware.xml
    elif [ ${RCHARDWARE} == "BW" ] ; then
        for i in U4 ; do
            install -m 0644 ${S}/png/${i}.png ${D}${datadir}/enigma2/hardware
            install -m 0644 ${S}/xml/${i}.xml ${D}${datadir}/enigma2/hardware
        done
        install -m 0644 ${S}/hardware/bw.xml ${D}${datadir}/enigma2/hardware/hardware.xml
    elif [ ${RCHARDWARE} == "V1" ] ; then
        for i in odinm9 dmm1 et9x00 dmm2 et7x00 vu1 et8000 et6500 et4x00 xp1000 hd1100 formuler1 hd2400 zgemma1 wwio1 sf3038 gb0 miraclebox e3hd ini5 beyonwiz1 ; do
            install -m 0644 ${S}/png/${i}.png ${D}${datadir}/enigma2/hardware
            install -m 0644 ${S}/xml/${i}.xml ${D}${datadir}/enigma2/hardware
        done
        install -m 0644 ${S}/hardware/v1.xml ${D}${datadir}/enigma2/hardware/hardware.xml
    elif [ ${RCHARDWARE} == "V2" ] ; then
        for i in  odinm9 dmm1 et9x00 dmm2 et7x00 vu1 et8000 et6500 et4x00 xp1000 hd1100 formuler1 hd2400 zgemma1 zgemma3 zgemma5 wwio1 e4hd ax4 hd60 zgemma6 ; do
            install -m 0644 ${S}/png/${i}.png ${D}${datadir}/enigma2/hardware
            install -m 0644 ${S}/xml/${i}.xml ${D}${datadir}/enigma2/hardware
        done
        install -m 0644 ${S}/hardware/v2.xml ${D}${datadir}/enigma2/hardware/hardware.xml
    else
        printf '<hardware>\n\t<remotes>\n\t\t<remote rcName="%s" rcType="%s" name="Default" />\n\t</remotes>\n</hardware>' '${RCNAME}' '${RCTYPE}' > ${D}${datadir}/enigma2/hardware/hardware.xml
    fi
    if [ ${MACHINEBUILD} = "ventonhdx" ]; then
        install -m 0644 ${S}/boxes/uniboxhd1.png ${D}${datadir}/enigma2/hardware/uniboxhd1_front.png
        install -m 0644 ${S}/boxes/uniboxhd2.png ${D}${datadir}/enigma2/hardware/uniboxhd2_front.png
        install -m 0644 ${S}/boxes/uniboxhd3.png ${D}${datadir}/enigma2/hardware/uniboxhd3_front.png
        install -m 0644 ${S}/png/ini1.png ${D}${datadir}/enigma2/hardware/ini1.png
    elif [ ${MACHINEBUILD} = "et6x00" ]; then
        install -m 0644 ${S}/boxes/et6x00.png ${D}${datadir}/enigma2/hardware/et6x00_front.png
        install -m 0644 ${S}/boxes/et6500.png ${D}${datadir}/enigma2/hardware/et6500_front.png
        install -m 0644 ${S}/png/et6500.png ${D}${datadir}/enigma2/hardware/et6500.png
    elif [ ${MACHINEBUILD} = "azboxhd" ]; then
        install -m 0644 ${S}/boxes/elite.png ${D}${datadir}/enigma2/hardware/elite_front.png
        install -m 0644 ${S}/boxes/premium.png ${D}${datadir}/enigma2/hardware/premium_front.png
        install -m 0644 ${S}/boxes/premium+.png ${D}${datadir}/enigma2/hardware/premium+_front.png
        install -m 0644 ${S}/boxes/ultra.png ${D}${datadir}/enigma2/hardware/ultra_front.png
    elif [ ${MACHINEBUILD} = "atemio6x00" ]; then
        install -m 0644 ${S}/boxes/atemio6100.png ${D}${datadir}/enigma2/hardware/atemio6100_front.png
        install -m 0644 ${S}/boxes/atemio6200.png ${D}${datadir}/enigma2/hardware/atemio6200_front.png
    elif [ ${MACHINEBUILD} = "et7x00" ]; then
        install -m 0644 ${S}/boxes/et7000.png ${D}${datadir}/enigma2/hardware/et7000_front.png
        install -m 0644 ${S}/boxes/et7100.png ${D}${datadir}/enigma2/hardware/et7100_front.png
        install -m 0644 ${S}/boxes/et7500.png ${D}${datadir}/enigma2/hardware/et7500_front.png
    elif [ ${MACHINEBUILD} = "et9x00" ]; then
        install -m 0644 ${S}/png/et9500.png ${D}${datadir}/enigma2/hardware/et9500.png
    elif [ ${MACHINEBUILD} = "twinboxlcd" ]; then
        install -m 0644 ${S}/boxes/twinboxlcdci.png ${D}${datadir}/enigma2/hardware/twinboxlcdci_front.png
        install -m 0644 ${S}/boxes/twinboxlcd.png ${D}${datadir}/enigma2/hardware/twinboxlcd_front.png
    elif [ ${MACHINEBUILD} = "dm520" ]; then
        install -m 0644 ${S}/boxes/dm520.png ${D}${datadir}/enigma2/hardware/dm520_front.png
        install -m 0644 ${S}/boxes/dm525.png ${D}${datadir}/enigma2/hardware/dm525_front.png
    elif [ ${MACHINEBUILD} = "dm900" ]; then
        install -m 0644 ${S}/boxes/dm900.png ${D}${datadir}/enigma2/hardware/dm900_front.png
        install -m 0644 ${S}/boxes/dm920.png ${D}${datadir}/enigma2/hardware/dm920_front.png
    elif [ ${MACHINEBUILD} = "sf8008" ]; then
        install -m 0644 ${S}/boxes/sf8008.png ${D}${datadir}/enigma2/hardware/sf8008_front.png
        install -m 0644 ${S}/boxes/sf8008s.png ${D}${datadir}/enigma2/hardware/sf8008s_front.png
        install -m 0644 ${S}/boxes/sf8008t.png ${D}${datadir}/enigma2/hardware/sf8008t_front.png.png
    elif [ ${MACHINEBUILD} = "sfx6008" ]; then
        install -m 0644 ${S}/boxes/sfx6008.png ${D}${datadir}/enigma2/hardware/sfx6008_front.png
        install -m 0644 ${S}/boxes/sfx6018.png ${D}${datadir}/enigma2/hardware/sfx6018_front.png
    elif [ ${MACHINEBUILD} = "sx88v2" ]; then
        install -m 0644 ${S}/boxes/sx888.png ${D}${datadir}/enigma2/hardware/sx888_front.png
        install -m 0644 ${S}/boxes/sx88v2.png ${D}${datadir}/enigma2/hardware/sx88v2_front.png
    elif [ ${MACHINEBUILD} = "ustym4kpro" ]; then
        install -m 0644 ${S}/boxes/ustym4kpro.png ${D}${datadir}/enigma2/hardware/ustym4kpro_front.png
        install -m 0644 ${S}/boxes/ustym4kprosingle.png ${D}${datadir}/enigma2/hardware/ustym4kprosingle_front.png
        install -m 0644 ${S}/boxes/ustym4kprotwin.png ${D}${datadir}/enigma2/hardware/ustym4kprotwin_front.png
    # One image for the boxes of many makers: the pictures of the image, and those of the boxes
    # with image="<machine>" in remotes.xml. box-pictures takes the ones of the box at every start.
    elif [ "${UNIVERSAL_IMAGE}" = "1" ]; then
        install -d ${D}${datadir}/enigma2/hardware/boxes
        for i in ${MACHINEBUILD} $(sed -n 's/.* model="\([^"]*\)" .* image="${MACHINEBUILD}".*/\1/p' ${S}/remotes.xml) ; do
            install -m 0644 ${S}/boxes/${i}.png ${D}${datadir}/enigma2/hardware/boxes
        done
        for i in $(sed -n 's/.* codeName="\([^"]*\)" .* image="${MACHINEBUILD}".*/\1/p' ${S}/remotes.xml) ; do
            install -m 0644 ${S}/png/${i}.png ${D}${datadir}/enigma2/hardware
            install -m 0644 ${S}/xml/${i}.xml ${D}${datadir}/enigma2/hardware
            install -m 0644 ${S}/png/${i}.png ${D}${datadir}/enigma2/rc
            install -m 0644 ${S}/xml/${i}.xml ${D}${datadir}/enigma2/rc
        done
        install -m 0644 ${S}/boxes/${MACHINEBUILD}.png ${D}${datadir}/enigma2/hardware/${MACHINEBUILD}_front.png
        install -Dm0755 ${UNPACKDIR}/box-pictures ${D}${sysconfdir}/init.d/box-pictures
        sed -i -e 's/@RCNAME@/${RCNAME}/' ${D}${sysconfdir}/init.d/box-pictures
        grep -qx 'remote=${RCNAME}' ${D}${sysconfdir}/init.d/box-pictures
        # after S41amlx3sd-multiboot and S41allwinnersd-boxinfo, which name the box
        install -d ${D}${sysconfdir}/rcS.d
        ln -s ../init.d/box-pictures ${D}${sysconfdir}/rcS.d/S42box-pictures
    else
        install -m 0644 ${S}/boxes/${MACHINEBUILD}.png ${D}${datadir}/enigma2/hardware/${MACHINEBUILD}_front.png
    fi
}

# An update brings the pictures of the image back: take those of the box again.
pkg_postinst:${PN}() {
    if [ -z "$D" ] && [ -x ${sysconfdir}/init.d/box-pictures ] ; then
        ${sysconfdir}/init.d/box-pictures start
    fi
}

FILES:${PN} = "${datadir}/enigma2 ${datadir}/enigma2/rc ${datadir}/enigma2/hardware ${sysconfdir}/init.d ${sysconfdir}/rcS.d"

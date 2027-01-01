SUMMARY = "Glamour Aura FHD ATV skin for new generation STBs with OpenATV/OE-A based images"
MAINTAINER = "MCelliotG"
require conf/license/license-gplv2.inc
require conf/python/python3-compileall.inc

inherit allarch gitpkgv

SRCREV = "${AUTOREV}"

PV = "14.x+git"
PKGV = "14.x+git${GITPKGV}"

RRECOMMENDS:${PN} = "enigma2-plugin-extensions-weathermsn enigma2-plugin-extensions-bitrate"

SRC_URI = "git://github.com/MCelliotG/GlamourAuraFHD-ATV-skin.git;protocol=https;branch=master"

FILES:${PN} = "/usr/*"

do_install() {
    install -d ${D}/usr/share/enigma2
    cp -r --no-preserve=ownership ${S}/usr ${D}/
    chmod -R a+rX ${D}/usr/share/enigma2/
}

pkg_preinst:${PN} () {
#!/bin/sh
echo "                        *******                             "
echo "                  ******       *****                        "
echo "             ****                   ****                    "
echo "          ***                            ***                "
echo "        **    GLAMOUR AURA FHD ATV SKIN     **              "
echo "                a skin by MCelliotG                         "
echo "                                                            "
echo "                                                            "
echo "        *********    DISCLAIMER      *********              "
echo "Glamour Aura FHD ATV skin requires a minimal CPU @ 1000 Mhz."
echo "Glamour Aura FHD ATV is NOT guaranteed to work on slower or older receivers."
echo "                                             "
echo "                                             "
echo "                                             "
echo "                                             "
# Nothing to keep when the image is built (offline root file system).
[ -n "$D" ] && exit 0
echo "Checking if a previous version of Glamour Aura FHD ATV skin is installed..."
# An upgrade keeps only the user's choices of the skin: the screens chosen in the skin's setup
# (mySkin, mySkin_off) and the skin_user_*.xml parts. All other files come from the new version.
for SKIN in GlamourAuraFHD-ATV GlamourAuraWQHD-ATV; do
    DIR=/usr/share/enigma2/$SKIN
    KEEP=/tmp/$SKIN.user
    rm -rf $KEEP
    if [ -d $DIR ]; then
        mkdir -p $KEEP
        for ITEM in mySkin mySkin_off skin_user_*.xml; do
            if [ -e "$DIR/$ITEM" ] || [ -L "$DIR/$ITEM" ]; then
                cp -a "$DIR/$ITEM" $KEEP/
            fi
        done
    fi
done
echo "                                                   "
echo "Glamour Aura FHD ATV skin is now being installed..."
echo "                                                   "
}

pkg_postinst:${PN} () {
#!/bin/sh
[ -n "$D" ] && exit 0
for SKIN in GlamourAuraFHD-ATV GlamourAuraWQHD-ATV; do
    DIR=/usr/share/enigma2/$SKIN
    KEEP=/tmp/$SKIN.user
    if [ -d $KEEP ] && [ -d $DIR ]; then
        cp -a $KEEP/. $DIR/
        # A chosen screen that the new version no longer has: its link is dropped.
        for LINK in $DIR/mySkin_off/* $DIR/skin_user_*.xml; do
            if [ -L "$LINK" ] && [ ! -e "$LINK" ]; then
                rm -f "$LINK"
            fi
        done
    fi
    rm -rf $KEEP
done
echo "                                                                        "
echo "Glamour Aura FHD ATV skin is now successfully installed on your receiver"
echo "                       Enjoy!!!                                         "
}

pkg_prerm:${PN} () {
#!/bin/sh
echo "                                                                  "
echo "Glamour Aura FHD ATV skin is now being removed from your receiver."
echo "                                                                  "
}

pkg_postrm:${PN} () {
#!/bin/sh
[ -n "$D" ] && exit 0
# Only when the skin is removed, never on an upgrade (opkg runs this with "upgrade" then).
case "$1" in
    remove|purge)
        rm -rf /usr/share/enigma2/GlamourAuraFHD-ATV /usr/share/enigma2/GlamourAuraWQHD-ATV /usr/share/enigma2/GACommonWQHD
        rm -f /usr/lib/enigma2/python/Components/Converter/Glam*
        rm -f /usr/lib/enigma2/python/Components/Renderer/Glam*
        echo "                                                                      "
        echo "Glamour Aura FHD ATV skin was successfully removed from your receiver."
        echo "Please, restart Enigma2."
        echo "                                                                      "
        ;;
esac
}

do_package_qa[noexec] = True

SUMMARY = "OE-Alliance Distro OpenATV - branding, skin, and distro-specific plugins"
LICENSE = "MIT"
LIC_FILES_CHKSUM = "file://${COMMON_LICENSE_DIR}/MIT;md5=0835ade698e0bcf8506ecda2f7b4f302 \
                    file://${COREBASE}/meta/COPYING.MIT;md5=3da9cfbcb788c80a0384361b4de20420"

PACKAGE_ARCH = "${MACHINE_ARCH}"
PR = "r4"

inherit packagegroup

ALLOW_EMPTY:${PN} = "1"

OPENATV_COMMON = "\
    openatv-version-info \
    openatv-bootlogo \
    enigma-info \
    chrony \
    enigma2-skindefault \
    socketdaemon \
    e2-route-metric \
    "

OPENATV_SMALLBOX = "\
    enigma2-plugin-skins-umbra \
    "

OPENATV_STANDARD = "\
    packagegroup-oea-network-server \
    oe-alliance-picon-feed \
    fstrim-cron \
    dosfstools \
    hdparm \
    smartmontools \
    coreutils-stdbuf \
    recoverymanager \
    ${OPENATV_EXTENDED} \
    "

RDEPENDS:${PN} = "\
    ${OPENATV_COMMON} \
    ${@d.getVar('OPENATV_SMALLBOX') if bb.utils.contains('MACHINE_FEATURES', 'smallflash', True, False, d) else d.getVar('OPENATV_STANDARD')} \
    "

OPENATV_EXTENDED = "\
    dhrystone \
    streambench \
    ntfs-3g \
    unrar \
    tar \
    flip \
    hddtemp \
    rtmpdump \
    zip \
    ofgwrite \
    ${@bb.utils.contains("MACHINE_FEATURES", "dreamboxv1", "mtd-utils-jffs2", "", d)} \
    ${@bb.utils.contains("MACHINE_FEATURES", "dreamboxv2", "e2fsprogs-badblocks", "", d)} \
    "

USBBOOT = "\
    ${@bb.utils.contains_any("MACHINE", "dm800se dm500hd", "", "enigma2-plugin-extensions-dflash", d)} \
    "

# Preinstall plugins without making the distro package depend on them.
OPENATV_SMALLBOX_PLUGINS = "${@bb.utils.contains('MACHINE_FEATURES', 'dvd', 'enigma2-plugin-extensions-dvdplayer', '', d)}"

OPENATV_STANDARD_PLUGINS = "\
    enigma2-plugin-extensions-crashreporter \
    enigma2-plugin-extensions-cutlisteditor \
    enigma2-plugin-extensions-dvdplayer \
    enigma2-plugin-extensions-filecommander \
    enigma2-plugin-extensions-atilehd \
    enigma2-plugin-extensions-enhancedmoviecenter \
    ${@bb.utils.contains("MACHINE_FEATURES", "dreamboxv1", "${USBBOOT}", "", d)} \
    ${@bb.utils.contains("MACHINE_FEATURES", "grautec", "enigma2-plugin-extensions-grautec", "", d)} \
    ${@bb.utils.contains("MACHINE_FEATURES", "dvbc-only", "", "enigma2-plugin-extensions-programmlistenupdater", d)} \
    "

RRECOMMENDS:${PN} = "\
    enigma2-plugin-systemplugins-hotplug \
    ${@d.getVar('OPENATV_SMALLBOX_PLUGINS') if bb.utils.contains('MACHINE_FEATURES', 'smallflash', True, False, d) else d.getVar('OPENATV_STANDARD_PLUGINS')} \
    "

RRECOMMENDS:${PN}:append:bre2zet2c = " enigma2-plugin-systemplugins-satipclient"
RRECOMMENDS:${PN}:append:bre2ze4k = " enigma2-plugin-systemplugins-satipclient"
RRECOMMENDS:${PN}:append:bre2ze = " enigma2-plugin-systemplugins-satipclient"
RRECOMMENDS:${PN}:append:dm900 = " enigma2-plugin-systemplugins-fsblupdater"
RRECOMMENDS:${PN}:append:dm920 = " enigma2-plugin-systemplugins-fsblupdater"
RRECOMMENDS:${PN}:append:dreamone = " enigma2-plugin-systemplugins-amlfrq enigma2-plugin-systemplugins-bluetoothsetup enigma2-plugin-extensions-quadpip"
RRECOMMENDS:${PN}:append:dreamtwo = " enigma2-plugin-systemplugins-amlfrq enigma2-plugin-systemplugins-bluetoothsetup enigma2-plugin-extensions-quadpip"
RRECOMMENDS:${PN}:append:dm7080 = " enigma2-plugin-systemplugins-bluetoothsetup"
RRECOMMENDS:${PN}:append:dm900 = " enigma2-plugin-systemplugins-bluetoothsetup"
RRECOMMENDS:${PN}:append:dm920 = " enigma2-plugin-systemplugins-bluetoothsetup"
RRECOMMENDS:${PN}:append:osmio4k = " enigma2-plugin-systemplugins-satipclient enigma2-plugin-extensions-simpleumount"
RRECOMMENDS:${PN}:append:osmio4kplus = " enigma2-plugin-systemplugins-satipclient enigma2-plugin-extensions-simpleumount"
RRECOMMENDS:${PN}:append:osmini4k = " enigma2-plugin-systemplugins-satipclient enigma2-plugin-extensions-simpleumount"

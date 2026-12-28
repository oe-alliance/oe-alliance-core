SUMMARY = "OE-Alliance Feed Core - packages built for online package feed"
LICENSE = "MIT"
LIC_FILES_CHKSUM = "file://${COMMON_LICENSE_DIR}/MIT;md5=0835ade698e0bcf8506ecda2f7b4f302 \
                    file://${COREBASE}/meta/COPYING.MIT;md5=3da9cfbcb788c80a0384361b4de20420"

PACKAGE_ARCH = "${MACHINE_ARCH}"

inherit packagegroup

ALLOW_EMPTY:${PN} = "1"

RDEPENDS:${PN} = "\
    bootlogos-enigma2-meta \
    dvb-usb-drivers-meta \
    extrahw-drivers-meta \
    network-usb-drivers-meta \
    picons-enigma2-meta \
    ${@bb.utils.contains("MACHINE_FEATURES", "skins1080", "dreamplex-skins-meta", "", d)} \
    meta-enigma2-dvdburn \
    enigma2-plugin-drivers-exfat \
    enigma2-plugin-drivers-iptables \
    enigma2-plugin-drivers-ntfs-3g \
    enigma2-plugin-drivers-usbserial \
    enigma2-plugin-extensions-autoblchanger \
    enigma2-plugin-extensions-antilogo \
    enigma2-plugin-extensions-autoblchanger \
    enigma2-plugin-extensions-autobouquets \
    enigma2-plugin-extensions-bitrate \
    enigma2-plugin-extensions-bouquetcleanup \
    enigma2-plugin-extensions-bouquetmakerxtream \
    enigma2-plugin-extensions-boxdeck \
    enigma2-plugin-extensions-cacheflush \
    enigma2-plugin-extensions-chefkoch \
    enigma2-plugin-extensions-clevertanken \
    enigma2-plugin-extensions-dlnabrowser \
    enigma2-plugin-extensions-dlnaserver \
    enigma2-plugin-extensions-dreamplex \
    enigma2-plugin-extensions-e2embyclient \
    enigma2-plugin-extensions-e2games \
    enigma2-plugin-extensions-e2iplayer \
    enigma2-plugin-extensions-e2iplayer-deps \
    enigma2-plugin-extensions-e2piconizer \
    enigma2-plugin-extensions-enigmalight \
    enigma2-plugin-extensions-enigmawelt \
    enigma2-plugin-extensions-epgtranslator \
    enigma2-plugin-extensions-estalker \
    enigma2-plugin-extensions-fempa \
    enigma2-plugin-extensions-gerbera \
    enigma2-plugin-extensions-jediepgxtream \
    enigma2-plugin-extensions-lamedbmerger \
    enigma2-plugin-extensions-lcd4linux \
    enigma2-plugin-extensions-lottoextended \
    enigma2-plugin-extensions-magentamusik360 \
    enigma2-plugin-extensions-mediaplayer2 \
    enigma2-plugin-extensions-mediathekviewweb \
    enigma2-plugin-extensions-mediatomb \
    enigma2-plugin-extensions-moviemanager \
    enigma2-plugin-extensions-newsreader \
    enigma2-plugin-extensions-openwebif \
    enigma2-plugin-extensions-permanentvfdclock \
    enigma2-plugin-extensions-piconmanager \
    enigma2-plugin-extensions-piconsupdater \
    enigma2-plugin-extensions-picturecenterfs \
    enigma2-plugin-extensions-planerfs \
    enigma2-plugin-extensions-ppanel \
    enigma2-plugin-extensions-remotechannelstreamconverter \
    ${@bb.utils.contains("MACHINE_FEATURES", "retrogaming", d.getVar("RETROGAMING_FEED_PACKAGES"), "", d) if d.getVar('DISTRO') == 'openatv' else ''} \
    ${@bb.utils.contains("MACHINE_FEATURES", "retrogaming-highperformance", d.getVar("RETROGAMING_HIGH_PERFORMANCE_FEED_PACKAGES"), "", d) if d.getVar('DISTRO') == 'openatv' else ''} \
    enigma2-plugin-extensions-serienrecorder \
    enigma2-plugin-extensions-setpicon \
    enigma2-plugin-extensions-shootyourscreen \
    enigma2-plugin-extensions-simpleumount \
    enigma2-plugin-extensions-streaminterface \
    enigma2-plugin-extensions-streamtv \
    enigma2-plugin-extensions-subssupport \
    enigma2-plugin-extensions-systemtools \
    enigma2-plugin-extensions-telekomsport \
    enigma2-plugin-extensions-tmdb \
    enigma2-plugin-extensions-tunerserver \
    enigma2-plugin-extensions-tuxcom \
    enigma2-plugin-extensions-wakeonlan \
    enigma2-plugin-extensions-worldcam \
    enigma2-plugin-extensions-xmodem \
    enigma2-plugin-extensions-xpower \
    enigma2-plugin-extensions-xstreamity \
    enigma2-plugin-extensions-yahooweather \
    enigma2-plugin-extensions-yampmusicplayer \
    enigma2-plugin-extensions-youtube \
    enigma2-plugin-systemplugins-3gmodemmanager \
    enigma2-plugin-systemplugins-abmcustommiximporter \
    enigma2-plugin-systemplugins-aboutboxbranding \
    enigma2-plugin-systemplugins-channelsimporter \
    enigma2-plugin-systemplugins-hrtunerproxy \
    enigma2-plugin-systemplugins-misplslcnscan \
    enigma2-plugin-systemplugins-newvirtualkeyboard \
    enigma2-plugin-systemplugins-radiotimesemulator \
    enigma2-plugin-systemplugins-satipclient \
    enigma2-plugin-systemplugins-satscanlcn \
    enigma2-plugin-systemplugins-serviceapp \
    enigma2-plugin-systemplugins-wirelessaccesspoint \
    enigma2-plugin-systemplugins-xmlupdate \
    eplayer5 \
    exteplayer3 \
    ${@bb.utils.contains("MACHINE_FEATURES", "legacykernel", "", "gdb v4l-utils evtest strace", d)} \
    ${@bb.utils.contains("MACHINE_FEATURES", "omb", "enigma2-plugin-extensions-openmultiboot openmultiboot", "", d)} \
    ${@bb.utils.contains("MACHINE_FEATURES", "webkithbbtv", "enigma2-plugin-extensions-webkithbbtv", "", d)} \
    ${@bb.utils.contains("MACHINE_FEATURES", "hbbtv-browser-webkit", "enigma2-plugin-extensions-hbbtv-webkit", "", d)} \
    ${@bb.utils.contains("MACHINE_FEATURES", "chromiumos", "enigma2-plugin-extensions-chromium", "", d)} \
    ${@bb.utils.contains("MACHINE_FEATURES", "hisichromium", "enigma2-plugin-extensions-chromium2" , "", d)} \
    ${@bb.utils.contains("MACHINE_FEATURES", "vufirmware", "enigma2-plugin-systemplugins-firmwareupgrade enigma2-plugin-systemplugins-fpgaupgrade", "", d)} \
    ${@bb.utils.contains("MACHINE_FEATURES", "gbanimation", "enigma2-plugin-systemplugins-animation-setup", "", d)} \
    ${@bb.utils.contains("MACHINE_FEATURES", "wifi-direct", "wds", "", d)} \
    ${@bb.utils.contains("MACHINE_FEATURES", "vubluetooth", "enigma2-plugin-systemplugins-bluetoothsetup enigma2-plugin-extensions-witaispeechtotext", "", d)} \
    ${@bb.utils.contains("STATIC_FEED", "0", "${STATIC_FEED_BUILD}", "${STATIC_FEED_DEPENDS}", d)} \
    autofs \
    autossh \
    ${@bb.utils.contains("DISTRO_FEATURES", "directfb", "avahi-ui", "", d)} \
    astra-sm \
    binutils \
    btrfs-tools \
    chrpath \
    ctorrent \
    cups \
    curl-impersonate \
    davfs2 \
    cdtextinfo \
    dabstreamer \
    djmount \
    dmxcsa \
    dosfstools \
    dvb-apps \
    dvblast \
    dvbsnoop \
    dvdfs \
    ${@bb.utils.contains_any("MACHINEBUILD", "dreamone dreamtwo", "dreambox-bootmenu", "", d)} \
    edid-decode \
    eti-tools \
    extundelete \
    exfatprogs \
    ${@bb.utils.contains_any("MACHINEBUILD", "gbquad4k gbquad4kpro gbue4k galaxy4k lunix34k", "enigma2-plugin-extensions-forcefbclnbpower", "", d)} \
    f2fs-tools \
    fio \
    fuse-exfat \
    gstplayer2 \
    gptfdisk \
    hddtemp \
    hdparm \
    htop \
    idle3-tools \
    ifuse \
    inadyn-mt \
    iperf3 \
    ipkg-tools \
    joe \
    liba52 \
    lighttpd \
    livestreamersrv \
    streamlinksrv \
    streamlink \
    llmnr-query \
    mc \
    mediamtx \
    mergerfs \
    minidlna \
    minilocale \
    minisatip \
    mpd \
    mtd-utils \
    nano \
    net-snmp \
    nlohmann-json \
    nss \
    ntfs-3g \
    ntp \
    odhcp6c \
    ofgwrite \
    openresolv \
    openssh \
    openvpn \
    easy-rsa \
    7zip \
    packagegroup-base-samba \
    parted \
    patchelf \
    pngquant \
    pcsc-lite \
    pcsc-tools \
    libpcsc-perl \
    procps \
    pyload \
    python3-aiohttp \
    python3-attr \
    python3-attrs \
    python3-aws-iot-device-sdk-python \
    python3-cattrs \
    python3-curl-cffi \
    python3-autobahn \
    python3-bluetool \
    python3-circuits \
    python3-circuits-bricks \
    python3-cfscrape \
    python3-evdev \
    python3-future \
    python3-futures3 \
    python3-fuzzywuzzy \
    python3-ipaddress \
    python3-jinja2 \
    python3-js2py \
    python3-mechanize \
    python3-netifaces \
    python3-pexpect \
    python3-psutil \
    python3-pyasn1-modules \
    python3-pyte \
    python3-qrcode \
    python3-requests \
    python3-requests-cache \
    python3-service-identity \
    python3-tinytag \
    python3-trio \
    python3-tmdbsimple \
    python3-tvdbsimple \
    python3-tmdbv3api \
    python3-transmission-rpc \
    python3-ujson \
    python3-url-normalize \
    python3-singledispatch \
    python3-levenshtein \
    python3-soco \
    python3-tqdm \
    python3-pyexecjs \
    python3-scrapy \
    python3-timeout-decorator \
    quickjs \
    rapidxml \
    rclone \
    rsync \
    rtorrent \
    sabnzbd3 \
    satpi \
    screen \
    smartmontools \
    smbnetfs \
    sshpass \
    sshx \
    streamproxy \
    strongswan \
    tsniv2ni \
    tailscale \
    tcpdump \
    tmux \
    transmission \
    tsanalyze \
    tsduck \
    uhubctl \
    upx \
    ushare \
    vim \
    wakelan \
    ${@"" if bb.utils.vercmp_string_op('${PREFERRED_VERSION_${PREFERRED_PROVIDER_virtual/kernel}}', '3.10', '<') else "wireguard-tools ${WIREGUARD_MODULE}"} \
    wireless-tools \
    zeroconf \
    zerotier \
    "
RDEPENDS:${PN}:remove:openbh = "enigma2-plugin-extensions-openmultiboot openmultiboot enigma2-plugin-extensions-webkithbbtv enigma2-plugin-extensions-hbbtv-webkit"
RDEPENDS:${PN}:remove:openvix = "enigma2-plugin-systemplugins-serviceapp exteplayer3 enigma2-plugin-extensions-openmultiboot openmultiboot enigma2-plugin-extensions-webkithbbtv enigma2-plugin-extensions-hbbtv-webkit"

WIREGUARD_MODULE = "${@bb.utils.contains_any("MACHINE", "gtcombo gtxcombo osmini4k osmio4k osmio4kplus u5pvr", "", "wireguard-module", d)}"
# WeTek GXBB and the generic GXL and Allwinner SD images already provide WireGuard through their
# mainline kernel.
WIREGUARD_MODULE:wetek-gxbb = ""
WIREGUARD_MODULE:amlgx = ""
WIREGUARD_MODULE:allwinnersd = ""
# Amlogic linux-gtx driver stack (SM1, SC2): WireGuard is built into the kernel tree.
WIREGUARD_MODULE:gtmedia-combo = ""

# Normal feed packages, independent of STATIC_FEED; OpenATV rollout is gated above.
RETROGAMING_FEED_PACKAGES = "\
    enigma2-plugin-extensions-retrogaming \
    libretro-2048 \
    libretro-snes9x \
    libretro-snes9x2010 \
    libretro-supafaust \
    libretro-fceumm \
    libretro-nestopia \
    libretro-gambatte \
    libretro-mgba \
    libretro-stella2014 \
    libretro-gearsystem \
    libretro-clownmdemu \
    libretro-genesis-plus-gx \
    libretro-picodrive \
    libretro-beetle-pce-fast \
    libretro-fbneo \
    libretro-mame2003-plus \
    libretro-pcsx-rearmed \
    libretro-dosbox-pure \
    libretro-scummvm \
    libretro-puae \
    libretro-vice-x64 \
    libretro-prboom \
    libretro-mrboom \
    libretro-mupen64plus-next \
    libretro-ppsspp \
    ${@bb.utils.contains_any("MACHINE_FEATURES", "retrogaming-hisi4k retrogaming-highperformance", "libretro-flycast", "", d)} \
    "

RETROGAMING_HIGH_PERFORMANCE_FEED_PACKAGES = "\
    dolphin-standalone \
    libretro-mupen64plus-next-gles3 \
    libretro-virtualjaguar \
    ppsspp-standalone \
    "

STATIC_FEED_BUILD = "\
    ${@bb.utils.contains("MACHINE_FEATURES", "openhbbtv", "enigma2-plugin-extensions-openhbbtvbrowser", "", d)} \
    ${@bb.utils.contains("MACHINE_FEATURES", "qthbbtv", "enigma2-plugin-extensions-hbbtv-qt libxml2-qt", "", d)} \
    ${@bb.utils.contains("MACHINE_FEATURES", "qtstalker", "enigma2-plugin-extensions-stalker-qt libxml2-qt", "", d)} \
    ${@bb.utils.contains_any("MACHINE_FEATURES", "kodi22", "kodi-addons-meta enigma2-plugin-extensions-stbkodilauncher", "", d)} \
    ${@bb.utils.contains("MACHINE_FEATURES", "gb-qthbbtv", "enigma2-plugin-extensions-hbbtv-gb", "", d)} \
    "

STATIC_FEED_DEPENDS = ""

RRECOMMENDS:${PN} = "\
    ${@bb.utils.contains("MACHINE_FEATURES", "operahbbtv", "enigma2-plugin-extensions-hbbtv", "", d)} \
    "

SUMMARY = "Initramfs of the HiSilicon SD kernels: boot menu, starts a slot or a rescue shell with LAN and SSH"
LICENSE = "GPL-2.0-only AND MIT"
LIC_FILES_CHKSUM = "file://${COMMON_LICENSE_DIR}/MIT;md5=0835ade698e0bcf8506ecda2f7b4f302 \
    file://${COMMON_LICENSE_DIR}/GPL-2.0-only;md5=801f80980d171dd6425610833a22dbe6"
COMPATIBLE_MACHINE = "^(abcomtwo|xsariusq8)$"
PACKAGE_ARCH = "${MACHINE_ARCH}"
inherit deploy nopackages
require recipes-kernel/hisi-msp/hisi-msp-modules.inc

# A busybox and dropbear of its own: the packages of the receiver image lack applets the rescue shell needs.
BUSYBOX = "busybox-1.37.0"
DROPBEAR = "dropbear-2026.94"
SRC_URI = "https://busybox.net/downloads/${BUSYBOX}.tar.bz2;name=busybox \
    https://matt.ucc.asn.au/dropbear/releases/${DROPBEAR}.tar.bz2;name=dropbear \
    file://busybox.config \
    file://emmc \
    file://init \
    file://network \
    file://udhcpc.script \
"
SRC_URI[busybox.sha256sum] = "3311dff32e746499f4df0d5df04d7eb396382d7e108bb9250e7b519b837043a4"
SRC_URI[dropbear.sha256sum] = "e098034a843699200c8c977a991fff73159735bf795d5f72ef672c41a6b1ae81"

S = "${UNPACKDIR}"
DEPENDS = "virtual/crypt hisi-bootmenu hisi-libs hisi-msp hisi-dvb"
do_initramfs[depends] += "virtual/kernel:do_deploy virtual/fakeroot-native:do_populate_sysroot cpio-native:do_populate_sysroot xz-native:do_populate_sysroot"

INITRAMFS_LIBS = "ld-linux-armhf.so.3 libc.so.6 libm.so.6 libresolv.so.2 libcrypt.so.1 libcrypt.so.2 \
    libdl.so.2 libpthread.so.0 librt.so.1 libgcc_s.so.1 libhi_common.so libhi_msp.so"

# Drivers of the menu: of the SDK up to the framebuffer without demux, decoders and sound, with the arguments of
# HISI_MSP_LOAD, then remote control and front panel.
MENU_MSP = "hi_media hi_mmz hi_common hi_pdm hi_pq hi_cipher hi_hdmi hi_vou hi_gpio hi_gpio_i2c hi_i2c hi_tde hi_fb"
MENU_DVB = "hisi-ir hisi-stb hisi-panel"

do_configure() {
    cp ${S}/busybox.config ${S}/${BUSYBOX}/.config
    # An option missing in the file takes its default instead of a question.
    yes "" | oe_runmake -C ${S}/${BUSYBOX} ARCH=arm CROSS_COMPILE=${TARGET_PREFIX} CC="${CC}" oldconfig > /dev/null || true
    # Like the receiver images: root without a password, for the rescue shell in the LAN at home.
    cat > ${S}/${DROPBEAR}/localoptions.h <<'EOT'
#define DROPBEAR_CLI_PASSWORD_AUTH 0
#define DROPBEAR_SMALL_CODE 1
#define DROPBEAR_SVR_PAM_AUTH 0
EOT
    cd ${S}/${DROPBEAR}
    ./configure --host=${HOST_SYS} --build=${BUILD_SYS} --disable-zlib --disable-lastlog --disable-utmp \
        --disable-utmpx --disable-wtmp --disable-wtmpx --disable-harden --enable-bundled-libtom
}

do_compile() {
    unset CFLAGS CPPFLAGS CXXFLAGS LDFLAGS
    oe_runmake -C ${S}/${BUSYBOX} ARCH=arm CROSS_COMPILE=${TARGET_PREFIX} CC="${CC}" SKIP_STRIP=y busybox busybox.links
    oe_runmake -C ${S}/${DROPBEAR} PROGRAMS="dropbear dropbearkey scp" MULTI=1 SCPPROGRESS=0
}

# root rights (device nodes, owner) are only emulated in the listed directories
PSEUDO_INCLUDE_PATHS .= ",${WORKDIR}/initramfs"
fakeroot do_initramfs() {
    t=${WORKDIR}/initramfs
    programs="$t/bin/busybox $t/usr/sbin/dropbearmulti $t/usr/sbin/hisi-bootmenu"
    rm -rf $t
    install -d $t/bin $t/sbin $t/usr/bin $t/usr/sbin $t/lib $t/proc $t/sys $t/dev $t/run $t/tmp $t/mnt \
        $t/root $t/etc/dropbear $t/etc/hisi $t/var/log
    install -m 0755 ${S}/${BUSYBOX}/busybox $t/bin/busybox
    while read -r applet; do
        [ -e "$t$applet" ] || ln -s /bin/busybox "$t$applet"
    done < ${S}/${BUSYBOX}/busybox.links
    install -m 0755 ${S}/${DROPBEAR}/dropbearmulti $t/usr/sbin/dropbearmulti
    ln -s dropbearmulti $t/usr/sbin/dropbear
    ln -s ../sbin/dropbearmulti $t/usr/bin/dropbearkey
    ln -s ../sbin/dropbearmulti $t/usr/bin/scp
    for lib in ${INITRAMFS_LIBS}; do
        for dir in ${RECIPE_SYSROOT}${base_libdir} ${RECIPE_SYSROOT}${libdir}; do
            [ ! -e $dir/$lib ] || cp -L $dir/$lib $t/lib/$lib
        done
    done
    install -m 0755 ${RECIPE_SYSROOT}${sbindir}/hisi-bootmenu $t/usr/sbin/hisi-bootmenu
    chmod 0755 $t/lib/*
    ${STRIP} --strip-unneeded $t/lib/* $programs
    # every library the programs need is there
    for need in $(${READELF} -d $programs $t/lib/* | sed -n 's/.*NEEDED.*\[\(.*\)\]/\1/p' | sort -u); do
        [ -e $t/lib/$need ] || bbfatal "initramfs: $need is missing"
    done
    for lib in $t/lib/*; do
        ${READELF} -d $programs $t/lib/* | grep -q "NEEDED.*\[$(basename $lib)\]" || rm $lib
    done

    # the drivers of the menu and in "list" the order with the arguments
    install -d $t/lib/modules/menu
    modules=$(echo ${RECIPE_SYSROOT}${nonarch_base_libdir}/modules/*/hisi)
    for entry in ${HISI_MSP_LOAD}; do
        name=${entry%%:*}
        case " ${MENU_MSP} " in *" $name "*) ;; *) continue ;; esac
        install -m 0644 $modules/$name.ko $t/lib/modules/menu/
        echo "$entry" | sed 's/:/ /' >> $t/lib/modules/menu/list
    done
    install -m 0644 ${DEPLOY_DIR_IMAGE}/rc-core.ko $t/lib/modules/menu/
    echo "rc-core" >> $t/lib/modules/menu/list
    for name in ${MENU_DVB}; do
        install -m 0644 $modules/$name.ko $t/lib/modules/menu/
        echo "$name" >> $t/lib/modules/menu/list
    done
    [ $(wc -l < $t/lib/modules/menu/list) = $(echo ${MENU_MSP} ${MENU_DVB} rc-core | wc -w) ] || bbfatal "initramfs: a driver of the menu is missing"
    ${STRIP} --strip-debug $t/lib/modules/menu/*.ko

    install -m 0755 ${S}/init $t/init
    install -m 0755 ${S}/emmc ${S}/network ${S}/udhcpc.script $t/etc/hisi/
    sed -i -e 's/@MACHINE@/${MACHINE}/g' $t/init $t/etc/hisi/network
    echo "root::0:0:root:/root:/bin/sh" > $t/etc/passwd
    echo "root:x:0:" > $t/etc/group
    echo "/bin/sh" > $t/etc/shells
    echo "hosts: files dns" > $t/etc/nsswitch.conf
    echo "127.0.0.1 localhost ${MACHINE}" > $t/etc/hosts
    chmod 0700 $t/root
    chmod 1777 $t/tmp
    mknod $t/dev/console c 5 1
    mknod $t/dev/null c 1 3
    chown -R 0:0 $t
    (cd $t && find . | LC_ALL=C sort | cpio -o -H newc --quiet) > ${WORKDIR}/initramfs.cpio
    # the kernel can only check CRC32
    xz -9e --check=crc32 -c ${WORKDIR}/initramfs.cpio > ${WORKDIR}/initramfs.cpio.xz
}
addtask initramfs after do_compile before do_deploy

do_install[noexec] = True
do_deploy() {
    install -m 0644 ${WORKDIR}/initramfs.cpio.xz ${DEPLOYDIR}/hisi-initramfs-${MACHINE}.cpio.xz
}
addtask deploy after do_initramfs before do_build

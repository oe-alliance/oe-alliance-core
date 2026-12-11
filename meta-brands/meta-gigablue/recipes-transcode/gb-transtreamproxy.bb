SUMMARY = "streamproxy manages streaming data to a Mobile device using enigma2"
PRIORITY = "required"
LICENSE = "GPL-3.0-only"
LIC_FILES_CHKSUM = "file://COPYING;md5=d32239bcb673463ab874e80d47fae504"

PACKAGE_ARCH = "${MACHINE_ARCH}"
PACKAGE_ARCH:gb7252 = "${MACHINEBUILD}"

inherit gitpkgv
SRCREV = "${AUTOREV}"
PV = "1.1+git"
PKGV = "1.1+git${GITPKGV}"
PR = "r1"

PROVIDES += "virtual/transtreamproxy"
RPROVIDES:${PN} += "virtual-transtreamproxy"
RDEPENDS:${PN} += "virtual-inetd"
RDEPENDS:${PN}:append:gbue4k = " python3-core python3-fcntl python3-misc python3-netclient python3-netserver"

SRC_URI = "git://github.com/oe-mirrors/filestreamproxy.git;protocol=https;branch=transtreamproxy"

inherit autotools

EXTRA_OECONF:gb7252 += " --enable-ext-pid "
CXXFLAGS += "-std=gnu++11"

do_install() {
    install -d ${D}/usr/bin
    install -m 0755 ${B}/src/transtreamproxy ${D}/usr/bin/transtreamproxy
}

do_install:append:gbue4k() {
    # The proxy source can land independently of this recipe.
    if [ -f ${S}/src/gigablue-dvbc-proxy.py ]; then
        install -d ${D}${libexecdir}
        install -m 0755 ${S}/src/gigablue-dvbc-proxy.py ${D}${libexecdir}/gigablue-dvbc-proxy.py
    fi
}

FILES:${PN}:append:gbue4k = " ${libexecdir}/gigablue-dvbc-proxy.py"

pkg_prerm:${PN}() {
#!/bin/sh
grep -vE '^#*\s*8002' $D/etc/inetd.conf > $D/tmp/inetd.tmp
mv $D/tmp/inetd.tmp $D/etc/inetd.conf

if [ -z "$D" -a -f "/etc/init.d/inetd.busybox" ]; then
    /etc/init.d/inetd.busybox restart
fi
}

pkg_preinst:${PN}() {
#!/bin/sh
if [ -z "$D" ]; then
    grep -vE '^#*\s*8002' $D/etc/inetd.conf > $D/tmp/inetd.tmp
    mv $D/tmp/inetd.tmp $D/etc/inetd.conf
fi

if [ -z "$D" -a -f "/etc/init.d/inetd.busybox" ]; then
    /etc/init.d/inetd.busybox restart
fi
}

pkg_postinst:${PN}() {
#!/bin/sh
server='/usr/bin/transtreamproxy\ttranstreamproxy'
if [ -x "$D${libexecdir}/gigablue-dvbc-proxy.py" ]; then
    server='${bindir}/python3\tpython3 ${libexecdir}/gigablue-dvbc-proxy.py --inetd'
fi
if ! grep -qE '^#*\s*8002' $D/etc/inetd.conf; then
    if grep -qE "^#*\s*8003" $D/etc/inetd.conf; then
        sed -i "s#^\(\#*\s*8003\)#8002\t\tstream\ttcp6\tnowait\troot\t$server\n\1#" $D/etc/inetd.conf
    else
        echo -e "8002\t\tstream\ttcp6\tnowait\troot\t$server" >> $D/etc/inetd.conf
    fi
    if [ -z "$D" -a -f "/etc/init.d/inetd.busybox" ]; then
        /etc/init.d/inetd.busybox restart
    fi
fi
}

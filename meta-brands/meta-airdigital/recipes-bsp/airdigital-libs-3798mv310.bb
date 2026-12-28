SRCDATE = "20210324"

require airdigital-libs.inc

SRC_URI[md5sum] = "32a832b936b81a0ab7327a04afca4350"
SRC_URI[sha256sum] = "4540dace298b5b115507d310a6fba72e5abb3b49f487ca73270cf2fbc3367fdf"

REV = "r2"

# the zgemma package has no TrueHD passthrough library, take it from the abcom one
SRC_URI += "https://source.mynonpublic.com/abcom/3798mv200-libs-20220307.zip;name=abcom;subdir=abcom"
SRC_URI[abcom.sha256sum] = "5b0b6c6fb0ea1de1304fcdbd992f597028b62a64239a02e5a83fd9944ea7d7d3"

do_install:append() {
	install -m 0755 ${S}/abcom/hisilicon/libHA.AUDIO.TRUEHDPASSTHROUGH.decode.so ${D}${libdir}/hisilicon
}

COMPATIBLE_MACHINE = "^h11$"

SUMMARY = "Firmware of the Montage M88DM6000 demodulator"
DESCRIPTION = "For DVB-S/S2, DVB-T and DVB-T2 of the built-in tuner of the Amiko A5 Combo, taken \
from the kernel of its old Enigma2 image."
require conf/license/license-close.inc

SRC_URI = "${AMLOGIC_SOURCE_MIRROR}/dvb-demod-m88dm6000-s2.fw;name=s2 \
    ${AMLOGIC_SOURCE_MIRROR}/dvb-demod-m88dm6000-t.fw;name=t \
    ${AMLOGIC_SOURCE_MIRROR}/dvb-demod-m88dm6000-t2.fw;name=t2 \
"
SRC_URI[s2.sha256sum] = "9ac84583d83a4222909cb568236b7786e436f27dc050e60a31df404bb1be19dc"
SRC_URI[t.sha256sum] = "33412629b00085a5280c0ccc4b276721427cd7797a7ea65db49a2d3173400294"
SRC_URI[t2.sha256sum] = "2d69d802ab3ddaa69b812f23de75b1fd0a6167e9b290dffefd771abacdb8e7fc"
S = "${UNPACKDIR}"

inherit allarch

do_configure[noexec] = True
do_compile[noexec] = True

do_install() {
    install -d ${D}${nonarch_base_libdir}/firmware
    install -m 0644 ${S}/dvb-demod-m88dm6000-*.fw ${D}${nonarch_base_libdir}/firmware/
}
FILES:${PN} = "${nonarch_base_libdir}/firmware"

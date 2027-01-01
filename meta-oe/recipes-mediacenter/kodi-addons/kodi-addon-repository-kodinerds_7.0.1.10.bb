SUMMARY = "Kodinerds Kodi add-on repository"
DESCRIPTION = "Repository descriptor for the German Kodinerds community add-on repository, including its Kodi 22 Piers feed."
HOMEPAGE = "https://repo.kodinerds.net/"

require conf/license/license-gplv2.inc

SRC_URI = "https://repo.kodinerds.net/addons/repository.kodinerds/repository.kodinerds-${PV}.zip"
SRC_URI[sha256sum] = "2007a7e649ff22edcfa19e33468a36f69ebe5cf48c74232fca1b90c96303064e"

inherit allarch

S = "${UNPACKDIR}/repository.kodinerds"

do_configure[noexec] = True
do_compile[noexec] = True

do_install() {
    install -d ${D}${datadir}/kodi/addons/repository.kodinerds
    cp -R --no-preserve=ownership ${S}/. ${D}${datadir}/kodi/addons/repository.kodinerds/
}

FILES:${PN} = "${datadir}/kodi/addons/repository.kodinerds"

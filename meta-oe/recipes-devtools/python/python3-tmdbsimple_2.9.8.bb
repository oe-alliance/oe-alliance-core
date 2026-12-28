SUMMARY = "A Python wrapper for The Movie Database API v3"
HOMEPAGE = "https://github.com/celiao/tmdbsimple"
AUTHOR = "Celia Oakley <celia.oakley@alumni.stanford.edu>"
LICENSE = "GPL-3.0-only"
LIC_FILES_CHKSUM = "file://LICENSE;md5=783b7e40cdfb4a1344d15b1f7081af66"

RDEPENDS:${PN} = "python3-requests"

SRC_URI[md5sum] = "62f5ab53fa01c408fd23ee16714f2955"
SRC_URI[sha256sum] = "746904be2d5db535a74ca2ca0f3a4d3db2d7173b5b98161fa772c303a4dca0a0"

inherit pypi python_setuptools_build_meta

include python3-package-split.inc

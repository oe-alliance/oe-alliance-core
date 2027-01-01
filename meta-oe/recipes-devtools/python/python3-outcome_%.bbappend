# Only the tests of outcome use pytest, which pulls Pygments and more into every image.
RDEPENDS:${PN}:remove = "python3-pytest"

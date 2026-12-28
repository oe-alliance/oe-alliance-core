# Remove local plugin files too, so Enigma2 cannot load a partial plugin.
pkg_prerm:${PN}() {
	if [ "$1" = "remove" ] && [ -z "$D" ] && [ -n "${PLUGIN_DIR}" ]; then
		rm -rf "$PKG_ROOT${PLUGIN_DIR}"
	fi
}

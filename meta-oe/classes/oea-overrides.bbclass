# Global :append and :remove settings.
#
# bitbake passes only plain variable values from a layer.conf into the global
# configuration. It drops :remove without a warning, and turns :append into a
# value that the next assignment overwrites.

# Revert OE-core insane.bbclass change, where these warnings became errors
ERROR_QA:remove = "already-stripped buildpaths installed-vs-shipped ldflags compile-host-path \
                    install-host-path pn-overrides unknown-configure-option \
                    useless-rpaths rpaths staticdev empty-dirs patch-fuzz patch-status"
WARN_QA:append = " already-stripped installed-vs-shipped ldflags compile-host-path \
                    install-host-path pn-overrides unknown-configure-option \
                    useless-rpaths rpaths staticdev patch-fuzz"

WARN_QA:remove = "buildpaths patch-status"

# Needed because some generated sysroot staging tasks expect rm in recipe-sysroot-native.
DEPENDS:append:class-target = " coreutils-native"

EXTRA_OECONF:append:pn-cogl-1.0 = " --disable-introspection"

# zram for e2egl, see E2EGL_ZRAM_SUPPORTED in the layer.conf
MACHINE_ESSENTIAL_EXTRA_RDEPENDS:append = " ${E2EGL_ZRAM_PACKAGES}"

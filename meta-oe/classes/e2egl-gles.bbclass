# EGL/GLES headers and pkg-config files for enigma2's GLES renderer (e2egl), which the
# vendor GPU driver recipes do not ship: without egl.pc/glesv2.pc and the headers,
# enigma2's PKG_CHECK_MODULES([egl]/[glesv2]) fails. Inherited by those driver recipes.
#
# Only active for the distros in E2EGL_GLES_DISTROS. For any other distro, inheriting
# this class changes nothing.
#
# E2EGL_GLES_TYPE     "mali": Mali Utgard fbdev (EGL 1.4, GLES 2.0)
#                     "v3d":  Broadcom V3D (versions from the driver's PV)
# E2EGL_GLES_HEADERS  "":              the recipe already stages the headers
#                     "hisi3798mv200": EGL, GLES, GLES2 and KHR headers from the HiSilicon
#                                      SDK drop shipped for the same Hi3798MV200/Mali-450
#                                      libmali. Its EGL/eglplatform.h defines
#                                      EGLNativeWindowType as fbdev_window*. No GLES3:
#                                      libMali is GLES 2.0 only, and enigma2's configure
#                                      turns on HAVE_GLES3 whenever GLES3/gl3.h exists.
#                     "nexus":         Broadcom Nexus/EGL/GLES headers from GigaBlue's
#                                      gb-nexus-headers.zip (also used by
#                                      gb-v3ddriver-headers.bb). Its NXPL window-info
#                                      struct was checked against airdigital-v3ddriver's
#                                      libnxpl.so.
# When headers are fetched, mesa is removed from DEPENDS: it never provides the
# matching headers.

E2EGL_GLES_DISTROS ?= "openvix openbh"
E2EGL_GLES_TYPE ?= "mali"
E2EGL_GLES_HEADERS ?= ""

OVERRIDES .= "${@':e2egl-gles' if d.getVar('DISTRO') in (d.getVar('E2EGL_GLES_DISTROS') or '').split() else ''}"

E2EGL_GLES_URI[hisi3798mv200] = "https://source.mynonpublic.com/dags/hisi3798mv200-opengl-20200915.tar.gz;name=headers"
E2EGL_GLES_URI[nexus] = "https://source.mynonpublic.com/gigablue/v3ddriver/gb-nexus-headers.zip;name=headers"
E2EGL_GLES_SHA256[hisi3798mv200] = "95f4ecd9c90f07075dd24493baa4a440d6140007d33e9238fc37de111ae2c574"
E2EGL_GLES_SHA256[nexus] = "4cfda443d72ec56965f989b9306c0af6f85cbac55fc6a70b0d081ea605c192aa"

SRC_URI:append:e2egl-gles = "${@' ' + d.getVarFlag('E2EGL_GLES_URI', d.getVar('E2EGL_GLES_HEADERS')) if d.getVar('E2EGL_GLES_HEADERS') else ''}"
SRC_URI[headers.sha256sum] = "${@d.getVarFlag('E2EGL_GLES_SHA256', d.getVar('E2EGL_GLES_HEADERS')) if d.getVar('E2EGL_GLES_HEADERS') else ''}"
DEPENDS:remove:e2egl-gles = "${@'mesa' if d.getVar('E2EGL_GLES_HEADERS') else ''}"

do_install:append:e2egl-gles() {
	case "${E2EGL_GLES_HEADERS}" in
	hisi3798mv200)
		for d in EGL GLES GLES2 KHR; do
			install -d ${D}${includedir}/$d
			install -m 0644 ${UNPACKDIR}/usr/include/$d/*.h ${D}${includedir}/$d/
		done
		;;
	nexus)
		install -d ${D}${includedir}
		install -m 0644 ${UNPACKDIR}/*.h ${D}${includedir}/
		for d in EGL GLES GLES2 GLES3 KHR; do
			install -d ${D}${includedir}/$d
			install -m 0644 ${UNPACKDIR}/$d/*.h ${D}${includedir}/$d/
		done
		;;
	esac

	if [ "${E2EGL_GLES_TYPE}" = "v3d" ]; then
		name="Broadcom V3D"
		eglname="$name EGL"
		eglversion="${PV}"
		glesversion="${PV}"
	else
		name="Mali Utgard"
		eglname="$name fbdev EGL"
		eglversion="1.4"
		glesversion="2.0"
	fi

	install -d ${D}${libdir}/pkgconfig
	cat > ${D}${libdir}/pkgconfig/egl.pc <<END
prefix=${prefix}
exec_prefix=${exec_prefix}
libdir=${libdir}
includedir=${includedir}

Name: EGL
Description: $eglname
Version: $eglversion
Libs: -L${libdir} -lEGL
Cflags: -I${includedir}
END

	cat > ${D}${libdir}/pkgconfig/glesv2.pc <<END
prefix=${prefix}
exec_prefix=${exec_prefix}
libdir=${libdir}
includedir=${includedir}

Name: GLESv2
Description: $name GLESv2
Version: $glesversion
Libs: -L${libdir} -lGLESv2
Cflags: -I${includedir}
END
}

FILES:${PN}-dev:append:e2egl-gles = " ${libdir}/pkgconfig/egl.pc ${libdir}/pkgconfig/glesv2.pc"

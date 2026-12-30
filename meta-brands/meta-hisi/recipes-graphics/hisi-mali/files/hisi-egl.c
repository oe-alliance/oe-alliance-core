// SPDX-License-Identifier: MIT
/*
 * libEGL.so.1 in front of libMali.so.
 *
 * Programs for the framebuffer use the native window 0 for the whole screen. The library of ARM
 * compares the native window of a new window surface with those of all other surfaces of the
 * display. A pbuffer has 0 there too, so that eglCreateWindowSurface() ends with EGL_BAD_ALLOC
 * as soon as there is a pbuffer, as in Chromium. Give the library a window with an address.
 */
#define _GNU_SOURCE
#include <EGL/egl.h>
#include <dlfcn.h>
#include <fcntl.h>
#include <linux/fb.h>
#include <sys/ioctl.h>
#include <unistd.h>

typedef EGLSurface (*create_window_t)(EGLDisplay, EGLConfig, EGLNativeWindowType, const EGLint *);

__attribute__((visibility("default")))
EGLSurface eglCreateWindowSurface(EGLDisplay dpy, EGLConfig config, EGLNativeWindowType win,
				  const EGLint *attribs)
{
	static struct fbdev_window screen;
	static create_window_t create;

	if (!create)
		create = (create_window_t)dlsym(RTLD_NEXT, "eglCreateWindowSurface");
	if (!create)
		return EGL_NO_SURFACE;

	if (!win) {
		struct fb_var_screeninfo var;
		int fd = open("/dev/fb0", O_RDWR | O_CLOEXEC);

		if (fd >= 0) {
			if (!ioctl(fd, FBIOGET_VSCREENINFO, &var)) {
				screen.width = var.xres;
				screen.height = var.yres;
				win = (EGLNativeWindowType)&screen;
			}
			close(fd);
		}
	}
	return create(dpy, config, win, attribs);
}

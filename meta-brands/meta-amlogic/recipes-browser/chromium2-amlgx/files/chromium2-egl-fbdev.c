// SPDX-License-Identifier: MIT
/*
 * chromium2-egl-fbdev - Mali fbdev style EGL windows on top of Mesa
 *
 * The Chromium2 build for Amlogic receivers (ozone platform "egl") expects
 * the EGL of the Mali fbdev driver: eglGetDisplay(EGL_DEFAULT_DISPLAY) and a
 * window surface on a struct fbdev_window that the driver shows in
 * /dev/fb0. On the WeTek Play2 the GPU runs on Lima and Mesa, which has no
 * fbdev platform. This library sits in front of Mesa's libEGL.so.1 (it is
 * found first through Chromium's library path) and passes everything on,
 * except:
 *
 * - displays are those of the Mesa surfaceless platform on the Lima render
 *   node,
 * - a window surface is a pbuffer of the window's size, configs that offer
 *   pbuffers also claim windows,
 * - eglSwapBuffers on such a surface puts the picture on the hidden page of
 *   /dev/fb0 and pans to it.
 *
 * The picture goes to fb0 without the CPU where meson-e2osd hands out its
 * scanout buffer as a dma-buf (FBIO_E2OSD_GET_DMABUF): both OSD pages
 * become render targets of a context of our own, which copies the pbuffer
 * into the hidden page, upside down as fb0 runs top down. Elsewhere it is
 * read back with glReadPixels and copied; Lima then has to keep its render
 * targets linear (LIMA_DEBUG=notiling), tiled ones read back four times as
 * slow.
 *
 * CHROMIUM2_EGL_DEBUG=1 logs to stderr, CHROMIUM2_EGL_READBACK=1 forces the
 * copy through the CPU.
 */

#define _GNU_SOURCE
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/fb.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <time.h>
#include <unistd.h>

#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GLES2/gl2.h>
#include <GLES2/gl2ext.h>

#ifndef REAL_EGL
#define REAL_EGL "/usr/lib/libEGL.so.1"
#endif
#define FB_DEV "/dev/fb0"
#define MAX_WINDOWS 8
#define PAGES 2

/* meson-e2osd: the scanout buffer as a dma-buf */
struct fb_e2osd_dmabuf {
	int32_t fd;
	uint32_t format;
	uint32_t width;
	uint32_t height;
	uint32_t pitch;
	uint32_t reserved[3];
};

#define FBIO_E2OSD_GET_DMABUF	_IOR('F', 0x50, struct fb_e2osd_dmabuf)

#ifndef EGL_PLATFORM_SURFACELESS_MESA
#define EGL_PLATFORM_SURFACELESS_MESA 0x31DD
#endif

/* EGLNativeWindowType of the Mali fbdev driver */
struct fbdev_window {
	unsigned short width;
	unsigned short height;
};

struct window {
	EGLSurface surface;
	EGLDisplay dpy;
	EGLConfig config;
	int width, height;
};

/* zero copy: the OSD pages as render targets */
static struct {
	int state;		/* 0 not tried, 1 ready, -1 off */
	struct fb_e2osd_dmabuf buf;
	EGLDisplay dpy;
	EGLContext ctx;
	unsigned int xres, yres;	/* of the pages below */
	EGLImageKHR image[PAGES];
	GLuint tex[PAGES], fbo[PAGES];
	GLuint src, prog;
	int src_w, src_h;
} zc = { .buf.fd = -1 };

static void *real;
static int debug;
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static struct window windows[MAX_WINDOWS];

static int fb_fd = -1;
static uint8_t *fb_mem;
static size_t fb_len;
static uint8_t *pixels;
static size_t pixels_len;
static int read_bgra = -1;
static unsigned long frames;
static double read_ms_sum;

static void dbg(const char *fmt, ...)
{
	va_list ap;

	if (!debug)
		return;
	va_start(ap, fmt);
	fputs("[chromium2-egl] ", stderr);
	vfprintf(stderr, fmt, ap);
	fputc('\n', stderr);
	va_end(ap);
}

static void *sym(const char *name)
{
	void *p;

	if (!real) {
		const char *d = getenv("CHROMIUM2_EGL_DEBUG");

		debug = d && *d && *d != '0';
		real = dlopen(REAL_EGL, RTLD_NOW | RTLD_LOCAL);
		if (!real) {
			fprintf(stderr, "[chromium2-egl] %s: %s\n", REAL_EGL,
				dlerror());
			abort();
		}
	}
	p = dlsym(real, name);
	if (!p)
		dbg("no %s in %s", name, REAL_EGL);
	return p;
}

#define REAL(ret, name, ...)						\
	static ret (*fn)(__VA_ARGS__);					\
	if (!fn)							\
		fn = (ret (*)(__VA_ARGS__))sym(#name)

static void *gl(const char *name)
{
	static __eglMustCastToProperFunctionPointerType (*gpa)(const char *);

	if (!gpa)
		gpa = (__eglMustCastToProperFunctionPointerType (*)(const char *))
			sym("eglGetProcAddress");
	return (void *)gpa(name);
}

static struct window *find_window(EGLSurface s)
{
	int i;

	for (i = 0; i < MAX_WINDOWS; i++)
		if (windows[i].surface && windows[i].surface == s)
			return &windows[i];
	return NULL;
}

/* ------------------------------------------------------------------ */
/* displays */

static int fb_open(void);

/* before Mesa sets up Lima: zero copy, or linear render targets */
static void probe_zero_copy(void)
{
	static int done;
	const char *rb;

	if (done)
		return;
	done = 1;
	sym("eglGetProcAddress");	/* sets debug */
	rb = getenv("CHROMIUM2_EGL_READBACK");
	if (!(rb && *rb && *rb != '0') && fb_open() == 0 &&
	    ioctl(fb_fd, FBIO_E2OSD_GET_DMABUF, &zc.buf) == 0) {
		dbg("fb0 dma-buf: %ux%u pitch %u format %.4s",
		    zc.buf.width, zc.buf.height, zc.buf.pitch,
		    (const char *)&zc.buf.format);
		return;
	}
	zc.buf.fd = -1;
	zc.state = -1;
	setenv("LIMA_DEBUG", "notiling", 0);
	dbg("no fb0 dma-buf, reading back");
}

static EGLDisplay surfaceless_display(void)
{
	REAL(EGLDisplay, eglGetPlatformDisplay, EGLenum, void *,
	     const EGLAttrib *);
	EGLDisplay d;

	probe_zero_copy();
	d = fn(EGL_PLATFORM_SURFACELESS_MESA, EGL_DEFAULT_DISPLAY, NULL);

	dbg("surfaceless display %p", d);
	return d;
}

EGLDisplay eglGetDisplay(EGLNativeDisplayType display_id)
{
	if (display_id == EGL_DEFAULT_DISPLAY)
		return surfaceless_display();
	{
		REAL(EGLDisplay, eglGetDisplay, EGLNativeDisplayType);
		return fn(display_id);
	}
}

EGLDisplay eglGetPlatformDisplay(EGLenum platform, void *native,
				 const EGLAttrib *attrib_list)
{
	dbg("eglGetPlatformDisplay 0x%x %p", platform, native);
	if (platform != EGL_PLATFORM_SURFACELESS_MESA &&
	    native == EGL_DEFAULT_DISPLAY)
		return surfaceless_display();
	{
		REAL(EGLDisplay, eglGetPlatformDisplay, EGLenum, void *,
		     const EGLAttrib *);
		return fn(platform, native, attrib_list);
	}
}

static EGLDisplay get_platform_display_ext(EGLenum platform, void *native,
					   const EGLint *attrib_list)
{
	dbg("eglGetPlatformDisplayEXT 0x%x %p", platform, native);
	if (platform != EGL_PLATFORM_SURFACELESS_MESA &&
	    native == EGL_DEFAULT_DISPLAY)
		return surfaceless_display();
	{
		REAL(EGLDisplay, eglGetPlatformDisplayEXT, EGLenum, void *,
		     const EGLint *);
		return fn(platform, native, attrib_list);
	}
}

/* ------------------------------------------------------------------ */
/* configs: windows are pbuffers */

EGLBoolean eglChooseConfig(EGLDisplay dpy, const EGLint *attrib_list,
			   EGLConfig *configs, EGLint config_size,
			   EGLint *num_config)
{
	REAL(EGLBoolean, eglChooseConfig, EGLDisplay, const EGLint *,
	     EGLConfig *, EGLint, EGLint *);
	EGLint attrs[128];
	int i = 0;

	if (attrib_list) {
		for (; attrib_list[i] != EGL_NONE && i < 126; i += 2) {
			attrs[i] = attrib_list[i];
			attrs[i + 1] = attrib_list[i + 1];
			if (attrs[i] == EGL_SURFACE_TYPE &&
			    attrs[i + 1] != EGL_DONT_CARE &&
			    attrs[i + 1] & EGL_WINDOW_BIT) {
				attrs[i + 1] &= ~EGL_WINDOW_BIT;
				attrs[i + 1] |= EGL_PBUFFER_BIT;
			}
		}
	}
	attrs[i] = EGL_NONE;
	return fn(dpy, attrs, configs, config_size, num_config);
}

EGLBoolean eglGetConfigAttrib(EGLDisplay dpy, EGLConfig config,
			      EGLint attribute, EGLint *value)
{
	REAL(EGLBoolean, eglGetConfigAttrib, EGLDisplay, EGLConfig, EGLint,
	     EGLint *);
	EGLBoolean ret = fn(dpy, config, attribute, value);

	if (ret && attribute == EGL_SURFACE_TYPE && *value & EGL_PBUFFER_BIT)
		*value |= EGL_WINDOW_BIT;
	return ret;
}

/* ------------------------------------------------------------------ */
/* window surfaces */

static int fb_open(void)
{
	struct fb_fix_screeninfo fix;

	if (fb_fd >= 0)
		return 0;
	fb_fd = open(FB_DEV, O_RDWR | O_CLOEXEC);
	if (fb_fd < 0) {
		fprintf(stderr, "[chromium2-egl] %s: %s\n", FB_DEV,
			strerror(errno));
		return -1;
	}
	if (ioctl(fb_fd, FBIOGET_FSCREENINFO, &fix) < 0)
		goto fail;
	fb_len = fix.smem_len;
	fb_mem = mmap(NULL, fb_len, PROT_READ | PROT_WRITE, MAP_SHARED, fb_fd,
		      0);
	if (fb_mem == MAP_FAILED) {
		fb_mem = NULL;
		goto fail;
	}
	return 0;
fail:
	fprintf(stderr, "[chromium2-egl] %s: %s\n", FB_DEV, strerror(errno));
	close(fb_fd);
	fb_fd = -1;
	return -1;
}

static void fb_size(int *w, int *h)
{
	struct fb_var_screeninfo var;

	*w = 1280;
	*h = 720;
	if (fb_open() == 0 && ioctl(fb_fd, FBIOGET_VSCREENINFO, &var) == 0) {
		*w = var.xres;
		*h = var.yres;
	}
}

static EGLSurface create_window(EGLDisplay dpy, EGLConfig config,
				void *native, const EGLint *attrib_list)
{
	REAL(EGLSurface, eglCreatePbufferSurface, EGLDisplay, EGLConfig,
	     const EGLint *);
	const struct fbdev_window *nw = native;
	EGLint attrs[16];
	EGLSurface s;
	int w, h, i, n = 0;

	(void)attrib_list;
	if (nw && (uintptr_t)nw > 4096 && nw->width && nw->height) {
		w = nw->width;
		h = nw->height;
	} else {
		fb_size(&w, &h);
	}
	attrs[n++] = EGL_WIDTH;
	attrs[n++] = w;
	attrs[n++] = EGL_HEIGHT;
	attrs[n++] = h;
	attrs[n++] = EGL_NONE;

	s = fn(dpy, config, attrs);
	dbg("window %p %dx%d -> pbuffer %p", native, w, h, s);
	if (s == EGL_NO_SURFACE)
		return s;

	pthread_mutex_lock(&lock);
	for (i = 0; i < MAX_WINDOWS; i++) {
		if (!windows[i].surface) {
			windows[i].surface = s;
			windows[i].dpy = dpy;
			windows[i].config = config;
			windows[i].width = w;
			windows[i].height = h;
			break;
		}
	}
	pthread_mutex_unlock(&lock);
	if (i == MAX_WINDOWS)
		fprintf(stderr, "[chromium2-egl] too many windows\n");
	return s;
}

EGLSurface eglCreateWindowSurface(EGLDisplay dpy, EGLConfig config,
				  EGLNativeWindowType win,
				  const EGLint *attrib_list)
{
	return create_window(dpy, config, (void *)win, attrib_list);
}

EGLSurface eglCreatePlatformWindowSurface(EGLDisplay dpy, EGLConfig config,
					  void *native_window,
					  const EGLAttrib *attrib_list)
{
	(void)attrib_list;
	return create_window(dpy, config, native_window, NULL);
}

static EGLSurface create_platform_window_ext(EGLDisplay dpy, EGLConfig config,
					     void *native_window,
					     const EGLint *attrib_list)
{
	return create_window(dpy, config, native_window, attrib_list);
}

EGLBoolean eglDestroySurface(EGLDisplay dpy, EGLSurface surface)
{
	REAL(EGLBoolean, eglDestroySurface, EGLDisplay, EGLSurface);
	struct window *w;

	pthread_mutex_lock(&lock);
	w = find_window(surface);
	if (w)
		w->surface = NULL;
	pthread_mutex_unlock(&lock);
	return fn(dpy, surface);
}

/* the current GL picture of a window to the hidden page of fb0 */
static void show_window(const struct window *w)
{
	static void (*read_pixels)(GLint, GLint, GLsizei, GLsizei, GLenum,
				   GLenum, void *);
	static void (*get_integerv)(GLenum, GLint *);
	static void (*bind_framebuffer)(GLenum, GLuint);
	static void (*pixel_storei)(GLenum, GLint);
	static const GLubyte *(*get_string)(GLenum);
	static GLenum (*get_error)(void);
	struct fb_var_screeninfo var;
	struct timespec t0, t1;
	GLint fbo = 0, align = 4;
	size_t need = (size_t)w->width * w->height * 4;
	uint8_t *dst;
	int page, cw, ch, x, y;
	uint32_t pitch;

	if (!read_pixels) {
		read_pixels = gl("glReadPixels");
		get_integerv = gl("glGetIntegerv");
		bind_framebuffer = gl("glBindFramebuffer");
		pixel_storei = gl("glPixelStorei");
		get_string = gl("glGetString");
		get_error = gl("glGetError");
		if (!read_pixels || !get_integerv || !bind_framebuffer ||
		    !pixel_storei || !get_string || !get_error)
			return;
	}
	if (read_bgra < 0) {
		const char *ext = (const char *)get_string(GL_EXTENSIONS);

		read_bgra = ext && strstr(ext, "GL_EXT_read_format_bgra");
		dbg("GL %s, BGRA readback %d",
		    (const char *)get_string(GL_RENDERER), read_bgra);
	}
	if (fb_open() < 0 || ioctl(fb_fd, FBIOGET_VSCREENINFO, &var) < 0)
		return;
	if (pixels_len < need) {
		free(pixels);
		pixels = malloc(need);
		pixels_len = pixels ? need : 0;
		if (!pixels)
			return;
	}

	clock_gettime(CLOCK_MONOTONIC, &t0);
	get_integerv(GL_FRAMEBUFFER_BINDING, &fbo);
	get_integerv(GL_PACK_ALIGNMENT, &align);
	if (fbo)
		bind_framebuffer(GL_FRAMEBUFFER, 0);
	if (align != 4)
		pixel_storei(GL_PACK_ALIGNMENT, 4);
	read_pixels(0, 0, w->width, w->height,
		    read_bgra ? GL_BGRA_EXT : GL_RGBA, GL_UNSIGNED_BYTE, pixels);
	if (align != 4)
		pixel_storei(GL_PACK_ALIGNMENT, align);
	if (fbo)
		bind_framebuffer(GL_FRAMEBUFFER, fbo);
	while (get_error() != GL_NO_ERROR)
		;
	clock_gettime(CLOCK_MONOTONIC, &t1);

	/* two pages: draw into the one not on screen */
	pitch = var.xres_virtual * 4;
	{
		struct fb_fix_screeninfo fix;

		if (ioctl(fb_fd, FBIOGET_FSCREENINFO, &fix) == 0)
			pitch = fix.line_length;
	}
	page = 0;
	if (var.yres_virtual >= 2 * var.yres && var.yoffset < var.yres)
		page = 1;
	if ((size_t)(page + 1) * var.yres * pitch > fb_len)
		page = 0;
	dst = fb_mem + (size_t)page * var.yres * pitch;
	cw = w->width < (int)var.xres ? w->width : (int)var.xres;
	ch = w->height < (int)var.yres ? w->height : (int)var.yres;

	/* GL rows run bottom up */
	for (y = 0; y < ch; y++) {
		const uint8_t *src = pixels +
				     (size_t)(w->height - 1 - y) * w->width * 4;
		uint8_t *d = dst + (size_t)y * pitch;

		if (read_bgra) {
			memcpy(d, src, (size_t)cw * 4);
		} else {
			const uint32_t *s32 = (const uint32_t *)src;
			uint32_t *d32 = (uint32_t *)d;

			for (x = 0; x < cw; x++) {
				uint32_t p = s32[x];

				d32[x] = (p & 0xff00ff00) |
					 (p & 0xff) << 16 | (p >> 16 & 0xff);
			}
		}
	}

	var.yoffset = page * var.yres;
	var.xoffset = 0;
	if (ioctl(fb_fd, FBIOPAN_DISPLAY, &var) < 0)
		dbg("pan: %s", strerror(errno));

	if (debug) {
		read_ms_sum += (t1.tv_sec - t0.tv_sec) * 1e3 +
			       (t1.tv_nsec - t0.tv_nsec) / 1e6;
		if (++frames % 100 == 0) {
			dbg("%lu frames, readback %.1f ms", frames,
			    read_ms_sum / 100);
			read_ms_sum = 0;
		}
	}
}

/* ------------------------------------------------------------------ */
/* zero copy */

static const char zc_vs[] =
	"attribute vec2 pos;\n"
	"varying vec2 uv;\n"
	"void main() {\n"
	"	/* fb0 runs top down: its first line takes the top of the picture */\n"
	"	uv = vec2(pos.x * 0.5 + 0.5, 0.5 - pos.y * 0.5);\n"
	"	gl_Position = vec4(pos, 0.0, 1.0);\n"
	"}\n";
static const char zc_fs[] =
	"precision mediump float;\n"
	"varying vec2 uv;\n"
	"uniform sampler2D tex;\n"
	"void main() { gl_FragColor = texture2D(tex, uv); }\n";

static GLuint zc_shader(GLenum type, const char *src)
{
	GLuint sh = glCreateShader(type);
	GLint ok = 0;

	glShaderSource(sh, 1, &src, NULL);
	glCompileShader(sh);
	glGetShaderiv(sh, GL_COMPILE_STATUS, &ok);
	if (!ok) {
		char log[256] = "";

		glGetShaderInfoLog(sh, sizeof(log), NULL, log);
		fprintf(stderr, "[chromium2-egl] shader: %s\n", log);
		glDeleteShader(sh);
		return 0;
	}
	return sh;
}

static void zc_drop_pages(void)
{
	static PFNEGLDESTROYIMAGEKHRPROC destroy_image;
	int i;

	if (!destroy_image)
		destroy_image = (PFNEGLDESTROYIMAGEKHRPROC)gl("eglDestroyImageKHR");
	for (i = 0; i < PAGES; i++) {
		if (zc.fbo[i])
			glDeleteFramebuffers(1, &zc.fbo[i]);
		if (zc.tex[i])
			glDeleteTextures(1, &zc.tex[i]);
		if (zc.image[i] && destroy_image)
			destroy_image(zc.dpy, zc.image[i]);
		zc.fbo[i] = zc.tex[i] = 0;
		zc.image[i] = NULL;
	}
	zc.xres = zc.yres = 0;
}

/* our context current: render targets on the pages of an xres x yres OSD */
static int zc_pages(unsigned int xres, unsigned int yres)
{
	static PFNEGLCREATEIMAGEKHRPROC create_image;
	static PFNGLEGLIMAGETARGETTEXTURE2DOESPROC target_texture;
	int i;

	if (zc.xres == xres && zc.yres == yres)
		return 0;
	zc_drop_pages();
	if (!create_image) {
		create_image = (PFNEGLCREATEIMAGEKHRPROC)gl("eglCreateImageKHR");
		target_texture = (PFNGLEGLIMAGETARGETTEXTURE2DOESPROC)
			gl("glEGLImageTargetTexture2DOES");
		if (!create_image || !target_texture)
			return -1;
	}
	if (xres > zc.buf.width || (size_t)yres * PAGES > zc.buf.height)
		return -1;
	for (i = 0; i < PAGES; i++) {
		EGLint attrs[] = {
			EGL_WIDTH, (EGLint)xres,
			EGL_HEIGHT, (EGLint)yres,
			EGL_LINUX_DRM_FOURCC_EXT, (EGLint)zc.buf.format,
			EGL_DMA_BUF_PLANE0_FD_EXT, zc.buf.fd,
			EGL_DMA_BUF_PLANE0_OFFSET_EXT,
				(EGLint)((size_t)i * yres * zc.buf.pitch),
			EGL_DMA_BUF_PLANE0_PITCH_EXT, (EGLint)zc.buf.pitch,
			EGL_NONE
		};
		GLenum st;

		zc.image[i] = create_image(zc.dpy, EGL_NO_CONTEXT,
					   EGL_LINUX_DMA_BUF_EXT, NULL, attrs);
		if (zc.image[i] == EGL_NO_IMAGE_KHR) {
			zc.image[i] = NULL;
			dbg("page %d: no EGL image (0x%x)", i,
			    ((EGLint (*)(void))sym("eglGetError"))());
			goto fail;
		}
		glGenTextures(1, &zc.tex[i]);
		glBindTexture(GL_TEXTURE_2D, zc.tex[i]);
		target_texture(GL_TEXTURE_2D, zc.image[i]);
		glGenFramebuffers(1, &zc.fbo[i]);
		glBindFramebuffer(GL_FRAMEBUFFER, zc.fbo[i]);
		glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0,
				       GL_TEXTURE_2D, zc.tex[i], 0);
		st = glCheckFramebufferStatus(GL_FRAMEBUFFER);
		if (st != GL_FRAMEBUFFER_COMPLETE) {
			dbg("page %d: framebuffer 0x%x", i, st);
			goto fail;
		}
	}
	zc.xres = xres;
	zc.yres = yres;
	dbg("OSD pages %ux%u as render targets", xres, yres);
	return 0;
fail:
	zc_drop_pages();
	return -1;
}

/* our context current, first use */
static int zc_setup(void)
{
	GLuint vs, fs;
	GLint ok = 0;

	vs = zc_shader(GL_VERTEX_SHADER, zc_vs);
	fs = zc_shader(GL_FRAGMENT_SHADER, zc_fs);
	if (!vs || !fs)
		return -1;
	zc.prog = glCreateProgram();
	glAttachShader(zc.prog, vs);
	glAttachShader(zc.prog, fs);
	glBindAttribLocation(zc.prog, 0, "pos");
	glLinkProgram(zc.prog);
	glDeleteShader(vs);
	glDeleteShader(fs);
	glGetProgramiv(zc.prog, GL_LINK_STATUS, &ok);
	if (!ok)
		return -1;
	glUseProgram(zc.prog);
	glUniform1i(glGetUniformLocation(zc.prog, "tex"), 0);

	glGenTextures(1, &zc.src);
	glBindTexture(GL_TEXTURE_2D, zc.src);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
	glDisable(GL_BLEND);
	glDisable(GL_DITHER);
	return 0;
}

/* the picture of a window to the hidden page through the GPU; 0 if shown */
static int zc_show(const struct window *w)
{
	REAL(EGLBoolean, eglMakeCurrent, EGLDisplay, EGLSurface, EGLSurface,
	     EGLContext);
	static const GLfloat quad[] = { -1, -1, 1, -1, -1, 1, 1, 1 };
	EGLContext (*cur_ctx)(void) = (EGLContext (*)(void))
		sym("eglGetCurrentContext");
	EGLSurface (*cur_surf)(EGLint) = (EGLSurface (*)(EGLint))
		sym("eglGetCurrentSurface");
	EGLDisplay (*cur_dpy)(void) = (EGLDisplay (*)(void))
		sym("eglGetCurrentDisplay");
	EGLContext saved_ctx = cur_ctx();
	EGLSurface saved_draw = cur_surf(EGL_DRAW);
	EGLSurface saved_read = cur_surf(EGL_READ);
	EGLDisplay saved_dpy = cur_dpy();
	struct fb_var_screeninfo var;
	struct timespec t0, t1;
	int page, ret = -1;

	if (zc.state < 0 || ioctl(fb_fd, FBIOGET_VSCREENINFO, &var) < 0)
		return -1;
	clock_gettime(CLOCK_MONOTONIC, &t0);

	if (!zc.ctx) {
		static const EGLint ctx_attrs[] = {
			EGL_CONTEXT_CLIENT_VERSION, 2, EGL_NONE
		};
		REAL(EGLContext, eglCreateContext, EGLDisplay, EGLConfig,
		     EGLContext, const EGLint *);

		zc.dpy = w->dpy;
		zc.ctx = fn(w->dpy, w->config, EGL_NO_CONTEXT, ctx_attrs);
		if (zc.ctx == EGL_NO_CONTEXT) {
			dbg("no context of our own");
			zc.state = -1;
			return -1;
		}
	}
	if (!fn(w->dpy, w->surface, w->surface, zc.ctx)) {
		dbg("make current failed");
		goto off;
	}
	if (!zc.state) {
		if (zc_setup() < 0) {
			dbg("setup failed");
			goto off;
		}
		zc.state = 1;
	}
	if (zc_pages(var.xres, var.yres) < 0)
		goto off;

	/* the pbuffer into a texture of its own */
	glBindTexture(GL_TEXTURE_2D, zc.src);
	if (zc.src_w != w->width || zc.src_h != w->height) {
		glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, w->width, w->height, 0,
			     GL_RGBA, GL_UNSIGNED_BYTE, NULL);
		zc.src_w = w->width;
		zc.src_h = w->height;
	}
	glBindFramebuffer(GL_FRAMEBUFFER, 0);
	glCopyTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 0, 0, w->width, w->height);

	/* and from there, scaled to the OSD if need be, into the hidden page */
	page = var.yres_virtual >= 2 * var.yres && var.yoffset < var.yres;
	glBindFramebuffer(GL_FRAMEBUFFER, zc.fbo[page]);
	glViewport(0, 0, var.xres, var.yres);
	glUseProgram(zc.prog);
	glBindBuffer(GL_ARRAY_BUFFER, 0);
	glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, quad);
	glEnableVertexAttribArray(0);
	glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
	glBindFramebuffer(GL_FRAMEBUFFER, 0);
	glFinish();
	ret = glGetError() == GL_NO_ERROR ? 0 : -1;

	fn(saved_dpy != EGL_NO_DISPLAY ? saved_dpy : w->dpy, saved_draw,
	   saved_read, saved_ctx);
	if (ret < 0) {
		dbg("GL error, reading back from now on");
		zc.state = -1;
		return -1;
	}

	var.yoffset = page * var.yres;
	var.xoffset = 0;
	if (ioctl(fb_fd, FBIOPAN_DISPLAY, &var) < 0)
		dbg("pan: %s", strerror(errno));

	if (debug) {
		clock_gettime(CLOCK_MONOTONIC, &t1);
		read_ms_sum += (t1.tv_sec - t0.tv_sec) * 1e3 +
			       (t1.tv_nsec - t0.tv_nsec) / 1e6;
		if (++frames % 100 == 0) {
			dbg("%lu frames, GPU copy %.1f ms", frames,
			    read_ms_sum / 100);
			read_ms_sum = 0;
		}
	}
	return 0;

off:
	fn(saved_dpy != EGL_NO_DISPLAY ? saved_dpy : w->dpy, saved_draw,
	   saved_read, saved_ctx);
	dbg("zero copy off, reading back (slow: tiled render targets)");
	zc.state = -1;
	return -1;
}

EGLBoolean eglSwapBuffers(EGLDisplay dpy, EGLSurface surface)
{
	struct window *w, copy;

	pthread_mutex_lock(&lock);
	w = find_window(surface);
	if (w)
		copy = *w;
	pthread_mutex_unlock(&lock);
	if (w) {
		if (zc_show(&copy) < 0)
			show_window(&copy);
		return EGL_TRUE;
	}
	{
		REAL(EGLBoolean, eglSwapBuffers, EGLDisplay, EGLSurface);
		return fn(dpy, surface);
	}
}

static EGLBoolean swap_with_damage(EGLDisplay dpy, EGLSurface surface,
				   const EGLint *rects, EGLint n_rects)
{
	(void)rects;
	(void)n_rects;
	return eglSwapBuffers(dpy, surface);
}

EGLBoolean eglSwapInterval(EGLDisplay dpy, EGLint interval)
{
	REAL(EGLBoolean, eglSwapInterval, EGLDisplay, EGLint);

	/* pbuffers have no swap interval; pacing comes from the pan */
	fn(dpy, interval);
	return EGL_TRUE;
}

/* ------------------------------------------------------------------ */
/* the rest goes straight through */

__eglMustCastToProperFunctionPointerType eglGetProcAddress(const char *name)
{
	REAL(__eglMustCastToProperFunctionPointerType, eglGetProcAddress,
	     const char *);
	static const struct {
		const char *name;
		void *fn;
	} own[] = {
		{ "eglGetDisplay", (void *)eglGetDisplay },
		{ "eglGetPlatformDisplay", (void *)eglGetPlatformDisplay },
		{ "eglGetPlatformDisplayEXT", (void *)get_platform_display_ext },
		{ "eglChooseConfig", (void *)eglChooseConfig },
		{ "eglGetConfigAttrib", (void *)eglGetConfigAttrib },
		{ "eglCreateWindowSurface", (void *)eglCreateWindowSurface },
		{ "eglCreatePlatformWindowSurface",
		  (void *)eglCreatePlatformWindowSurface },
		{ "eglCreatePlatformWindowSurfaceEXT",
		  (void *)create_platform_window_ext },
		{ "eglDestroySurface", (void *)eglDestroySurface },
		{ "eglSwapBuffers", (void *)eglSwapBuffers },
		{ "eglSwapBuffersWithDamageKHR", (void *)swap_with_damage },
		{ "eglSwapBuffersWithDamageEXT", (void *)swap_with_damage },
		{ "eglSwapInterval", (void *)eglSwapInterval },
		{ "eglGetProcAddress", (void *)eglGetProcAddress },
	};
	size_t i;

	for (i = 0; i < sizeof(own) / sizeof(own[0]); i++)
		if (!strcmp(name, own[i].name))
			return (__eglMustCastToProperFunctionPointerType)own[i].fn;
	return fn(name);
}

#define PASS(ret, name, params, args)					\
	ret name params							\
	{								\
		static ret (*fn) params;				\
		if (!fn)						\
			fn = (ret (*) params)sym(#name);		\
		return fn args;						\
	}

PASS(EGLBoolean, eglBindAPI, (EGLenum api), (api))
PASS(EGLBoolean, eglBindTexImage,
     (EGLDisplay dpy, EGLSurface surface, EGLint buffer),
     (dpy, surface, buffer))
PASS(EGLint, eglClientWaitSync,
     (EGLDisplay dpy, EGLSync sync, EGLint flags, EGLTime timeout),
     (dpy, sync, flags, timeout))
PASS(EGLBoolean, eglCopyBuffers,
     (EGLDisplay dpy, EGLSurface surface, EGLNativePixmapType target),
     (dpy, surface, target))
PASS(EGLContext, eglCreateContext,
     (EGLDisplay dpy, EGLConfig config, EGLContext share_context,
      const EGLint *attrib_list),
     (dpy, config, share_context, attrib_list))
PASS(EGLImage, eglCreateImage,
     (EGLDisplay dpy, EGLContext ctx, EGLenum target,
      EGLClientBuffer buffer, const EGLAttrib *attrib_list),
     (dpy, ctx, target, buffer, attrib_list))
PASS(EGLSurface, eglCreatePbufferFromClientBuffer,
     (EGLDisplay dpy, EGLenum buftype, EGLClientBuffer buffer,
      EGLConfig config, const EGLint *attrib_list),
     (dpy, buftype, buffer, config, attrib_list))
PASS(EGLSurface, eglCreatePbufferSurface,
     (EGLDisplay dpy, EGLConfig config, const EGLint *attrib_list),
     (dpy, config, attrib_list))
PASS(EGLSurface, eglCreatePixmapSurface,
     (EGLDisplay dpy, EGLConfig config, EGLNativePixmapType pixmap,
      const EGLint *attrib_list),
     (dpy, config, pixmap, attrib_list))
PASS(EGLSurface, eglCreatePlatformPixmapSurface,
     (EGLDisplay dpy, EGLConfig config, void *native_pixmap,
      const EGLAttrib *attrib_list),
     (dpy, config, native_pixmap, attrib_list))
PASS(EGLSync, eglCreateSync,
     (EGLDisplay dpy, EGLenum type, const EGLAttrib *attrib_list),
     (dpy, type, attrib_list))
PASS(EGLBoolean, eglDestroyContext, (EGLDisplay dpy, EGLContext ctx),
     (dpy, ctx))
PASS(EGLBoolean, eglDestroyImage, (EGLDisplay dpy, EGLImage image),
     (dpy, image))
PASS(EGLBoolean, eglDestroySync, (EGLDisplay dpy, EGLSync sync),
     (dpy, sync))
PASS(EGLBoolean, eglGetConfigs,
     (EGLDisplay dpy, EGLConfig *configs, EGLint config_size,
      EGLint *num_config),
     (dpy, configs, config_size, num_config))
PASS(EGLContext, eglGetCurrentContext, (void), ())
PASS(EGLDisplay, eglGetCurrentDisplay, (void), ())
PASS(EGLSurface, eglGetCurrentSurface, (EGLint readdraw), (readdraw))
PASS(EGLint, eglGetError, (void), ())
PASS(EGLBoolean, eglGetSyncAttrib,
     (EGLDisplay dpy, EGLSync sync, EGLint attribute, EGLAttrib *value),
     (dpy, sync, attribute, value))
PASS(EGLBoolean, eglInitialize, (EGLDisplay dpy, EGLint *major, EGLint *minor),
     (dpy, major, minor))
PASS(EGLBoolean, eglMakeCurrent,
     (EGLDisplay dpy, EGLSurface draw, EGLSurface read, EGLContext ctx),
     (dpy, draw, read, ctx))
PASS(EGLenum, eglQueryAPI, (void), ())
PASS(EGLBoolean, eglQueryContext,
     (EGLDisplay dpy, EGLContext ctx, EGLint attribute, EGLint *value),
     (dpy, ctx, attribute, value))
PASS(const char *, eglQueryString, (EGLDisplay dpy, EGLint name), (dpy, name))
PASS(EGLBoolean, eglQuerySurface,
     (EGLDisplay dpy, EGLSurface surface, EGLint attribute, EGLint *value),
     (dpy, surface, attribute, value))
PASS(EGLBoolean, eglReleaseTexImage,
     (EGLDisplay dpy, EGLSurface surface, EGLint buffer),
     (dpy, surface, buffer))
PASS(EGLBoolean, eglReleaseThread, (void), ())
PASS(EGLBoolean, eglSurfaceAttrib,
     (EGLDisplay dpy, EGLSurface surface, EGLint attribute, EGLint value),
     (dpy, surface, attribute, value))
PASS(EGLBoolean, eglTerminate, (EGLDisplay dpy), (dpy))
PASS(EGLBoolean, eglWaitClient, (void), ())
PASS(EGLBoolean, eglWaitGL, (void), ())
PASS(EGLBoolean, eglWaitNative, (EGLint engine), (engine))
PASS(EGLBoolean, eglWaitSync, (EGLDisplay dpy, EGLSync sync, EGLint flags),
     (dpy, sync, flags))

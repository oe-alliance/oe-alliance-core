// SPDX-License-Identifier: GPL-2.0-only
/*
 * libMali.so for the Mali-G310 (S905X5M, S905A) on the framebuffer.
 *
 * The only Linux library for this GPU draws to GBM, the programs of the image (Kodi,
 * RetroArch, ...) expect the fbdev library of the Bifrost GPUs: EGL_DEFAULT_DISPLAY and
 * struct fbdev_window. This library has the name of that one and takes the few EGL calls
 * that differ; everything else comes from libMali-g310.so, which it is linked to.
 *
 * A window is a GBM surface. eglSwapBuffers draws the finished picture with a context of
 * its own to the next page of /dev/fb0 (FBIOGET_OSD_DMABUF) and pans to it, so mode,
 * size and position of the framebuffer stay with whoever sets them, as on Bifrost.
 */
#define _GNU_SOURCE
#include <dlfcn.h>
#include <fcntl.h>
#include <linux/fb.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GLES2/gl2.h>
#include <GLES2/gl2ext.h>

#define EXPORT __attribute__((visibility("default")))
#define REAL_LIBRARY "/usr/lib/mali/valhall/libMali-g310.so"
#define PLATFORM_GBM 0x31D7
#define FBIOGET_OSD_DMABUF 0x46fc
#ifndef FBIO_WAITFORVSYNC
#define FBIO_WAITFORVSYNC _IOW('F', 0x20, uint32_t)
#endif
#define FOURCC(a, b, c, d) ((uint32_t)(a) | (uint32_t)(b) << 8 | (uint32_t)(c) << 16 | (uint32_t)(d) << 24)
#define GBM_USE_SCANOUT 1
#define GBM_USE_RENDERING 4
#define GBM_USE_LINEAR 16

struct gbm_device;
struct gbm_surface;
struct gbm_bo;
extern struct gbm_device *gbm_create_device(int fd);
extern struct gbm_surface *gbm_surface_create(struct gbm_device *dev, uint32_t width, uint32_t height,
					      uint32_t format, uint32_t flags);
extern void gbm_surface_destroy(struct gbm_surface *surface);
extern struct gbm_bo *gbm_surface_lock_front_buffer(struct gbm_surface *surface);
extern void gbm_surface_release_buffer(struct gbm_surface *surface, struct gbm_bo *bo);
extern uint32_t gbm_bo_get_width(struct gbm_bo *bo);
extern uint32_t gbm_bo_get_height(struct gbm_bo *bo);
extern uint32_t gbm_bo_get_stride(struct gbm_bo *bo);
extern uint32_t gbm_bo_get_format(struct gbm_bo *bo);
extern uint64_t gbm_bo_get_modifier(struct gbm_bo *bo);
extern int gbm_bo_get_fd(struct gbm_bo *bo);
extern void gbm_bo_set_user_data(struct gbm_bo *bo, void *data, void (*destroy)(struct gbm_bo *, void *));
extern void *gbm_bo_get_user_data(struct gbm_bo *bo);

struct dmabuf_export {
	uint32_t buffer_idx;
	uint32_t fd;
	uint32_t flags;
};

/* EGL/fbdev_window.h */
struct window_size {
	unsigned short width;
	unsigned short height;
};

struct picture {
	EGLImageKHR image;
	GLuint texture;
};

struct window {
	struct window *next;
	EGLSurface surface;
	struct gbm_surface *gbm;
};

static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static void *library;
static struct gbm_device *gbm;
static EGLDisplay display = EGL_NO_DISPLAY;
static EGLContext blitter = EGL_NO_CONTEXT;
static struct window *windows;
static int interval = 1;
static int fb = -1;
static struct fb_var_screeninfo screen;
static EGLImageKHR screen_image = EGL_NO_IMAGE_KHR;
static GLuint screen_texture, screen_target, program;
static unsigned int page;
/* Textures of closed windows; only the own context can delete them. */
static GLuint unused[32];
static unsigned int unused_count;

static PFNEGLCREATEIMAGEKHRPROC create_image;
static PFNEGLDESTROYIMAGEKHRPROC destroy_image;
static PFNEGLCREATESYNCKHRPROC create_sync;
static PFNEGLDESTROYSYNCKHRPROC destroy_sync;
static PFNEGLWAITSYNCKHRPROC wait_sync;
static PFNGLEGLIMAGETARGETTEXTURE2DOESPROC image_to_texture;

#define complain(...) fprintf(stderr, "libMali (fbdev on G310): " __VA_ARGS__)

static void *real(const char *name)
{
	if (!library)
		library = dlopen(REAL_LIBRARY, RTLD_NOW | RTLD_GLOBAL);
	return library ? dlsym(library, name) : NULL;
}
#define REAL(name) ((__typeof__(&name))real(#name))

static void resolve(void)
{
	__typeof__(&eglGetProcAddress) get = REAL(eglGetProcAddress);

	create_image = (PFNEGLCREATEIMAGEKHRPROC)get("eglCreateImageKHR");
	destroy_image = (PFNEGLDESTROYIMAGEKHRPROC)get("eglDestroyImageKHR");
	create_sync = (PFNEGLCREATESYNCKHRPROC)get("eglCreateSyncKHR");
	destroy_sync = (PFNEGLDESTROYSYNCKHRPROC)get("eglDestroySyncKHR");
	wait_sync = (PFNEGLWAITSYNCKHRPROC)get("eglWaitSyncKHR");
	image_to_texture = (PFNGLEGLIMAGETARGETTEXTURE2DOESPROC)get("glEGLImageTargetTexture2DOES");
}

EXPORT EGLDisplay eglGetDisplay(EGLNativeDisplayType native)
{
	int fd;

	(void)native;
	pthread_mutex_lock(&lock);
	if (display == EGL_NO_DISPLAY) {
		fd = open("/dev/dri/renderD128", O_RDWR | O_CLOEXEC);
		if (fd < 0)
			fd = open("/dev/dri/card0", O_RDWR | O_CLOEXEC);
		gbm = fd < 0 ? NULL : gbm_create_device(fd);
		if (gbm)
			display = REAL(eglGetPlatformDisplay)(PLATFORM_GBM, gbm, NULL);
		else
			complain("no GBM device\n");
	}
	pthread_mutex_unlock(&lock);
	return display;
}

/* Another page layout than the last time, e.g. after a change of the resolution? */
static int screen_changed(const struct fb_var_screeninfo *now)
{
	return screen_image == EGL_NO_IMAGE_KHR || now->xres != screen.xres || now->yres != screen.yres ||
	       now->xres_virtual != screen.xres_virtual || now->yres_virtual != screen.yres_virtual ||
	       now->bits_per_pixel != screen.bits_per_pixel || now->red.offset != screen.red.offset;
}

static EGLImageKHR import(int fd, uint32_t width, uint32_t height, uint32_t format, uint32_t stride, uint64_t modifier)
{
	EGLint attributes[] = {
		EGL_WIDTH, (EGLint)width, EGL_HEIGHT, (EGLint)height,
		EGL_LINUX_DRM_FOURCC_EXT, (EGLint)format,
		EGL_DMA_BUF_PLANE0_FD_EXT, fd,
		EGL_DMA_BUF_PLANE0_OFFSET_EXT, 0,
		EGL_DMA_BUF_PLANE0_PITCH_EXT, (EGLint)stride,
		EGL_NONE, 0, EGL_NONE, 0, EGL_NONE
	};

	/* 0: linear, all ones: unknown */
	if (modifier && modifier != 0x00ffffffffffffffULL) {
		attributes[12] = EGL_DMA_BUF_PLANE0_MODIFIER_LO_EXT;
		attributes[13] = (EGLint)(modifier & 0xffffffff);
		attributes[14] = EGL_DMA_BUF_PLANE0_MODIFIER_HI_EXT;
		attributes[15] = (EGLint)(modifier >> 32);
	}
	return create_image(display, EGL_NO_CONTEXT, EGL_LINUX_DMA_BUF_EXT, NULL, attributes);
}

static GLuint texture_of(EGLImageKHR image)
{
	GLuint texture;

	glGenTextures(1, &texture);
	glBindTexture(GL_TEXTURE_2D, texture);
	image_to_texture(GL_TEXTURE_2D, image);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
	return texture;
}

static int open_screen(const struct fb_var_screeninfo *now)
{
	struct dmabuf_export memory = { 0 };
	struct fb_fix_screeninfo fix;

	if (screen_image != EGL_NO_IMAGE_KHR) {
		glDeleteTextures(1, &screen_texture);
		destroy_image(display, screen_image);
		screen_image = EGL_NO_IMAGE_KHR;
	}
	if (now->bits_per_pixel != 32 || ioctl(fb, FBIOGET_FSCREENINFO, &fix) || ioctl(fb, FBIOGET_OSD_DMABUF, &memory)) {
		complain("the framebuffer cannot be used\n");
		return -1;
	}
	/* All pages in one picture: drawing to a page is a matter of the viewport. */
	screen_image = import((int)memory.fd, now->xres, now->yres_virtual,
			      now->red.offset ? FOURCC('A', 'R', '2', '4') : FOURCC('A', 'B', '2', '4'),
			      fix.line_length, 0);
	close((int)memory.fd);
	if (screen_image == EGL_NO_IMAGE_KHR) {
		complain("framebuffer import failed, 0x%x\n", REAL(eglGetError)());
		return -1;
	}
	screen_texture = texture_of(screen_image);
	glBindFramebuffer(GL_FRAMEBUFFER, screen_target);
	glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, screen_texture, 0);
	if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
		complain("framebuffer is no render target\n");
		return -1;
	}
	screen = *now;
	page = now->yoffset / now->yres;
	return 0;
}

static GLuint shader(GLenum type, const char *source)
{
	GLuint id = glCreateShader(type);

	glShaderSource(id, 1, &source, NULL);
	glCompileShader(id);
	return id;
}

/* Objects of the own context, which is current. */
static void prepare_blitter(void)
{
	static const GLfloat corners[] = { -1, -1, 3, -1, -1, 3 };

	program = glCreateProgram();
	glAttachShader(program, shader(GL_VERTEX_SHADER,
		"attribute vec2 p; varying vec2 t;\n"
		"void main() { t = p * 0.5 + 0.5; gl_Position = vec4(p, 0.0, 1.0); }\n"));
	glAttachShader(program, shader(GL_FRAGMENT_SHADER,
		"precision highp float; varying vec2 t; uniform sampler2D s;\n"
		"void main() { gl_FragColor = texture2D(s, t); }\n"));
	glBindAttribLocation(program, 0, "p");
	glLinkProgram(program);
	glUseProgram(program);
	glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, corners);
	glEnableVertexAttribArray(0);
	glGenFramebuffers(1, &screen_target);
	glDisable(GL_DITHER);
}

static void forget_picture(struct gbm_bo *bo, void *data)
{
	struct picture *picture = data;

	(void)bo;
	if (unused_count < sizeof(unused) / sizeof(unused[0]))
		unused[unused_count++] = picture->texture;
	destroy_image(display, picture->image);
	free(picture);
}

static struct picture *picture_of(struct gbm_bo *bo)
{
	struct picture *picture = gbm_bo_get_user_data(bo);
	int fd;

	if (picture)
		return picture;
	picture = calloc(1, sizeof(*picture));
	if (!picture)
		return NULL;
	fd = gbm_bo_get_fd(bo);
	picture->image = import(fd, gbm_bo_get_width(bo), gbm_bo_get_height(bo), gbm_bo_get_format(bo),
				gbm_bo_get_stride(bo), gbm_bo_get_modifier(bo));
	close(fd);
	if (picture->image == EGL_NO_IMAGE_KHR) {
		complain("picture import failed, 0x%x\n", REAL(eglGetError)());
		free(picture);
		return NULL;
	}
	picture->texture = texture_of(picture->image);
	gbm_bo_set_user_data(bo, picture, forget_picture);
	return picture;
}

static void show(struct gbm_bo *bo)
{
	struct fb_var_screeninfo now;
	struct picture *picture;
	unsigned int pages;
	uint32_t zero = 0;

	if (ioctl(fb, FBIOGET_VSCREENINFO, &now) || (screen_changed(&now) && open_screen(&now)))
		return;
	if (unused_count) {
		glDeleteTextures((GLsizei)unused_count, unused);
		unused_count = 0;
	}
	picture = picture_of(bo);
	if (!picture)
		return;
	pages = now.yres_virtual / now.yres;
	page = pages > 1 ? (page + 1) % pages : 0;
	glBindFramebuffer(GL_FRAMEBUFFER, screen_target);
	glViewport(0, (GLint)(page * now.yres), (GLsizei)now.xres, (GLsizei)now.yres);
	glBindTexture(GL_TEXTURE_2D, picture->texture);
	glDrawArrays(GL_TRIANGLES, 0, 3);
	glFinish();
	now.xoffset = 0;
	now.yoffset = page * now.yres;
	now.activate = FB_ACTIVATE_VBL;
	if (ioctl(fb, FBIOPAN_DISPLAY, &now))
		complain("pan failed\n");
	if (interval)
		ioctl(fb, FBIO_WAITFORVSYNC, &zero);
}

static struct window *window_of(EGLSurface surface)
{
	struct window *window;

	for (window = windows; window; window = window->next)
		if (window->surface == surface)
			return window;
	return NULL;
}

EXPORT EGLSurface eglCreateWindowSurface(EGLDisplay dpy, EGLConfig config, EGLNativeWindowType native,
					 const EGLint *attributes)
{
	static const uint32_t uses[] = { GBM_USE_RENDERING, GBM_USE_RENDERING | GBM_USE_LINEAR,
					 GBM_USE_RENDERING | GBM_USE_SCANOUT };
	const struct window_size *size = (const struct window_size *)(uintptr_t)native;
	struct fb_var_screeninfo now = { 0 };
	struct window *window;
	uint32_t width = 0, height = 0;
	EGLint format = 0;
	unsigned int i;

	if (dpy != display)
		return REAL(eglCreateWindowSurface)(dpy, config, native, attributes);
	pthread_mutex_lock(&lock);
	if (fb < 0)
		fb = open("/dev/fb0", O_RDWR | O_CLOEXEC);
	window = calloc(1, sizeof(*window));
	if (fb < 0 || !window)
		goto failed;
	ioctl(fb, FBIOGET_VSCREENINFO, &now);
	if (size) {
		width = size->width;
		height = size->height;
	}
	if (!width || !height) {
		width = now.xres;
		height = now.yres;
	}
	REAL(eglGetConfigAttrib)(dpy, config, EGL_NATIVE_VISUAL_ID, &format);
	for (i = 0; i < sizeof(uses) / sizeof(uses[0]) && !window->gbm; i++)
		window->gbm = gbm_surface_create(gbm, width, height, (uint32_t)format, uses[i]);
	if (!window->gbm) {
		complain("no surface %ux%u, format 0x%x\n", width, height, (unsigned int)format);
		goto failed;
	}
	window->surface = REAL(eglCreateWindowSurface)(dpy, config, (EGLNativeWindowType)(uintptr_t)window->gbm, attributes);
	if (window->surface == EGL_NO_SURFACE) {
		gbm_surface_destroy(window->gbm);
		goto failed;
	}
	window->next = windows;
	windows = window;
	pthread_mutex_unlock(&lock);
	return window->surface;
failed:
	free(window);
	pthread_mutex_unlock(&lock);
	return EGL_NO_SURFACE;
}

EXPORT EGLBoolean eglDestroySurface(EGLDisplay dpy, EGLSurface surface)
{
	struct window **link, *window;
	EGLBoolean result;

	pthread_mutex_lock(&lock);
	result = REAL(eglDestroySurface)(dpy, surface);
	for (link = &windows; *link; link = &(*link)->next) {
		window = *link;
		if (window->surface != surface)
			continue;
		*link = window->next;
		gbm_surface_destroy(window->gbm);
		free(window);
		break;
	}
	pthread_mutex_unlock(&lock);
	return result;
}

EXPORT EGLBoolean eglSwapBuffers(EGLDisplay dpy, EGLSurface surface)
{
	static const EGLint version[] = { EGL_CONTEXT_CLIENT_VERSION, 2, EGL_NONE };
	EGLSurface draw, read;
	EGLContext context;
	EGLSyncKHR drawn;
	struct window *window;
	struct gbm_bo *bo;
	EGLBoolean result;
	EGLint id = 0, count = 0;
	EGLConfig config;

	pthread_mutex_lock(&lock);
	window = window_of(surface);
	if (!window) {
		pthread_mutex_unlock(&lock);
		return REAL(eglSwapBuffers)(dpy, surface);
	}
	if (!create_image)
		resolve();
	context = REAL(eglGetCurrentContext)();
	draw = REAL(eglGetCurrentSurface)(EGL_DRAW);
	read = REAL(eglGetCurrentSurface)(EGL_READ);
	drawn = create_sync(dpy, EGL_SYNC_FENCE_KHR, NULL);
	result = REAL(eglSwapBuffers)(dpy, surface);
	bo = result ? gbm_surface_lock_front_buffer(window->gbm) : NULL;
	if (!bo)
		goto out;
	if (blitter == EGL_NO_CONTEXT) {
		EGLint wanted[] = { EGL_CONFIG_ID, 0, EGL_NONE };

		REAL(eglQueryContext)(dpy, context, EGL_CONFIG_ID, &id);
		wanted[1] = id;
		REAL(eglChooseConfig)(dpy, wanted, &config, 1, &count);
		blitter = REAL(eglCreateContext)(dpy, count ? config : NULL, EGL_NO_CONTEXT, version);
		if (REAL(eglMakeCurrent)(dpy, EGL_NO_SURFACE, EGL_NO_SURFACE, blitter))
			prepare_blitter();
		else
			complain("no own context, 0x%x\n", REAL(eglGetError)());
	} else {
		REAL(eglMakeCurrent)(dpy, EGL_NO_SURFACE, EGL_NO_SURFACE, blitter);
	}
	if (drawn != EGL_NO_SYNC_KHR)
		wait_sync(dpy, drawn, 0);
	show(bo);
	gbm_surface_release_buffer(window->gbm, bo);
	REAL(eglMakeCurrent)(dpy, draw, read, context);
out:
	if (drawn != EGL_NO_SYNC_KHR)
		destroy_sync(dpy, drawn);
	pthread_mutex_unlock(&lock);
	return result;
}

static EGLBoolean swap_with_damage(EGLDisplay dpy, EGLSurface surface, EGLint *rects, EGLint count)
{
	(void)rects;
	(void)count;
	return eglSwapBuffers(dpy, surface);
}

EXPORT EGLBoolean eglSwapInterval(EGLDisplay dpy, EGLint wanted)
{
	(void)dpy;
	interval = wanted;
	return EGL_TRUE;
}

EXPORT EGLBoolean eglTerminate(EGLDisplay dpy)
{
	EGLBoolean result;

	pthread_mutex_lock(&lock);
	if (dpy == display && blitter != EGL_NO_CONTEXT) {
		if (screen_image != EGL_NO_IMAGE_KHR)
			destroy_image(dpy, screen_image);
		screen_image = EGL_NO_IMAGE_KHR;
		REAL(eglDestroyContext)(dpy, blitter);
		blitter = EGL_NO_CONTEXT;
		unused_count = 0;
	}
	result = REAL(eglTerminate)(dpy);
	pthread_mutex_unlock(&lock);
	return result;
}

typedef void (*function)(void);

EXPORT function eglGetProcAddress(const char *name)
{
	static const struct {
		const char *name;
		function address;
	} own[] = {
		{ "eglGetDisplay", (function)eglGetDisplay },
		{ "eglCreateWindowSurface", (function)eglCreateWindowSurface },
		{ "eglDestroySurface", (function)eglDestroySurface },
		{ "eglSwapBuffers", (function)eglSwapBuffers },
		{ "eglSwapBuffersWithDamageKHR", (function)swap_with_damage },
		{ "eglSwapBuffersWithDamageEXT", (function)swap_with_damage },
		{ "eglSwapInterval", (function)eglSwapInterval },
		{ "eglTerminate", (function)eglTerminate },
		{ "eglGetProcAddress", (function)eglGetProcAddress },
	};
	unsigned int i;

	for (i = 0; i < sizeof(own) / sizeof(own[0]); i++)
		if (!strcmp(name, own[i].name))
			return own[i].address;
	return (function)REAL(eglGetProcAddress)(name);
}

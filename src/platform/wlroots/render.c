#define _POSIX_C_SOURCE 200809L

#include "bridge_internal.h"

#include <inttypes.h>

#include <wlr/render/egl.h>
#include <wlr/render/gles2.h>
#include <wlr/render/swapchain.h>
#include <wlr/render/wlr_renderer.h>
#include <wlr/types/wlr_buffer.h>
#include <wlr/types/wlr_output.h>

#include "wm/util/log_c.h"

typedef struct WmRenderPrevEgl {
	EGLDisplay display;
	EGLContext context;
	EGLSurface draw_surface;
	EGLSurface read_surface;
} WmRenderPrevEgl;

static bool wm_render_egl_make_current(WlrBridge *bridge,
		EGLDisplay *out_display, WmRenderPrevEgl *prev) {
	struct wlr_egl *egl = wlr_gles2_renderer_get_egl(bridge->renderer);
	if (egl == NULL) {
		return false;
	}
	EGLDisplay display = wlr_egl_get_display(egl);
	EGLContext context = wlr_egl_get_context(egl);
	if (display == EGL_NO_DISPLAY || context == EGL_NO_CONTEXT) {
		return false;
	}
	prev->display = eglGetCurrentDisplay();
	prev->context = eglGetCurrentContext();
	prev->draw_surface = eglGetCurrentSurface(EGL_DRAW);
	prev->read_surface = eglGetCurrentSurface(EGL_READ);
	if (!eglMakeCurrent(display, EGL_NO_SURFACE, EGL_NO_SURFACE, context)) {
		wm_log_c(WM_LOG_C_TRACE, "render",
			"failed to make wlroots egl context current");
		return false;
	}
	*out_display = display;
	return true;
}

static void wm_render_egl_restore(const WmRenderPrevEgl *prev,
		EGLDisplay active_display) {
	EGLDisplay display = prev->display != EGL_NO_DISPLAY
		? prev->display : active_display;
	if (display == EGL_NO_DISPLAY) {
		return;
	}
	if (prev->context == EGL_NO_CONTEXT) {
		if (!eglMakeCurrent(display, EGL_NO_SURFACE, EGL_NO_SURFACE,
				EGL_NO_CONTEXT)) {
			wm_log_c(WM_LOG_C_TRACE, "render",
				"failed to release egl context after frame");
		}
		return;
	}
	if (!eglMakeCurrent(display, prev->draw_surface, prev->read_surface,
			prev->context)) {
		wm_log_c(WM_LOG_C_TRACE, "render",
			"failed to restore previous egl context after frame");
	}
}

bool wlr_bridge_render_frame(WlrBridge *bridge, WmOutputId output_id,
		WmDrawFrameFn draw, void *userdata) {
	if (bridge == NULL || bridge->renderer == NULL || draw == NULL) {
		return false;
	}
	WmBridgeOutput *state = wm_bridge_output_from_id(bridge, output_id);
	if (state == NULL || state->output == NULL) {
		wm_log_c(WM_LOG_C_TRACE, "render",
			"render frame requested for unknown output");
		return false;
	}
	if (state->primary_swapchain == NULL &&
			!wlr_output_configure_primary_swapchain(state->output, NULL,
				&state->primary_swapchain)) {
		wm_log_c(WM_LOG_C_TRACE, "render",
			"failed to configure primary swapchain for output");
		return false;
	}
	struct wlr_swapchain *swapchain = state->primary_swapchain;
	if (swapchain == NULL || swapchain->width <= 0 ||
			swapchain->height <= 0) {
		return false;
	}

	struct wlr_buffer *buffer = wlr_swapchain_acquire(swapchain);
	if (buffer == NULL) {
		wm_log_c(WM_LOG_C_TRACE, "render", "failed to acquire swapchain buffer");
		return false;
	}

	bool ok = false;
	WmRenderPrevEgl prev = {0};
	EGLDisplay active_display = EGL_NO_DISPLAY;
	GLuint fbo = wlr_gles2_renderer_get_buffer_fbo(bridge->renderer, buffer);
	if (fbo == 0) {
		wm_log_c(WM_LOG_C_TRACE, "render",
			"failed to obtain buffer fbo for frame");
		goto out;
	}
	if (!wm_render_egl_make_current(bridge, &active_display, &prev)) {
		goto out;
	}

	WmFrameTarget target = {
		.output = output_id,
		.fbo = (uint32_t)fbo,
		.width = (uint32_t)swapchain->width,
		.height = (uint32_t)swapchain->height,
	};
	bool drawn = draw(userdata, &target, NULL, 0);
	if (drawn) {
		glFlush();
	}

	wm_render_egl_restore(&prev, active_display);

	if (!drawn) {
		wm_log_c(WM_LOG_C_TRACE, "render",
			"draw callback aborted frame for output %" PRIu64, output_id);
		goto out;
	}

	pixman_region32_t damage;
	pixman_region32_init_rect(&damage, 0, 0,
		(unsigned int)swapchain->width,
		(unsigned int)swapchain->height);
	struct wlr_output_state pending;
	wlr_output_state_init(&pending);
	wlr_output_state_set_buffer(&pending, buffer);
	wlr_output_state_set_damage(&pending, &damage);
	pixman_region32_fini(&damage);

	bool committed = wlr_output_commit_state(state->output, &pending);
	wlr_output_state_finish(&pending);
	if (!committed) {
		wm_log_c(WM_LOG_C_TRACE, "render",
			"failed to commit frame state for output %" PRIu64,
			output_id);
	}
	ok = committed;

out:
	wlr_buffer_unlock(buffer);
	return ok;
}

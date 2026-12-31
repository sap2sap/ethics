#define _POSIX_C_SOURCE 200809L

#include "bridge_internal.h"

#include <inttypes.h>
#include <stdlib.h>
#include <time.h>

#include <wlr/render/egl.h>
#include <wlr/render/gles2.h>
#include <wlr/render/swapchain.h>
#include <wlr/render/wlr_renderer.h>
#include <wlr/render/wlr_texture.h>
#include <wlr/types/wlr_buffer.h>
#include <wlr/types/wlr_compositor.h>
#include <wlr/types/wlr_output.h>
#include <wlr/types/wlr_subcompositor.h>
#include <wlr/types/wlr_xdg_shell.h>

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
	if (prev->context == EGL_NO_CONTEXT) {
		EGLDisplay display = prev->display != EGL_NO_DISPLAY
			? prev->display : active_display;
		if (display == EGL_NO_DISPLAY) {
			return;
		}
		if (!eglMakeCurrent(display, EGL_NO_SURFACE, EGL_NO_SURFACE,
				EGL_NO_CONTEXT)) {
			wm_log_c(WM_LOG_C_TRACE, "render",
				"failed to release egl context after frame");
		}
		return;
	}
	if (prev->display == EGL_NO_DISPLAY) {
		wm_log_c(WM_LOG_C_TRACE, "render",
			"cannot restore previous egl context without a display");
		return;
	}
	if (!eglMakeCurrent(prev->display, prev->draw_surface, prev->read_surface,
			prev->context)) {
		wm_log_c(WM_LOG_C_TRACE, "render",
			"failed to restore previous egl context after frame");
	}
}

bool wlr_bridge_run_in_gl(WlrBridge *bridge, WmGlTaskFn fn, void *userdata) {
	if (bridge == NULL || fn == NULL || bridge->renderer == NULL) {
		return false;
	}
	WmRenderPrevEgl prev = {0};
	EGLDisplay active_display = EGL_NO_DISPLAY;
	if (!wm_render_egl_make_current(bridge, &active_display, &prev)) {
		return false;
	}
	fn(userdata);
	wm_render_egl_restore(&prev, active_display);
	return true;
}

typedef struct WmRenderCollector {
	WlrBridge *bridge;
	WmTextureView *views;
	struct wlr_buffer **locks;
	size_t capacity;
	size_t count;
} WmRenderCollector;

static struct wlr_surface *wm_render_surface_parent(
		struct wlr_surface *surface) {
	if (surface == NULL) {
		return NULL;
	}
	struct wlr_subsurface *subsurface =
		wlr_subsurface_try_from_wlr_surface(surface);
	if (subsurface != NULL) {
		return subsurface->parent;
	}
	struct wlr_xdg_surface *xdg_surface =
		wlr_xdg_surface_try_from_wlr_surface(surface);
	if (xdg_surface != NULL &&
			xdg_surface->role == WLR_XDG_SURFACE_ROLE_POPUP &&
			xdg_surface->popup != NULL) {
		return xdg_surface->popup->parent;
	}
	return NULL;
}

static bool wm_render_surface_visible(struct wlr_surface *surface) {
	struct wlr_surface *current = surface;
	while (current != NULL) {
		if (!current->mapped) {
			return false;
		}
		current = wm_render_surface_parent(current);
	}
	return surface != NULL;
}

static bool wm_render_collector_has(const WmRenderCollector *collector,
		uint64_t surface_id) {
	if (collector == NULL) {
		return false;
	}
	for (size_t i = 0; i < collector->count; i++) {
		if (collector->views[i].surface_id == surface_id) {
			return true;
		}
	}
	return false;
}

static void wm_render_collect_surface(struct wlr_surface *surface,
		int sx, int sy, void *data) {
	(void)sx;
	(void)sy;
	WmRenderCollector *collector = data;
	if (collector == NULL || collector->bridge == NULL || surface == NULL) {
		return;
	}
	if (collector->count >= collector->capacity) {
		return;
	}
	if (surface->buffer == NULL || !wm_render_surface_visible(surface)) {
		return;
	}
	uint64_t surface_id = wm_bridge_surface_id_for(collector->bridge, surface);
	if (surface_id == 0 || wm_render_collector_has(collector, surface_id)) {
		return;
	}
	struct wlr_texture *texture = wlr_surface_get_texture(surface);
	if (texture == NULL || !wlr_texture_is_gles2(texture)) {
		return;
	}
	struct wlr_gles2_texture_attribs attribs = {0};
	wlr_gles2_texture_get_attribs(texture, &attribs);
	struct wlr_buffer *locked = wlr_buffer_lock(&surface->buffer->base);
	if (locked == NULL) {
		return;
	}
	WmTextureView view = {0};
	view.surface_id = surface_id;
	view.name = (uint32_t)attribs.tex;
	view.target = (uint32_t)attribs.target;
	view.has_alpha = attribs.has_alpha;
	view.scale = surface->current.scale > 0
		? surface->current.scale : 1;
	view.transform = (uint32_t)surface->current.transform;
	view.width = surface->current.width > 0
		? (uint32_t)surface->current.width : texture->width;
	view.height = surface->current.height > 0
		? (uint32_t)surface->current.height : texture->height;
	struct wlr_fbox source_box = {0};
	wlr_surface_get_buffer_source_box(surface, &source_box);
	if (source_box.width > 0.0 && source_box.height > 0.0) {
		view.src_x = (float)source_box.x;
		view.src_y = (float)source_box.y;
		view.src_w = (float)source_box.width;
		view.src_h = (float)source_box.height;
	} else {
		view.src_x = 0.0f;
		view.src_y = 0.0f;
		view.src_w = (float)texture->width;
		view.src_h = (float)texture->height;
	}
	collector->views[collector->count] = view;
	collector->locks[collector->count] = locked;
	collector->count++;
}

static bool wm_render_collect_views(WlrBridge *bridge,
		struct wlr_output *output, WmTextureView **out_views,
		struct wlr_buffer ***out_locks, size_t *out_count) {
	*out_views = NULL;
	*out_locks = NULL;
	*out_count = 0;
	int capacity_value = wl_list_length(&bridge->surfaces);
	if (capacity_value <= 0) {
		return true;
	}
	size_t capacity = (size_t)capacity_value;
	WmRenderCollector collector = {
		.bridge = bridge,
		.views = calloc(capacity, sizeof(*collector.views)),
		.locks = calloc(capacity, sizeof(*collector.locks)),
		.capacity = capacity,
		.count = 0,
	};
	if (collector.views == NULL || collector.locks == NULL) {
		free(collector.views);
		free(collector.locks);
		return false;
	}

	WmBridgeToplevel *toplevel_entry = NULL;
	wl_list_for_each(toplevel_entry, &bridge->toplevels, link) {
		struct wlr_surface *root = toplevel_entry->surface;
		if (root == NULL || !root->mapped || toplevel_entry->toplevel == NULL ||
				toplevel_entry->toplevel->base == NULL ||
				toplevel_entry->toplevel->base->role !=
					WLR_XDG_SURFACE_ROLE_TOPLEVEL) {
			continue;
		}
		wm_render_collect_surface(root, 0, 0, &collector);
		wlr_xdg_surface_for_each_surface(toplevel_entry->toplevel->base,
			wm_render_collect_surface, &collector);
	}

	wm_bridge_layer_visit_surfaces(bridge, output,
		wm_render_collect_surface, &collector);

	if (collector.count == 0) {
		free(collector.views);
		free(collector.locks);
		return true;
	}
	*out_views = collector.views;
	*out_locks = collector.locks;
	*out_count = collector.count;
	return true;
}

static void wm_render_release_views(WmTextureView *views,
		struct wlr_buffer **locks, size_t count) {
	for (size_t i = 0; i < count; i++) {
		if (locks[i] != NULL) {
			wlr_buffer_unlock(locks[i]);
		}
	}
	free(locks);
	free(views);
}

static int wm_render_swapchain_slot_index(struct wlr_swapchain *swapchain,
		struct wlr_buffer *buffer) {
	for (size_t i = 0; i < WLR_SWAPCHAIN_CAP; i++) {
		if (swapchain->slots[i].buffer == buffer) {
			return (int)i;
		}
	}
	return -1;
}

uint32_t wlr_bridge_output_buffer_age(WlrBridge *bridge,
		WmOutputId output_id) {
	if (bridge == NULL) {
		return 0;
	}
	WmBridgeOutput *state = wm_bridge_output_from_id(bridge, output_id);
	if (state == NULL) {
		return 0;
	}
	return state->buffer_age;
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
	if (state->primary_swapchain == NULL) {
		if (!wlr_output_configure_primary_swapchain(state->output, NULL,
				&state->primary_swapchain)) {
			wm_log_c(WM_LOG_C_TRACE, "render",
				"failed to configure primary swapchain for output");
			state->buffer_age = 0;
			return false;
		}
		wm_bridge_output_reset_buffer_age(state);
	}
	struct wlr_swapchain *swapchain = state->primary_swapchain;
	if (swapchain == NULL || swapchain->width <= 0 ||
			swapchain->height <= 0) {
		state->buffer_age = 0;
		return false;
	}

	struct wlr_buffer *buffer = wlr_swapchain_acquire(swapchain);
	if (buffer == NULL) {
		wm_log_c(WM_LOG_C_TRACE, "render", "failed to acquire swapchain buffer");
		state->buffer_age = 0;
		return false;
	}
	int slot = wm_render_swapchain_slot_index(swapchain, buffer);
	uint32_t next_frame = state->frame_seq + 1;
	uint32_t age = 0;
	if (slot >= 0) {
		if (state->slot_buffer[slot] != buffer) {
			state->slot_buffer[slot] = buffer;
			state->slot_last_used[slot] = 0;
			state->slot_used[slot] = false;
		}
		if (state->slot_used[slot]) {
			age = next_frame - state->slot_last_used[slot];
		}
	}
	state->buffer_age = age;

	bool ok = false;
	WmRenderPrevEgl prev = {0};
	EGLDisplay active_display = EGL_NO_DISPLAY;
	WmTextureView *views = NULL;
	struct wlr_buffer **view_locks = NULL;
	size_t view_count = 0;
	GLuint fbo = wlr_gles2_renderer_get_buffer_fbo(bridge->renderer, buffer);
	if (fbo == 0) {
		wm_log_c(WM_LOG_C_TRACE, "render",
			"failed to obtain buffer fbo for frame");
		goto out;
	}
	if (!wm_render_egl_make_current(bridge, &active_display, &prev)) {
		goto out;
	}
	GLint previous_fbo = 0;
	glGetIntegerv(GL_FRAMEBUFFER_BINDING, &previous_fbo);
	glBindFramebuffer(GL_FRAMEBUFFER, fbo);
	if (!state->fbo_status_logged) {
		GLenum status = glCheckFramebufferStatus(GL_FRAMEBUFFER);
		state->fbo_status_logged = true;
		if (status != GL_FRAMEBUFFER_COMPLETE) {
			wm_log_c(WM_LOG_C_ERROR, "render",
				"FBO status incomplete for output %" PRIu64
				": status=0x%x", output_id, (unsigned)status);
			glBindFramebuffer(GL_FRAMEBUFFER,
				(GLuint)previous_fbo);
			wm_render_egl_restore(&prev, active_display);
			goto out;
		}
		wm_log_c(WM_LOG_C_INFO, "render",
			"FBO status complete for output %" PRIu64
			" (%ux%u, status=0x%x)", output_id,
			(unsigned)swapchain->width, (unsigned)swapchain->height,
			(unsigned)status);
	}
	if (!wm_render_collect_views(bridge, state->output, &views, &view_locks,
			&view_count)) {
		wm_log_c(WM_LOG_C_ERROR, "render",
			"failed to allocate texture views for frame");
		glBindFramebuffer(GL_FRAMEBUFFER, (GLuint)previous_fbo);
		wm_render_egl_restore(&prev, active_display);
		goto out;
	}

	WmFrameTarget target = {
		.output = output_id,
		.fbo = (uint32_t)fbo,
		.width = (uint32_t)swapchain->width,
		.height = (uint32_t)swapchain->height,
	};
	bool drawn = draw(userdata, &target, views, view_count);
	if (drawn) {
		glFlush();
	}
	GLenum gl_error = glGetError();
	if (gl_error != GL_NO_ERROR) {
		wm_log_c(WM_LOG_C_ERROR, "render",
			"glGetError 0x%x after frame for output %" PRIu64,
			(unsigned)gl_error, output_id);
	}
	glBindFramebuffer(GL_FRAMEBUFFER, (GLuint)previous_fbo);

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
	} else {
		if (slot >= 0) {
			state->slot_last_used[slot] = next_frame;
			state->slot_used[slot] = true;
		}
		state->frame_seq = next_frame;
		struct timespec now = {0};
		clock_gettime(CLOCK_MONOTONIC, &now);
		for (size_t i = 0; i < view_count; i++) {
			if (views[i].surface_id != 0) {
				wlr_bridge_surface_frame_done(bridge,
					views[i].surface_id, &now);
			}
		}
	}
	ok = committed;

out:
	if (!ok) {
		state->buffer_age = 0;
	}
	wm_render_release_views(views, view_locks, view_count);
	wlr_buffer_unlock(buffer);
	return ok;
}

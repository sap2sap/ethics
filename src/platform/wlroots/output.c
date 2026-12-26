#include "bridge_internal.h"

#include <errno.h>
#include <limits.h>
#include <stdlib.h>
#include <string.h>

#include <wayland-server-core.h>
#include <wlr/backend.h>
#include <wlr/backend/headless.h>
#include <wlr/backend/multi.h>
#include <wlr/types/wlr_output.h>

#include "wm/util/log_c.h"

#define WM_HEADLESS_OUTPUT_DEFAULT_COUNT 1u
#define WM_HEADLESS_OUTPUT_MAX_COUNT 16u
#define WM_HEADLESS_DEFAULT_WIDTH 1024u
#define WM_HEADLESS_DEFAULT_HEIGHT 768u
#define WM_HEADLESS_MAX_DIMENSION 16384u

static bool wm_bridge_parse_unsigned(const char *text, unsigned long max,
		unsigned long *out) {
	if (text == NULL || text[0] == '\0') {
		return false;
	}
	while (*text == ' ' || *text == '\t') {
		text++;
	}
	if (*text < '0' || *text > '9') {
		return false;
	}
	errno = 0;
	char *end = NULL;
	unsigned long value = strtoul(text, &end, 10);
	if (errno != 0 || end == text) {
		return false;
	}
	while (*end == ' ' || *end == '\t') {
		end++;
	}
	if (*end != '\0' || value == 0ul || value > max) {
		return false;
	}
	*out = value;
	return true;
}

static unsigned wm_bridge_headless_count(void) {
	const char *env = getenv("ETHICS_HEADLESS_OUTPUTS");
	if (env == NULL) {
		return WM_HEADLESS_OUTPUT_DEFAULT_COUNT;
	}
	unsigned long value = 0;
	if (strcmp(env, "0") == 0) {
		return 0u;
	}
	if (!wm_bridge_parse_unsigned(env, WM_HEADLESS_OUTPUT_MAX_COUNT,
			&value)) {
		wm_log_c(WM_LOG_C_WARN, "output",
			"invalid ETHICS_HEADLESS_OUTPUTS '%s', using default",
			env);
		return WM_HEADLESS_OUTPUT_DEFAULT_COUNT;
	}
	return (unsigned)value;
}

static void wm_bridge_headless_size(unsigned *out_width,
		unsigned *out_height) {
	unsigned width = WM_HEADLESS_DEFAULT_WIDTH;
	unsigned height = WM_HEADLESS_DEFAULT_HEIGHT;
	const char *env = getenv("ETHICS_HEADLESS_SIZE");
	if (env != NULL && env[0] != '\0') {
		const char *separator = strchr(env, 'x');
		if (separator != NULL) {
			char width_text[16];
			char height_text[16];
			size_t width_len = (size_t)(separator - env);
			const char *height_start = separator + 1;
			size_t height_len = strlen(height_start);
			if (width_len > 0 && width_len < sizeof(width_text) &&
					height_len > 0 &&
					height_len < sizeof(height_text)) {
				memcpy(width_text, env, width_len);
				width_text[width_len] = '\0';
				memcpy(height_text, height_start, height_len + 1u);
				unsigned long parsed_width = 0;
				unsigned long parsed_height = 0;
				if (wm_bridge_parse_unsigned(width_text,
						WM_HEADLESS_MAX_DIMENSION,
						&parsed_width) &&
						wm_bridge_parse_unsigned(height_text,
						WM_HEADLESS_MAX_DIMENSION,
						&parsed_height)) {
					width = (unsigned)parsed_width;
					height = (unsigned)parsed_height;
				}
			}
		}
	}
	*out_width = width;
	*out_height = height;
}

static void wm_bridge_find_headless(struct wlr_backend *backend,
		void *data) {
	struct wlr_backend **found = data;
	if (*found == NULL && wlr_backend_is_headless(backend)) {
		*found = backend;
	}
}

static struct wlr_backend *wm_bridge_headless_backend(
		struct wlr_backend *backend) {
	if (backend == NULL) {
		return NULL;
	}
	if (wlr_backend_is_headless(backend)) {
		return backend;
	}
	if (!wlr_backend_is_multi(backend)) {
		return NULL;
	}
	struct wlr_backend *found = NULL;
	wlr_multi_for_each_backend(backend, wm_bridge_find_headless, &found);
	return found;
}

static void wm_bridge_handle_headless_idle(void *data) {
	WlrBridge *bridge = data;
	if (bridge == NULL) {
		return;
	}
	bridge->headless_idle = NULL;
	if (bridge->headless_backend == NULL) {
		return;
	}
	unsigned count = wm_bridge_headless_count();
	if (count == 0u) {
		return;
	}
	unsigned width = 0;
	unsigned height = 0;
	wm_bridge_headless_size(&width, &height);
	for (unsigned i = 0; i < count; i++) {
		struct wlr_output *output =
			wlr_headless_add_output(bridge->headless_backend, width, height);
		if (output == NULL) {
			wm_log_c(WM_LOG_C_WARN, "output",
				"failed to add headless output %u (%ux%u)",
				i, width, height);
			break;
		}
	}
	wm_log_c(WM_LOG_C_DEBUG, "output",
		"requested %u headless output(s) at %ux%u", count, width, height);
}

static void wm_bridge_output_enable_commit(struct wlr_output *output) {
	struct wlr_output_state state;
	wlr_output_state_init(&state);
	wlr_output_state_set_enabled(&state, true);
	struct wlr_output_mode *preferred = wlr_output_preferred_mode(output);
	if (preferred != NULL) {
		wlr_output_state_set_mode(&state, preferred);
	}
	if (!wlr_output_commit_state(output, &state)) {
		wm_log_c(WM_LOG_C_ERROR, "output", "failed to enable output %s",
			output->name != NULL ? output->name : "<unnamed>");
	} else {
		wm_log_c(WM_LOG_C_DEBUG, "output", "enabled output %s",
			output->name != NULL ? output->name : "<unnamed>");
	}
	wlr_output_state_finish(&state);
}

WM_LISTENER_CALLBACK(wm_bridge_handle_new_output) {
	WlrBridge *bridge = WM_LISTENER_CONTAINER(listener, new_output);
	struct wlr_output *output = data;
	if (bridge == NULL || output == NULL) {
		return;
	}
	const char *name = output->name != NULL ? output->name : "<unnamed>";
	if (!wlr_output_init_render(output, bridge->allocator, bridge->renderer)) {
		wm_log_c(WM_LOG_C_ERROR, "output",
			"failed to initialize render for output %s", name);
		return;
	}
	wm_log_c(WM_LOG_C_DEBUG, "output", "new output: %s", name);
	wm_bridge_output_enable_commit(output);
}

bool wm_bridge_output_init(WlrBridge *bridge) {
	if (bridge == NULL || bridge->backend == NULL) {
		return false;
	}
	WM_LISTENER_ATTACH(&bridge->new_output, &bridge->backend->events.new_output,
		wm_bridge_handle_new_output);
	bridge->headless_backend = wm_bridge_headless_backend(bridge->backend);
	if (bridge->headless_backend != NULL && bridge->event_loop != NULL) {
		bridge->headless_idle = wl_event_loop_add_idle(bridge->event_loop,
			wm_bridge_handle_headless_idle, bridge);
		if (bridge->headless_idle == NULL) {
			wm_log_c(WM_LOG_C_WARN, "output",
				"failed to schedule headless output creation");
		}
	}
	return true;
}

void wm_bridge_output_finish(WlrBridge *bridge) {
	if (bridge == NULL) {
		return;
	}
	if (bridge->headless_idle != NULL) {
		wl_event_source_remove(bridge->headless_idle);
		bridge->headless_idle = NULL;
	}
	WM_LISTENER_DETACH(&bridge->new_output);
}

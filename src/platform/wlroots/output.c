#include "bridge_internal.h"

#include <errno.h>
#include <inttypes.h>
#include <limits.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <wayland-server-core.h>
#include <wlr/backend.h>
#include <wlr/backend/headless.h>
#include <wlr/backend/multi.h>
#include <wlr/render/swapchain.h>
#include <wlr/types/wlr_output.h>
#include <wlr/types/wlr_output_layout.h>
#include <wlr/types/wlr_xdg_output_v1.h>

#include "wm/util/log_c.h"

#define WM_HEADLESS_OUTPUT_DEFAULT_COUNT 1u
#define WM_HEADLESS_OUTPUT_MAX_COUNT 16u
#define WM_HEADLESS_DEFAULT_WIDTH 1024u
#define WM_HEADLESS_DEFAULT_HEIGHT 768u
#define WM_HEADLESS_MAX_DIMENSION 16384u
#define WM_OUTPUT_MAX_MODE_DIMENSION 16384u
#define WM_OUTPUT_SCALE_MIN 0.5f
#define WM_OUTPUT_SCALE_MAX 16.0f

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

static const char *wm_bridge_output_name(const struct wlr_output *output) {
	return output != NULL && output->name != NULL ? output->name : "<unnamed>";
}

void wm_bridge_output_reset_buffer_age(WmBridgeOutput *state) {
	if (state == NULL) {
		return;
	}
	state->buffer_age = 0;
	state->frame_seq = 0;
	state->fbo_status_logged = false;
	for (size_t i = 0; i < WLR_SWAPCHAIN_CAP; i++) {
		state->slot_buffer[i] = NULL;
		state->slot_last_used[i] = 0;
		state->slot_used[i] = false;
	}
}

static bool wm_bridge_output_configure_swapchain(WmBridgeOutput *state,
		const struct wlr_output_state *pending) {
	if (state == NULL || state->output == NULL) {
		return false;
	}
	uintptr_t previous_addr = (uintptr_t)state->primary_swapchain;
	uintptr_t previous_buffers[WLR_SWAPCHAIN_CAP] = {0};
	if (state->primary_swapchain != NULL) {
		for (size_t i = 0; i < WLR_SWAPCHAIN_CAP; i++) {
			previous_buffers[i] =
				(uintptr_t)state->primary_swapchain->slots[i].buffer;
		}
	}
	if (!wlr_output_configure_primary_swapchain(state->output, pending,
			&state->primary_swapchain)) {
		wm_log_c(WM_LOG_C_WARN, "output",
			"failed to configure primary swapchain for %s",
			wm_bridge_output_name(state->output));
		return false;
	}
	struct wlr_swapchain *current = state->primary_swapchain;
	bool recreated = (uintptr_t)current != previous_addr;
	if (!recreated && current != NULL) {
		for (size_t i = 0; i < WLR_SWAPCHAIN_CAP; i++) {
			if ((uintptr_t)current->slots[i].buffer != previous_buffers[i]) {
				recreated = true;
				break;
			}
		}
	}
	if (recreated) {
		wm_bridge_output_reset_buffer_age(state);
	}
	wm_log_c(WM_LOG_C_DEBUG, "output",
		"configured primary swapchain for %s",
		wm_bridge_output_name(state->output));
	return true;
}

static void wm_bridge_output_destroy_swapchain(WmBridgeOutput *state) {
	if (state == NULL) {
		return;
	}
	wm_bridge_output_reset_buffer_age(state);
	if (state->primary_swapchain == NULL) {
		return;
	}
	wlr_swapchain_destroy(state->primary_swapchain);
	state->primary_swapchain = NULL;
}

static void wm_bridge_output_enable_commit(WmBridgeOutput *state) {
	struct wlr_output *output = state->output;
	struct wlr_output_state pending;
	wlr_output_state_init(&pending);
	wlr_output_state_set_enabled(&pending, true);
	struct wlr_output_mode *preferred = wlr_output_preferred_mode(output);
	if (preferred != NULL) {
		wlr_output_state_set_mode(&pending, preferred);
	}
	if (!wm_bridge_output_configure_swapchain(state, &pending)) {
		wlr_output_state_finish(&pending);
		return;
	}
	if (!wlr_output_commit_state(output, &pending)) {
		wm_log_c(WM_LOG_C_ERROR, "output", "failed to enable output %s",
			wm_bridge_output_name(output));
	} else {
		wm_log_c(WM_LOG_C_DEBUG, "output", "enabled output %s",
			wm_bridge_output_name(output));
	}
	wlr_output_state_finish(&pending);
}

static void wm_bridge_output_fill_info(const WmBridgeOutput *state,
		WmOutputInfo *info) {
	struct wlr_output *output = state->output;
	*info = (WmOutputInfo){0};
	info->id = state->id;
	info->name[0] = '\0';
	if (output->name != NULL) {
		snprintf(info->name, sizeof(info->name), "%s", output->name);
	}
	int width = 0;
	int height = 0;
	wlr_output_effective_resolution(output, &width, &height);
	info->width = width > 0 ? (uint32_t)width : 0u;
	info->height = height > 0 ? (uint32_t)height : 0u;
	info->scale = output->scale > 0.0f ? output->scale : 1.0f;
	info->transform = (uint32_t)output->transform;
}

bool wlr_bridge_output_get_info(WlrBridge *bridge, WmOutputId id,
		WmOutputInfo *info) {
	if (bridge == NULL || info == NULL) {
		return false;
	}
	void *value = NULL;
	if (!wm_id_table_validate(&bridge->output_ids, id, &value) ||
			value == NULL) {
		return false;
	}
	const WmBridgeOutput *state = value;
	if (state->output == NULL) {
		return false;
	}
	wm_bridge_output_fill_info(state, info);
	return true;
}

typedef struct WmOutputFrameTimer {
	struct wl_event_source *timer;
	WlrBridge *bridge;
	WmOutputId id;
	bool armed;
	struct WmOutputFrameTimer *next;
} WmOutputFrameTimer;

static WmOutputFrameTimer *wm_frame_timers = NULL;

static uint32_t wm_bridge_output_frame_interval_ms(
		const struct wlr_output *output) {
	int32_t refresh_mhz = output != NULL ? output->refresh : 0;
	if (refresh_mhz <= 0) {
		refresh_mhz = 60000;
	}
	uint32_t interval_ms =
		(uint32_t)((1000000LL + refresh_mhz - 1) / refresh_mhz);
	if (interval_ms == 0u) {
		interval_ms = 1u;
	}
	return interval_ms;
}

static int wm_bridge_handle_output_frame_timer(void *data) {
	WmOutputFrameTimer *entry = data;
	if (entry == NULL || entry->bridge == NULL) {
		return 0;
	}
	entry->armed = false;
	void *value = NULL;
	if (!wm_id_table_validate(&entry->bridge->output_ids, entry->id,
			&value) || value == NULL) {
		return 0;
	}
	WmBridgeOutput *state = value;
	if (state->output != NULL) {
		wlr_output_schedule_frame(state->output);
	}
	return 0;
}

static void wm_bridge_output_frame_timer_remove(WlrBridge *bridge,
		WmOutputId id) {
	WmOutputFrameTimer **link = &wm_frame_timers;
	while (*link != NULL) {
		WmOutputFrameTimer *entry = *link;
		if (entry->bridge == bridge && entry->id == id) {
			*link = entry->next;
			if (entry->timer != NULL) {
				wl_event_source_remove(entry->timer);
			}
			free(entry);
			return;
		}
		link = &entry->next;
	}
}

static bool wm_bridge_output_frame_timer_arm(WlrBridge *bridge,
		WmOutputId id, uint32_t interval_ms) {
	if (bridge->event_loop == NULL) {
		return false;
	}
	WmOutputFrameTimer *entry = wm_frame_timers;
	while (entry != NULL) {
		if (entry->bridge == bridge && entry->id == id) {
			break;
		}
		entry = entry->next;
	}
	if (entry == NULL) {
		entry = calloc(1, sizeof(*entry));
		if (entry == NULL) {
			return false;
		}
		entry->bridge = bridge;
		entry->id = id;
		entry->timer = wl_event_loop_add_timer(bridge->event_loop,
			wm_bridge_handle_output_frame_timer, entry);
		if (entry->timer == NULL) {
			free(entry);
			return false;
		}
		entry->next = wm_frame_timers;
		wm_frame_timers = entry;
	}
	if (entry->armed) {
		return true;
	}
	if (wl_event_source_timer_update(entry->timer,
			(int32_t)interval_ms) != 0) {
		return false;
	}
	entry->armed = true;
	return true;
}

bool wlr_bridge_output_schedule_frame(WlrBridge *bridge, WmOutputId id) {
	if (bridge == NULL) {
		return false;
	}
	void *value = NULL;
	if (!wm_id_table_validate(&bridge->output_ids, id, &value) ||
			value == NULL) {
		return false;
	}
	WmBridgeOutput *state = value;
	if (state->output == NULL) {
		return false;
	}
	return wm_bridge_output_frame_timer_arm(bridge, id,
		wm_bridge_output_frame_interval_ms(state->output));
}

WmBridgeOutput *wm_bridge_output_from_id(WlrBridge *bridge, WmOutputId id) {
	if (bridge == NULL) {
		return NULL;
	}
	void *value = NULL;
	if (!wm_id_table_validate(&bridge->output_ids, id, &value) ||
			value == NULL) {
		return NULL;
	}
	WmBridgeOutput *state = value;
	if (state->output == NULL) {
		return NULL;
	}
	return state;
}

static WmBridgeOutput *wm_bridge_output_lookup(WlrBridge *bridge,
		WmOutputId id, const char *what) {
	if (bridge == NULL) {
		return NULL;
	}
	WmBridgeOutput *state = wm_bridge_output_from_id(bridge, id);
	if (state == NULL) {
		wm_log_c(WM_LOG_C_WARN, "output",
			"ignoring %s request for unknown output %" PRIu64, what, id);
	}
	return state;
}

static bool wm_bridge_output_commit_request(WmBridgeOutput *state,
		struct wlr_output_state *pending, const char *what) {
	struct wlr_output *output = state->output;
	bool ok = false;
	if (!wlr_output_test_state(output, pending)) {
		wm_log_c(WM_LOG_C_WARN, "output",
			"rejected %s request on %s", what,
			wm_bridge_output_name(output));
		goto out;
	}
	if (!wm_bridge_output_configure_swapchain(state, pending)) {
		wm_log_c(WM_LOG_C_WARN, "output",
			"cannot apply %s request on %s: swapchain configure failed",
			what, wm_bridge_output_name(output));
		goto out;
	}
	if (!wlr_output_commit_state(output, pending)) {
		wm_log_c(WM_LOG_C_WARN, "output", "failed to apply %s request on %s",
			what, wm_bridge_output_name(output));
		if (!wm_bridge_output_configure_swapchain(state, NULL)) {
			wm_log_c(WM_LOG_C_WARN, "output",
				"failed to restore swapchain after %s request on %s",
				what, wm_bridge_output_name(output));
		}
		goto out;
	}
	ok = true;
out:
	wlr_output_state_finish(pending);
	return ok;
}

static bool wm_bridge_output_effective_valid(int32_t width, int32_t height,
		enum wl_output_transform transform, float scale) {
	if (width <= 0 || height <= 0) {
		return false;
	}
	if (!isfinite(scale) || scale < WM_OUTPUT_SCALE_MIN ||
			scale > WM_OUTPUT_SCALE_MAX) {
		return false;
	}
	int64_t transformed_width = (transform & 1) != 0 ? height : width;
	int64_t transformed_height = (transform & 1) != 0 ? width : height;
	double effective_width = (double)transformed_width / (double)scale;
	double effective_height = (double)transformed_height / (double)scale;
	return effective_width >= 1.0 && effective_height >= 1.0 &&
		effective_width <= (double)INT32_MAX &&
		effective_height <= (double)INT32_MAX;
}

bool wlr_bridge_output_set_scale(WlrBridge *bridge, WmOutputId id,
		float scale) {
	if (bridge == NULL) {
		return false;
	}
	if (!isfinite(scale) || scale < WM_OUTPUT_SCALE_MIN ||
			scale > WM_OUTPUT_SCALE_MAX) {
		wm_log_c(WM_LOG_C_WARN, "output",
			"invalid scale request %g (allowed %g..%g)",
			scale, (double)WM_OUTPUT_SCALE_MIN,
			(double)WM_OUTPUT_SCALE_MAX);
		return false;
	}
	WmBridgeOutput *state = wm_bridge_output_lookup(bridge, id, "scale");
	if (state == NULL) {
		return false;
	}
	if (!wm_bridge_output_effective_valid(state->output->width,
			state->output->height, state->output->transform, scale)) {
		wm_log_c(WM_LOG_C_WARN, "output",
			"invalid scale request %g on %s: effective resolution out of range",
			scale, wm_bridge_output_name(state->output));
		return false;
	}
	struct wlr_output_state pending;
	wlr_output_state_init(&pending);
	wlr_output_state_set_scale(&pending, scale);
	bool ok = wm_bridge_output_commit_request(state, &pending, "scale");
	if (ok) {
		wm_log_c(WM_LOG_C_DEBUG, "output", "set scale %g on %s", scale,
			wm_bridge_output_name(state->output));
	}
	return ok;
}

bool wlr_bridge_output_set_transform(WlrBridge *bridge, WmOutputId id,
		uint32_t transform) {
	if (bridge == NULL) {
		return false;
	}
	if (transform > (uint32_t)WL_OUTPUT_TRANSFORM_FLIPPED_270) {
		wm_log_c(WM_LOG_C_WARN, "output",
			"invalid transform request %u", transform);
		return false;
	}
	WmBridgeOutput *state = wm_bridge_output_lookup(bridge, id, "transform");
	if (state == NULL) {
		return false;
	}
	struct wlr_output_state pending;
	wlr_output_state_init(&pending);
	wlr_output_state_set_transform(&pending,
		(enum wl_output_transform)transform);
	bool ok = wm_bridge_output_commit_request(state, &pending, "transform");
	if (ok) {
		wm_log_c(WM_LOG_C_DEBUG, "output", "set transform %u on %s",
			transform, wm_bridge_output_name(state->output));
	}
	return ok;
}

static struct wlr_output_mode *wm_bridge_output_find_mode(
		struct wlr_output *output, int32_t width, int32_t height,
		int32_t refresh) {
	struct wlr_output_mode *match = NULL;
	struct wlr_output_mode *mode;
	wl_list_for_each(mode, &output->modes, link) {
		if (mode->width != width || mode->height != height) {
			continue;
		}
		if (refresh == 0) {
			if (match == NULL || mode->preferred) {
				match = mode;
			}
			if (mode->preferred) {
				break;
			}
			continue;
		}
		if (mode->refresh == refresh) {
			match = mode;
			break;
		}
	}
	return match;
}

bool wlr_bridge_output_set_mode(WlrBridge *bridge, WmOutputId id,
		uint32_t width, uint32_t height, uint32_t refresh_mhz) {
	if (bridge == NULL) {
		return false;
	}
	if (width == 0u || height == 0u ||
			width > WM_OUTPUT_MAX_MODE_DIMENSION ||
			height > WM_OUTPUT_MAX_MODE_DIMENSION ||
			refresh_mhz > (uint32_t)INT32_MAX) {
		wm_log_c(WM_LOG_C_WARN, "output",
			"invalid mode request %ux%u@%u mHz",
			width, height, refresh_mhz);
		return false;
	}
	WmBridgeOutput *state = wm_bridge_output_lookup(bridge, id, "mode");
	if (state == NULL) {
		return false;
	}
	if (!wm_bridge_output_effective_valid((int32_t)width, (int32_t)height,
			state->output->transform, state->output->scale)) {
		wm_log_c(WM_LOG_C_WARN, "output",
			"invalid mode request %ux%u on %s: effective resolution out of range",
			width, height, wm_bridge_output_name(state->output));
		return false;
	}
	struct wlr_output_state pending;
	wlr_output_state_init(&pending);
	struct wlr_output_mode *mode = wm_bridge_output_find_mode(state->output,
		(int32_t)width, (int32_t)height, (int32_t)refresh_mhz);
	if (mode != NULL) {
		wlr_output_state_set_mode(&pending, mode);
	} else {
		wlr_output_state_set_custom_mode(&pending, (int32_t)width,
			(int32_t)height, (int32_t)refresh_mhz);
	}
	bool ok = wm_bridge_output_commit_request(state, &pending, "mode");
	if (ok) {
		wm_log_c(WM_LOG_C_DEBUG, "output",
			"set mode %ux%u@%u mHz on %s", width, height, refresh_mhz,
			wm_bridge_output_name(state->output));
	}
	return ok;
}

bool wlr_bridge_output_remove(WlrBridge *bridge, WmOutputId id) {
	if (bridge == NULL) {
		return false;
	}
	void *value = NULL;
	if (!wm_id_table_validate(&bridge->output_ids, id, &value) ||
			value == NULL) {
		wm_log_c(WM_LOG_C_WARN, "output",
			"ignoring remove request for unknown output %" PRIu64, id);
		return false;
	}
	WmBridgeOutput *state = value;
	if (state->output == NULL) {
		return false;
	}
	struct wlr_output *output = state->output;
	wm_log_c(WM_LOG_C_DEBUG, "output", "removing output %s",
		wm_bridge_output_name(output));
	wlr_output_destroy(output);
	return true;
}

static void wm_bridge_output_fill_event(const WmBridgeOutput *state,
		WmOutputEvent *event) {
	struct wlr_output *output = state->output;
	*event = (WmOutputEvent){0};
	event->id = state->id;
	event->name[0] = '\0';
	if (output->name != NULL) {
		snprintf(event->name, sizeof(event->name), "%s", output->name);
	}
	event->x = 0;
	event->y = 0;
	WlrBridge *bridge = state->bridge;
	if (bridge != NULL && bridge->output_layout != NULL) {
		struct wlr_output_layout_output *layout_output =
			wlr_output_layout_get(bridge->output_layout, output);
		if (layout_output != NULL) {
			event->x = layout_output->x;
			event->y = layout_output->y;
		}
	}
	event->width = output->width > 0 ? (uint32_t)output->width : 0u;
	event->height = output->height > 0 ? (uint32_t)output->height : 0u;
	event->scale = 1;
	if (isfinite(output->scale) && output->scale > 0.0f) {
		double rounded = (double)output->scale + 0.5;
		if (rounded >= (double)INT32_MAX) {
			event->scale = INT32_MAX;
		} else if (rounded >= 1.0) {
			event->scale = (int32_t)rounded;
		}
	}
	event->transform = (uint32_t)output->transform;
}

static void wm_bridge_output_detach(WmBridgeOutput *state) {
	wm_bridge_output_frame_timer_remove(state->bridge, state->id);
	WM_LISTENER_DETACH(&state->frame);
	WM_LISTENER_DETACH(&state->request_state);
	WM_LISTENER_DETACH(&state->destroy);
	wl_list_remove(&state->link);
	wl_list_init(&state->link);
}

WM_LISTENER_CALLBACK(wm_bridge_handle_output_frame) {
	(void)data;
	WmBridgeOutput *state = wl_container_of(listener, state, frame);
	WlrBridge *bridge = state->bridge;
	WmOutputEvent event;
	wm_bridge_output_fill_event(state, &event);
	WM_BRIDGE_EMIT_POD(bridge, WM_EVENT_OUTPUT_FRAME, state->id, event);
}

WM_LISTENER_CALLBACK(wm_bridge_handle_output_request_state) {
	WmBridgeOutput *state = wl_container_of(listener, state, request_state);
	struct wlr_output_event_request_state *event = data;
	if (state == NULL || event == NULL || event->state == NULL ||
			event->output == NULL) {
		return;
	}
	uint32_t geometry_changed = event->state->committed &
		(WLR_OUTPUT_STATE_MODE | WLR_OUTPUT_STATE_SCALE |
		 WLR_OUTPUT_STATE_TRANSFORM);
	if (geometry_changed != 0 &&
			!wm_bridge_output_configure_swapchain(state, event->state)) {
		wm_log_c(WM_LOG_C_WARN, "output",
			"not applying requested state on %s: swapchain configure failed",
			wm_bridge_output_name(event->output));
		return;
	}
	if (!wlr_output_commit_state(event->output, event->state)) {
		wm_log_c(WM_LOG_C_WARN, "output",
			"failed to apply requested state on %s",
			wm_bridge_output_name(event->output));
		if (geometry_changed != 0) {
			wm_bridge_output_configure_swapchain(state, NULL);
		}
	}
}

WM_LISTENER_CALLBACK(wm_bridge_handle_output_destroy) {
	(void)data;
	WmBridgeOutput *state = wl_container_of(listener, state, destroy);
	WlrBridge *bridge = state->bridge;
	WmOutputEvent event;
	wm_bridge_output_fill_event(state, &event);
	wm_id_table_free(&bridge->output_ids, state->id);
	wm_bridge_output_destroy_swapchain(state);
	WM_BRIDGE_EMIT_POD(bridge, WM_EVENT_OUTPUT_REMOVED, state->id, event);
	wm_bridge_output_detach(state);
	free(state);
}

static WmBridgeOutput *wm_bridge_output_create(WlrBridge *bridge,
		struct wlr_output *output) {
	WmBridgeOutput *state = calloc(1, sizeof(*state));
	if (state == NULL) {
		return NULL;
	}
	state->bridge = bridge;
	state->output = output;
	wl_list_init(&state->link);
	if (!wm_id_table_alloc(&bridge->output_ids, state, &state->id)) {
		free(state);
		return NULL;
	}
	wl_list_insert(bridge->outputs.prev, &state->link);
	WM_LISTENER_ATTACH(&state->frame, &output->events.frame,
		wm_bridge_handle_output_frame);
	WM_LISTENER_ATTACH(&state->request_state, &output->events.request_state,
		wm_bridge_handle_output_request_state);
	WM_LISTENER_ATTACH(&state->destroy, &output->events.destroy,
		wm_bridge_handle_output_destroy);
	return state;
}

WM_LISTENER_CALLBACK(wm_bridge_handle_new_output) {
	WlrBridge *bridge = WM_LISTENER_CONTAINER(listener, new_output);
	struct wlr_output *output = data;
	if (bridge == NULL || output == NULL) {
		return;
	}
	const char *name = output->name != NULL ? output->name : "<unnamed>";
	if (bridge->output_layout == NULL) {
		wm_log_c(WM_LOG_C_ERROR, "output",
			"missing output layout for output %s", name);
		return;
	}
	if (!wlr_output_init_render(output, bridge->allocator, bridge->renderer)) {
		wm_log_c(WM_LOG_C_ERROR, "output",
			"failed to initialize render for output %s", name);
		return;
	}
	WmBridgeOutput *state = wm_bridge_output_create(bridge, output);
	if (state == NULL) {
		wm_log_c(WM_LOG_C_ERROR, "output",
			"failed to register output %s", name);
		return;
	}
	if (wlr_output_layout_add_auto(bridge->output_layout, output) == NULL) {
		wm_log_c(WM_LOG_C_ERROR, "output",
			"failed to add output %s to layout", name);
		wm_id_table_free(&bridge->output_ids, state->id);
		wm_bridge_output_destroy_swapchain(state);
		wm_bridge_output_detach(state);
		free(state);
		return;
	}
	wm_log_c(WM_LOG_C_DEBUG, "output", "new output: %s", name);
	wm_bridge_output_enable_commit(state);
	WmOutputEvent event;
	wm_bridge_output_fill_event(state, &event);
	WM_BRIDGE_EMIT_POD(bridge, WM_EVENT_OUTPUT_ADDED, state->id, event);
}

bool wm_bridge_output_init(WlrBridge *bridge) {
	if (bridge == NULL || bridge->backend == NULL || bridge->display == NULL) {
		return false;
	}
	if (bridge->output_layout != NULL) {
		return false;
	}
	struct wlr_output_layout *layout =
		wlr_output_layout_create(bridge->display);
	if (layout == NULL) {
		wm_log_c(WM_LOG_C_ERROR, "output",
			"failed to create output layout");
		return false;
	}
	bridge->output_layout = layout;
	struct wlr_xdg_output_manager_v1 *xdg_output_manager =
		wlr_xdg_output_manager_v1_create(bridge->display, layout);
	if (xdg_output_manager == NULL) {
		wm_log_c(WM_LOG_C_ERROR, "output",
			"failed to create xdg output manager global");
		wlr_output_layout_destroy(layout);
		bridge->output_layout = NULL;
		return false;
	}
	bridge->xdg_output_manager = xdg_output_manager;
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
	if (bridge->output_layout != NULL) {
		wlr_output_layout_destroy(bridge->output_layout);
		bridge->output_layout = NULL;
	}
	bridge->xdg_output_manager = NULL;
	WmBridgeOutput *state;
	WmBridgeOutput *tmp;
	wl_list_for_each_safe(state, tmp, &bridge->outputs, link) {
		wm_id_table_free(&bridge->output_ids, state->id);
		wm_bridge_output_destroy_swapchain(state);
		wm_bridge_output_detach(state);
		free(state);
	}
}

#define _POSIX_C_SOURCE 200809L

#include "bridge_internal.h"

#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <wayland-server-core.h>
#include <wlr/backend.h>
#include <wlr/util/log.h>

#include "wm/util/log_c.h"

#define WM_ID_TABLE_INITIAL_CAPACITY 16u
#define WM_LOG_BUFFER_BYTES 1024

static bool wm_wlr_log_installed = false;

static void wm_wlr_log_handler(enum wlr_log_importance importance,
		const char *fmt, va_list args) {
	char buffer[WM_LOG_BUFFER_BYTES];
	buffer[0] = '\0';
	if (fmt != NULL) {
		va_list copy;
		va_copy(copy, args);
		int written = vsnprintf(buffer, sizeof(buffer), fmt, copy);
		va_end(copy);
		if (written < 0) {
			buffer[0] = '\0';
		}
	}

	int level = WM_LOG_C_INFO;
	switch (importance) {
	case WLR_SILENT:
		level = WM_LOG_C_TRACE;
		break;
	case WLR_ERROR:
		level = WM_LOG_C_ERROR;
		break;
	case WLR_INFO:
		level = WM_LOG_C_INFO;
		break;
	case WLR_DEBUG:
		level = WM_LOG_C_DEBUG;
		break;
	default:
		level = WM_LOG_C_INFO;
		break;
	}
	wm_log_c(level, "wlr", "%s", buffer);
}

static void wm_bridge_install_log(void) {
	if (!wm_wlr_log_installed) {
		wlr_log_init(WLR_DEBUG, wm_wlr_log_handler);
		wm_wlr_log_installed = true;
	}
}

struct wl_event_loop *wm_bridge_event_loop(WlrBridge *bridge) {
	return bridge != NULL ? bridge->event_loop : NULL;
}

struct wl_display *wm_bridge_display(WlrBridge *bridge) {
	return bridge != NULL ? bridge->display : NULL;
}

_Static_assert(sizeof(WmOutputEvent) <= WM_BRIDGE_POD_MAX_SIZE,
	"WmOutputEvent exceeds WM_BRIDGE_POD_MAX_SIZE");
_Static_assert(sizeof(WmSurfaceEvent) <= WM_BRIDGE_POD_MAX_SIZE,
	"WmSurfaceEvent exceeds WM_BRIDGE_POD_MAX_SIZE");
_Static_assert(sizeof(WmKeyEvent) <= WM_BRIDGE_POD_MAX_SIZE,
	"WmKeyEvent exceeds WM_BRIDGE_POD_MAX_SIZE");
_Static_assert(sizeof(WmModifiersEvent) <= WM_BRIDGE_POD_MAX_SIZE,
	"WmModifiersEvent exceeds WM_BRIDGE_POD_MAX_SIZE");
_Static_assert(sizeof(WmPointerMotionEvent) <= WM_BRIDGE_POD_MAX_SIZE,
	"WmPointerMotionEvent exceeds WM_BRIDGE_POD_MAX_SIZE");
_Static_assert(sizeof(WmPointerButtonEvent) <= WM_BRIDGE_POD_MAX_SIZE,
	"WmPointerButtonEvent exceeds WM_BRIDGE_POD_MAX_SIZE");
_Static_assert(sizeof(WmPointerAxisEvent) <= WM_BRIDGE_POD_MAX_SIZE,
	"WmPointerAxisEvent exceeds WM_BRIDGE_POD_MAX_SIZE");

void wm_bridge_emit_pod(WlrBridge *bridge, WmEventType type, uint64_t id,
		const void *payload, size_t payload_size) {
	if (bridge == NULL || bridge->event_fn == NULL || payload == NULL) {
		return;
	}
	if (payload_size == 0 || payload_size > WM_BRIDGE_POD_MAX_SIZE) {
		return;
	}
	union {
		max_align_t alignment;
		unsigned char bytes[WM_BRIDGE_POD_MAX_SIZE];
	} copy;
	memcpy(copy.bytes, payload, payload_size);
	bridge->event_fn(bridge->userdata, (uint32_t)type, id, copy.bytes);
}

WlrBridge *wlr_bridge_create(WmEventFn fn, void *userdata) {
	wm_bridge_install_log();
	WlrBridge *bridge = calloc(1, sizeof(*bridge));
	if (bridge == NULL) {
		return NULL;
	}
	wl_list_init(&bridge->outputs);
	wl_list_init(&bridge->surfaces);
	wl_list_init(&bridge->toplevels);
	wl_list_init(&bridge->layers);
	wl_list_init(&bridge->seat_devices);
	wm_id_table_init(&bridge->output_ids);
	wm_id_table_init(&bridge->surface_ids);
	bridge->display = wl_display_create();
	if (bridge->display == NULL) {
		wlr_bridge_destroy(bridge);
		return NULL;
	}
	bridge->event_loop = wl_display_get_event_loop(bridge->display);
	if (bridge->event_loop == NULL) {
		wlr_bridge_destroy(bridge);
		return NULL;
	}
	bridge->event_fn = fn;
	bridge->userdata = userdata;
	if (!wm_bridge_backend_init(bridge)) {
		wlr_bridge_destroy(bridge);
		return NULL;
	}
	if (!wm_bridge_renderer_init(bridge)) {
		wlr_bridge_destroy(bridge);
		return NULL;
	}
	if (!wm_bridge_core_init(bridge)) {
		wlr_bridge_destroy(bridge);
		return NULL;
	}
	if (!wm_bridge_surface_init(bridge)) {
		wlr_bridge_destroy(bridge);
		return NULL;
	}
	if (!wm_bridge_xdg_shell_init(bridge)) {
		wlr_bridge_destroy(bridge);
		return NULL;
	}
	if (!wm_bridge_layer_shell_init(bridge)) {
		wlr_bridge_destroy(bridge);
		return NULL;
	}
	if (!wm_bridge_screencopy_init(bridge)) {
		wlr_bridge_destroy(bridge);
		return NULL;
	}
	if (!wm_bridge_cursor_init(bridge)) {
		wlr_bridge_destroy(bridge);
		return NULL;
	}
	if (!wm_bridge_seat_init(bridge)) {
		wlr_bridge_destroy(bridge);
		return NULL;
	}
	if (!wm_bridge_input_init(bridge)) {
		wlr_bridge_destroy(bridge);
		return NULL;
	}
	return bridge;
}

void wlr_bridge_set_pre_destroy_hook(WlrBridge *bridge, WmPreDestroyFn fn,
		void *userdata) {
	if (bridge == NULL) {
		return;
	}
	bridge->pre_destroy_fn = fn;
	bridge->pre_destroy_userdata = fn != NULL ? userdata : NULL;
}

bool wlr_bridge_set_socket_name(WlrBridge *bridge, const char *name) {
	if (bridge == NULL) {
		return false;
	}
	if (bridge->started) {
		return false;
	}
	if (name == NULL || name[0] == '\0') {
		bridge->socket_name[0] = '\0';
		return true;
	}
	size_t length = strlen(name);
	if (length >= sizeof(bridge->socket_name)) {
		wm_log_c(WM_LOG_C_ERROR, "bridge",
			"wayland socket name too long (max %zu chars)",
			sizeof(bridge->socket_name) - 1u);
		return false;
	}
	memcpy(bridge->socket_name, name, length + 1u);
	return true;
}

static int wm_bridge_handle_signal(int signal_number, void *data) {
	WlrBridge *bridge = data;
	if (bridge == NULL || bridge->display == NULL) {
		return 0;
	}
	wm_log_c(WM_LOG_C_DEBUG, "bridge", "received signal %d, terminating",
		signal_number);
	wl_display_terminate(bridge->display);
	return 0;
}

static bool wm_bridge_signals_init(WlrBridge *bridge) {
	if (bridge == NULL || bridge->event_loop == NULL) {
		return false;
	}
	bridge->sigint_source = wl_event_loop_add_signal(bridge->event_loop,
		SIGINT, wm_bridge_handle_signal, bridge);
	if (bridge->sigint_source == NULL) {
		wm_log_c(WM_LOG_C_ERROR, "bridge",
			"failed to add SIGINT event source");
		return false;
	}
	bridge->sigterm_source = wl_event_loop_add_signal(bridge->event_loop,
		SIGTERM, wm_bridge_handle_signal, bridge);
	if (bridge->sigterm_source == NULL) {
		wm_log_c(WM_LOG_C_ERROR, "bridge",
			"failed to add SIGTERM event source");
		wl_event_source_remove(bridge->sigint_source);
		bridge->sigint_source = NULL;
		return false;
	}
	return true;
}

static void wm_bridge_signals_finish(WlrBridge *bridge) {
	if (bridge == NULL) {
		return;
	}
	if (bridge->sigint_source != NULL) {
		wl_event_source_remove(bridge->sigint_source);
		bridge->sigint_source = NULL;
	}
	if (bridge->sigterm_source != NULL) {
		wl_event_source_remove(bridge->sigterm_source);
		bridge->sigterm_source = NULL;
	}
}

bool wlr_bridge_start(WlrBridge *bridge) {
	if (bridge == NULL || bridge->display == NULL ||
			bridge->backend == NULL) {
		wm_log_c(WM_LOG_C_ERROR, "bridge",
			"start requires bridge, display and backend");
		return false;
	}
	if (bridge->started) {
		return true;
	}

	const char *socket_name = NULL;
	if (bridge->socket_name[0] != '\0') {
		if (wl_display_add_socket(bridge->display, bridge->socket_name) != 0) {
			wm_log_c(WM_LOG_C_ERROR, "bridge",
				"failed to add wayland socket '%s'",
				bridge->socket_name);
			return false;
		}
		socket_name = bridge->socket_name;
	} else {
		socket_name = wl_display_add_socket_auto(bridge->display);
		if (socket_name == NULL) {
			wm_log_c(WM_LOG_C_ERROR, "bridge",
				"failed to add automatic wayland socket");
			return false;
		}
	}

	if (!wlr_backend_start(bridge->backend)) {
		wm_log_c(WM_LOG_C_ERROR, "bridge",
			"failed to start backend");
		return false;
	}

	if (setenv("WAYLAND_DISPLAY", socket_name, 1) != 0) {
		wm_log_c(WM_LOG_C_ERROR, "bridge",
			"failed to export WAYLAND_DISPLAY for socket '%s'",
			socket_name);
		return false;
	}

	if (!wm_bridge_signals_init(bridge)) {
		return false;
	}

	bridge->started = true;
	wm_log_c(WM_LOG_C_DEBUG, "bridge",
		"started with wayland socket '%s'", socket_name);
	return true;
}

int wlr_bridge_run(WlrBridge *bridge) {
	if (bridge == NULL || bridge->display == NULL) {
		wm_log_c(WM_LOG_C_ERROR, "bridge",
			"run requires bridge and display");
		return -1;
	}
	if (!bridge->started) {
		wm_log_c(WM_LOG_C_ERROR, "bridge",
			"run requires a started bridge");
		return -1;
	}
	wm_log_c(WM_LOG_C_DEBUG, "bridge", "entering event loop");
	wl_display_run(bridge->display);
	wm_log_c(WM_LOG_C_DEBUG, "bridge", "event loop exited");
	return 0;
}

void wlr_bridge_terminate(WlrBridge *bridge) {
	if (bridge == NULL || bridge->display == NULL) {
		return;
	}
	wl_display_terminate(bridge->display);
}

void wlr_bridge_destroy(WlrBridge *bridge) {
	if (bridge == NULL || bridge->destroying) {
		return;
	}
	bridge->destroying = true;

	wm_bridge_signals_finish(bridge);

	WmPreDestroyFn pre_destroy_fn = bridge->pre_destroy_fn;
	void *pre_destroy_userdata = bridge->pre_destroy_userdata;
	bridge->pre_destroy_fn = NULL;
	bridge->pre_destroy_userdata = NULL;
	if (pre_destroy_fn != NULL) {
		pre_destroy_fn(pre_destroy_userdata);
	}

	bridge->event_fn = NULL;
	bridge->userdata = NULL;

	wm_bridge_screencopy_finish(bridge);
	wm_bridge_layer_shell_finish(bridge);
	wm_bridge_xdg_shell_finish(bridge);
	wm_bridge_surface_finish(bridge);
	if (bridge->display != NULL) {
		wl_display_destroy_clients(bridge->display);
	}
	wm_bridge_cursor_finish(bridge);
	wm_bridge_core_finish(bridge);
	wm_bridge_input_finish(bridge);
	wm_bridge_seat_finish(bridge);
	wm_bridge_renderer_finish(bridge);
	wm_bridge_backend_finish(bridge);
	wm_id_table_destroy(&bridge->output_ids);
	wm_id_table_destroy(&bridge->surface_ids);
	if (bridge->display != NULL) {
		wl_display_destroy(bridge->display);
		bridge->display = NULL;
	}
	bridge->event_loop = NULL;
	free(bridge);
}

void wm_id_table_init(WmIdTable *table) {
	if (table == NULL) {
		return;
	}
	table->values = NULL;
	table->generations = NULL;
	table->used = NULL;
	table->capacity = 0;
	table->count = 0;
}

void wm_id_table_destroy(WmIdTable *table) {
	if (table == NULL) {
		return;
	}
	free(table->values);
	free(table->generations);
	free(table->used);
	wm_id_table_init(table);
}

static bool wm_id_table_grow(WmIdTable *table) {
	uint32_t new_capacity = table->capacity == 0
		? WM_ID_TABLE_INITIAL_CAPACITY
		: table->capacity;
	while (new_capacity == table->capacity) {
		if (new_capacity > UINT32_MAX / 2u) {
			return false;
		}
		new_capacity *= 2u;
	}
#if SIZE_MAX <= UINT32_MAX
	if (new_capacity > SIZE_MAX / sizeof(void *) ||
			new_capacity > SIZE_MAX / sizeof(uint32_t) ||
			new_capacity > SIZE_MAX / sizeof(bool)) {
		return false;
	}
#endif
	void **new_values = calloc(new_capacity, sizeof(void *));
	uint32_t *new_generations = calloc(new_capacity, sizeof(uint32_t));
	bool *new_used = calloc(new_capacity, sizeof(bool));
	if (new_values == NULL || new_generations == NULL || new_used == NULL) {
		free(new_values);
		free(new_generations);
		free(new_used);
		return false;
	}
	if (table->capacity > 0) {
		memcpy(new_values, table->values, table->capacity * sizeof(void *));
		memcpy(new_generations, table->generations,
			table->capacity * sizeof(uint32_t));
		memcpy(new_used, table->used, table->capacity * sizeof(bool));
	}
	free(table->values);
	free(table->generations);
	free(table->used);
	table->values = new_values;
	table->generations = new_generations;
	table->used = new_used;
	table->capacity = new_capacity;
	return true;
}

bool wm_id_table_alloc(WmIdTable *table, void *value, uint64_t *out_id) {
	if (table == NULL || out_id == NULL) {
		return false;
	}
	uint32_t index = table->capacity;
	for (uint32_t i = 0; i < table->capacity; i++) {
		if (!table->used[i]) {
			index = i;
			break;
		}
	}
	if (index == table->capacity) {
		uint32_t old_capacity = table->capacity;
		if (!wm_id_table_grow(table)) {
			return false;
		}
		index = old_capacity;
	}
	if (table->generations[index] == 0) {
		table->generations[index] = 1;
	}
	table->values[index] = value;
	table->used[index] = true;
	table->count++;
	uint64_t generation = table->generations[index];
	*out_id = (generation << 32) | (uint64_t)(index + 1u);
	return true;
}

bool wm_id_table_free(WmIdTable *table, uint64_t id) {
	if (table == NULL) {
		return false;
	}
	uint32_t slot = (uint32_t)(id & 0xffffffffu);
	uint32_t generation = (uint32_t)(id >> 32);
	if (slot == 0 || slot > table->capacity || generation == 0) {
		return false;
	}
	uint32_t index = slot - 1u;
	if (!table->used[index] || table->generations[index] != generation) {
		return false;
	}
	uint32_t next = table->generations[index] + 1u;
	if (next == 0) {
		next = 1;
	}
	table->generations[index] = next;
	table->values[index] = NULL;
	table->used[index] = false;
	table->count--;
	return true;
}

bool wm_id_table_validate(const WmIdTable *table, uint64_t id,
		void **out_value) {
	if (table == NULL) {
		return false;
	}
	uint32_t slot = (uint32_t)(id & 0xffffffffu);
	uint32_t generation = (uint32_t)(id >> 32);
	if (slot == 0 || slot > table->capacity || generation == 0) {
		return false;
	}
	uint32_t index = slot - 1u;
	if (!table->used[index] || table->generations[index] != generation) {
		return false;
	}
	if (out_value != NULL) {
		*out_value = table->values[index];
	}
	return true;
}

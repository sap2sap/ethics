#include "bridge_internal.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <wayland-server-core.h>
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
	bridge->display = wl_display_create();
	if (bridge->display == NULL) {
		free(bridge);
		return NULL;
	}
	bridge->event_loop = wl_display_get_event_loop(bridge->display);
	if (bridge->event_loop == NULL) {
		wl_display_destroy(bridge->display);
		free(bridge);
		return NULL;
	}
	bridge->event_fn = fn;
	bridge->userdata = userdata;
	if (!wm_bridge_backend_init(bridge)) {
		wm_bridge_backend_finish(bridge);
		wl_display_destroy(bridge->display);
		free(bridge);
		return NULL;
	}
	if (!wm_bridge_renderer_init(bridge)) {
		wm_bridge_backend_finish(bridge);
		wl_display_destroy(bridge->display);
		free(bridge);
		return NULL;
	}
	if (!wm_bridge_core_init(bridge)) {
		wm_bridge_core_finish(bridge);
		wm_bridge_renderer_finish(bridge);
		wm_bridge_backend_finish(bridge);
		wl_display_destroy(bridge->display);
		free(bridge);
		return NULL;
	}
	return bridge;
}

void wlr_bridge_destroy(WlrBridge *bridge) {
	if (bridge == NULL) {
		return;
	}
	wm_bridge_core_finish(bridge);
	wm_bridge_renderer_finish(bridge);
	wm_bridge_backend_finish(bridge);
	if (bridge->display != NULL) {
		wl_display_destroy(bridge->display);
	}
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
	if ((size_t)new_capacity > SIZE_MAX / sizeof(void *) ||
			(size_t)new_capacity > SIZE_MAX / sizeof(uint32_t) ||
			(size_t)new_capacity > SIZE_MAX / sizeof(bool)) {
		return false;
	}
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

#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "wm/platform/wlroots_bridge.h"

struct wl_display;
struct wl_event_loop;

typedef struct WmIdTable {
	void **values;
	uint32_t *generations;
	bool *used;
	uint32_t capacity;
	uint32_t count;
} WmIdTable;

struct WlrBridge {
	WmEventFn event_fn;
	void *userdata;
	struct wl_display *display;
	struct wl_event_loop *event_loop;
};

struct wl_event_loop *wm_bridge_event_loop(WlrBridge *bridge);
struct wl_display *wm_bridge_display(WlrBridge *bridge);

void wm_id_table_init(WmIdTable *table);
void wm_id_table_destroy(WmIdTable *table);
bool wm_id_table_alloc(WmIdTable *table, void *value, uint64_t *out_id);
bool wm_id_table_free(WmIdTable *table, uint64_t id);
bool wm_id_table_validate(const WmIdTable *table, uint64_t id, void **out_value);

#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "wm/platform/wlroots_bridge.h"

#include <wayland-server-core.h>

struct wlr_backend;
struct wlr_renderer;
struct wlr_session;
struct wlr_allocator;
struct wlr_compositor;
struct wlr_subcompositor;
struct wlr_data_device_manager;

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
	struct wlr_backend *backend;
	struct wlr_renderer *renderer;
	struct wlr_session *session;
	struct wlr_allocator *allocator;
	struct wlr_compositor *compositor;
	struct wlr_subcompositor *subcompositor;
	struct wlr_data_device_manager *data_device_manager;
	struct wl_listener new_output;
	struct wl_listener new_input;
};

struct wl_event_loop *wm_bridge_event_loop(WlrBridge *bridge);
struct wl_display *wm_bridge_display(WlrBridge *bridge);

bool wm_bridge_backend_init(WlrBridge *bridge);
void wm_bridge_backend_finish(WlrBridge *bridge);

bool wm_bridge_renderer_init(WlrBridge *bridge);
void wm_bridge_renderer_finish(WlrBridge *bridge);

bool wm_bridge_core_init(WlrBridge *bridge);
void wm_bridge_core_finish(WlrBridge *bridge);

void wm_id_table_init(WmIdTable *table);
void wm_id_table_destroy(WmIdTable *table);
bool wm_id_table_alloc(WmIdTable *table, void *value, uint64_t *out_id);
bool wm_id_table_free(WmIdTable *table, uint64_t id);
bool wm_id_table_validate(const WmIdTable *table, uint64_t id, void **out_value);

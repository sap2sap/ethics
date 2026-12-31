#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "wm/platform/wlroots_bridge.h"

#include <wayland-server-core.h>
#include <wlr/render/swapchain.h>

#define WM_LISTENER_CALLBACK(name) \
	static void name(struct wl_listener *listener, void *data)

#define WM_LISTENER_CONTAINER(listener_ptr, member) \
	((WlrBridge *)((char *)(listener_ptr) - offsetof(WlrBridge, member)))

#define WM_LISTENER_ATTACH(listener_ptr, signal_ptr, callback_fn) \
	do { \
		wl_list_init(&(listener_ptr)->link); \
		(listener_ptr)->notify = (callback_fn); \
		wl_signal_add((signal_ptr), (listener_ptr)); \
	} while (0)

#define WM_LISTENER_DETACH(listener_ptr) \
	do { \
		wl_list_remove(&(listener_ptr)->link); \
		wl_list_init(&(listener_ptr)->link); \
		(listener_ptr)->notify = NULL; \
	} while (0)

#define WM_BRIDGE_POD_MAX_SIZE 512u
#define WM_BRIDGE_SOCKET_NAME_MAX 128u

struct wlr_backend;
struct wlr_renderer;
struct wlr_session;
struct wlr_allocator;
struct wlr_compositor;
struct wlr_subcompositor;
struct wlr_data_device_manager;
struct wlr_primary_selection_v1_device_manager;
struct wlr_output;
struct wlr_output_layout;
struct wlr_xdg_output_manager_v1;
struct wlr_swapchain;
struct wlr_buffer;
struct wlr_seat;
struct wlr_input_device;
struct xkb_context;
struct xkb_keymap;
struct wlr_keyboard;
struct wlr_surface;
struct wlr_xdg_shell;
struct wlr_xdg_toplevel;
struct wlr_xdg_popup;
struct wlr_xdg_decoration_manager_v1;
struct wlr_xdg_toplevel_decoration_v1;
struct wlr_viewporter;
struct wlr_fractional_scale_manager_v1;
struct wlr_single_pixel_buffer_manager_v1;
struct wlr_layer_shell_v1;
struct wlr_layer_surface_v1;
struct wlr_cursor;
struct wlr_xcursor_manager;
struct wlr_cursor_shape_manager_v1;
struct wlr_screencopy_manager_v1;

typedef struct WmIdTable {
	void **values;
	uint32_t *generations;
	bool *used;
	uint32_t capacity;
	uint32_t count;
} WmIdTable;

#define WM_BRIDGE_POINTER_QUEUE_CAP 64u

typedef struct WmBridgePointerEvent {
	WmEventType type;
	union {
		WmPointerMotionEvent motion;
		WmPointerButtonEvent button;
		WmPointerAxisEvent axis;
	} payload;
} WmBridgePointerEvent;

typedef struct WmBridgeSurface {
	struct wl_list link;
	WlrBridge *bridge;
	struct wlr_surface *surface;
	uint64_t id;
	struct wl_listener commit;
	struct wl_listener destroy;
} WmBridgeSurface;

typedef struct WmBridgeToplevel {
	struct wl_list link;
	WlrBridge *bridge;
	struct wlr_xdg_toplevel *toplevel;
	struct wlr_surface *surface;
	uint64_t surface_id;
	struct wl_listener map;
	struct wl_listener unmap;
	struct wl_listener commit;
	struct wl_listener destroy;
	struct wl_listener request_move;
	struct wl_listener request_resize;
	struct wl_listener request_maximize;
	struct wl_listener request_fullscreen;
	struct wl_listener request_minimize;
	struct wl_listener set_title;
	struct wl_listener set_app_id;
} WmBridgeToplevel;

typedef struct WmBridgePopup {
	struct wl_list link;
	WlrBridge *bridge;
	struct wlr_xdg_popup *popup;
	struct wlr_surface *surface;
	uint64_t surface_id;
	uint64_t parent_id;
	struct wl_listener commit;
	struct wl_listener destroy;
	bool has_pending_unconstrain;
	int32_t pending_box_x;
	int32_t pending_box_y;
	int32_t pending_box_width;
	int32_t pending_box_height;
} WmBridgePopup;

typedef struct WmBridgeLayer {
	struct wl_list link;
	WlrBridge *bridge;
	struct wlr_layer_surface_v1 *layer_surface;
	struct wlr_surface *surface;
	uint64_t surface_id;
	struct wl_listener map;
	struct wl_listener unmap;
	struct wl_listener commit;
	struct wl_listener destroy;
} WmBridgeLayer;

typedef struct WmBridgeOutput {
	struct wl_list link;
	WlrBridge *bridge;
	struct wlr_output *output;
	struct wlr_swapchain *primary_swapchain;
	uint64_t id;
	uint32_t buffer_age;
	uint32_t frame_seq;
	struct wlr_buffer *slot_buffer[WLR_SWAPCHAIN_CAP];
	uint32_t slot_last_used[WLR_SWAPCHAIN_CAP];
	bool slot_used[WLR_SWAPCHAIN_CAP];
	bool fbo_status_logged;
	struct wl_listener frame;
	struct wl_listener request_state;
	struct wl_listener destroy;
} WmBridgeOutput;

struct WlrBridge {
	WmEventFn event_fn;
	void *userdata;
	WmPreDestroyFn pre_destroy_fn;
	void *pre_destroy_userdata;
	bool destroying;
	bool started;
	char socket_name[WM_BRIDGE_SOCKET_NAME_MAX];
	struct wl_display *display;
	struct wl_event_loop *event_loop;
	struct wlr_backend *backend;
	struct wlr_renderer *renderer;
	struct wlr_session *session;
	struct wlr_allocator *allocator;
	struct wlr_output_layout *output_layout;
	struct wlr_xdg_output_manager_v1 *xdg_output_manager;
	struct wlr_compositor *compositor;
	struct wlr_subcompositor *subcompositor;
	struct wlr_data_device_manager *data_device_manager;
	struct wlr_primary_selection_v1_device_manager *primary_selection_manager;
	struct wlr_seat *seat;
	struct wl_listener seat_request_set_cursor;
	struct wl_listener seat_request_set_selection;
	struct wl_listener seat_request_set_primary_selection;
	struct wlr_cursor *cursor;
	struct wlr_xcursor_manager *xcursor_manager;
	struct wlr_cursor_shape_manager_v1 *cursor_shape_manager;
	struct wl_listener cursor_shape_set_shape;
	struct wl_listener cursor_layout_add;
	struct wl_listener cursor_motion;
	struct wl_listener cursor_motion_absolute;
	struct wl_listener cursor_button;
	struct wl_listener cursor_axis;
	struct wl_listener cursor_frame;
	WmBridgePointerEvent pointer_queue[WM_BRIDGE_POINTER_QUEUE_CAP];
	uint32_t pointer_queue_count;
	struct xkb_context *xkb_context;
	struct xkb_keymap *xkb_keymap;
	struct wl_listener new_output;
	struct wl_listener new_input;
	struct wl_list seat_devices;
	struct wl_list outputs;
	struct wl_list surfaces;
	struct wl_listener new_surface;
	struct wlr_xdg_shell *xdg_shell;
	struct wl_listener new_toplevel;
	struct wl_list toplevels;
	struct wl_listener new_popup;
	struct wl_list popups;
	struct wlr_xdg_decoration_manager_v1 *xdg_decoration_manager;
	struct wl_listener new_toplevel_decoration;
	struct wl_list decorations;
	struct wlr_viewporter *viewporter;
	struct wlr_fractional_scale_manager_v1 *fractional_scale_manager;
	struct wlr_single_pixel_buffer_manager_v1 *single_pixel_buffer_manager;
	struct wlr_screencopy_manager_v1 *screencopy_manager;
	struct wlr_layer_shell_v1 *layer_shell;
	struct wl_listener new_layer_surface;
	struct wl_list layers;
	struct wl_event_source *key_repeat_timer;
	struct wlr_keyboard *key_repeat_keyboard;
	uint32_t key_repeat_keycode;
	uint32_t key_repeat_keysym;
	uint32_t key_repeat_modifiers;
	bool key_repeat_active;
	WmIdTable output_ids;
	WmIdTable surface_ids;
	struct wl_event_source *headless_idle;
	struct wlr_backend *headless_backend;
	struct wl_event_source *sigint_source;
	struct wl_event_source *sigterm_source;
};

struct wl_event_loop *wm_bridge_event_loop(WlrBridge *bridge);
struct wl_display *wm_bridge_display(WlrBridge *bridge);

bool wm_bridge_backend_init(WlrBridge *bridge);
void wm_bridge_backend_finish(WlrBridge *bridge);

bool wm_bridge_output_init(WlrBridge *bridge);
void wm_bridge_output_finish(WlrBridge *bridge);
struct WmBridgeOutput *wm_bridge_output_from_id(WlrBridge *bridge,
	WmOutputId id);
void wm_bridge_output_reset_buffer_age(WmBridgeOutput *state);

bool wm_bridge_renderer_init(WlrBridge *bridge);
void wm_bridge_renderer_finish(WlrBridge *bridge);

bool wm_bridge_core_init(WlrBridge *bridge);
void wm_bridge_core_finish(WlrBridge *bridge);

bool wm_bridge_input_init(WlrBridge *bridge);
void wm_bridge_input_finish(WlrBridge *bridge);

bool wm_bridge_surface_init(WlrBridge *bridge);
void wm_bridge_surface_finish(WlrBridge *bridge);
struct wlr_surface *wm_bridge_surface_from_id(WlrBridge *bridge,
	uint64_t surface_id);
uint64_t wm_bridge_surface_id_for(WlrBridge *bridge,
	struct wlr_surface *surface);

bool wm_bridge_xdg_shell_init(WlrBridge *bridge);
void wm_bridge_xdg_shell_finish(WlrBridge *bridge);
struct wlr_xdg_toplevel *wm_bridge_toplevel_from_id(WlrBridge *bridge,
	uint64_t toplevel_id);
struct wlr_xdg_popup *wm_bridge_xdg_popup_from_id(WlrBridge *bridge,
	uint64_t popup_id);

bool wm_bridge_layer_shell_init(WlrBridge *bridge);
void wm_bridge_layer_shell_finish(WlrBridge *bridge);
typedef void (*WmBridgeSurfaceVisitFn)(struct wlr_surface *surface,
	int sx, int sy, void *data);
void wm_bridge_layer_visit_surfaces(WlrBridge *bridge,
	struct wlr_output *output, WmBridgeSurfaceVisitFn visit, void *data);

bool wm_bridge_screencopy_init(WlrBridge *bridge);
void wm_bridge_screencopy_finish(WlrBridge *bridge);

bool wm_bridge_cursor_init(WlrBridge *bridge);
void wm_bridge_cursor_finish(WlrBridge *bridge);

bool wm_bridge_seat_init(WlrBridge *bridge);
void wm_bridge_seat_finish(WlrBridge *bridge);
void wm_bridge_seat_attach_device(WlrBridge *bridge,
	struct wlr_input_device *device);
void wm_bridge_seat_update_capabilities(WlrBridge *bridge);

void wm_id_table_init(WmIdTable *table);
void wm_id_table_destroy(WmIdTable *table);
bool wm_id_table_alloc(WmIdTable *table, void *value, uint64_t *out_id);
bool wm_id_table_free(WmIdTable *table, uint64_t id);
bool wm_id_table_validate(const WmIdTable *table, uint64_t id, void **out_value);

void wm_bridge_emit_pod(WlrBridge *bridge, WmEventType type, uint64_t id,
	const void *payload, size_t payload_size);

#define WM_BRIDGE_EMIT_POD(bridge, type, id, pod_lvalue) \
	wm_bridge_emit_pod((bridge), (type), (id), &(pod_lvalue), sizeof(pod_lvalue))

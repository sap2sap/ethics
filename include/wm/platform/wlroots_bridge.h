#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <time.h>
#ifdef __cplusplus
extern "C" {
#endif
typedef struct WlrBridge WlrBridge;
typedef uint64_t WmOutputId;
typedef struct {
    uint64_t surface_id;
    uint32_t name, target, width, height;
    float src_x, src_y, src_w, src_h;
    int32_t scale;
    uint32_t transform;
    bool has_alpha;
} WmTextureView;
typedef struct {
    WmTextureView texture;
    int32_t x, y;
    int32_t hotspot_x, hotspot_y;
    bool software_fallback;
} WmCursorView;
typedef struct { WmOutputId output; uint32_t fbo, width, height; } WmFrameTarget;
typedef bool (*WmDrawFrameFn)(void*, const WmFrameTarget*, const WmTextureView*, size_t);
typedef void (*WmEventFn)(void*, uint32_t, uint64_t, const void*);
typedef void (*WmPreDestroyFn)(void *userdata);
typedef void (*WmGlTaskFn)(void *userdata);
typedef enum {
    WM_EVENT_NONE = 0,
    WM_EVENT_OUTPUT_ADDED,
    WM_EVENT_OUTPUT_REMOVED,
    WM_EVENT_OUTPUT_FRAME,
    WM_EVENT_SURFACE_MAP,
    WM_EVENT_SURFACE_UNMAP,
    WM_EVENT_SURFACE_DESTROY,
    WM_EVENT_SURFACE_COMMIT,
    WM_EVENT_KEY,
    WM_EVENT_KEY_MODIFIERS,
    WM_EVENT_POINTER_MOTION,
    WM_EVENT_POINTER_BUTTON,
    WM_EVENT_POINTER_AXIS,
    WM_EVENT_TOPLEVEL_MOVE,
    WM_EVENT_TOPLEVEL_RESIZE,
    WM_EVENT_TOPLEVEL_MAXIMIZE,
    WM_EVENT_TOPLEVEL_FULLSCREEN,
    WM_EVENT_TOPLEVEL_MINIMIZE,
    WM_EVENT_TOPLEVEL_SET_TITLE,
    WM_EVENT_TOPLEVEL_SET_APP_ID,
    WM_EVENT_XDG_POPUP_NEW
} WmEventType;
typedef struct {
    WmOutputId id;
    char name[64];
    int32_t x, y;
    uint32_t width, height;
    int32_t scale;
    uint32_t transform;
} WmOutputEvent;
typedef struct {
    WmOutputId id;
    char name[64];
    uint32_t width, height;
    float scale;
    uint32_t transform;
} WmOutputInfo;
typedef struct { uint64_t surface_id; uint64_t parent_id; } WmSurfaceEvent;
typedef struct {
    uint64_t id;
    uint64_t parent_id;
    int32_t x;
    int32_t y;
} WmSurfaceInfo;
typedef struct { uint32_t time_msec; uint32_t keycode; uint32_t keysym; uint32_t modifiers; bool pressed; } WmKeyEvent;
typedef struct { uint32_t time_msec; uint32_t modifiers; } WmModifiersEvent;
typedef struct { uint32_t time_msec; double x, y; double dx, dy; } WmPointerMotionEvent;
typedef struct { uint32_t time_msec; uint32_t button; bool pressed; double x, y; } WmPointerButtonEvent;
typedef struct { uint32_t time_msec; uint32_t axis; double value; double x, y; } WmPointerAxisEvent;
typedef struct { uint64_t toplevel_id; uint32_t serial; } WmToplevelMoveEvent;
typedef struct { uint64_t toplevel_id; uint32_t serial; uint32_t edges; } WmToplevelResizeEvent;
typedef struct { uint64_t toplevel_id; } WmToplevelStateEvent;
typedef struct { uint64_t toplevel_id; char title[256]; } WmToplevelTitleEvent;
typedef struct { uint64_t toplevel_id; char app_id[128]; } WmToplevelAppIdEvent;
typedef struct { uint64_t surface_id; uint64_t parent_id; } WmXdgPopupEvent;
typedef struct {
    uint64_t toplevel_id;
    char title[256];
    char app_id[128];
    int32_t x, y;
    uint32_t width, height;
    uint32_t min_width, min_height;
    uint32_t max_width, max_height;
} WmToplevelInfo;
typedef struct {
    uint64_t surface_id;
    uint32_t layer;
    uint32_t anchor;
    uint32_t desired_width, desired_height;
    int32_t margin_top, margin_right, margin_bottom, margin_left;
    int32_t exclusive_zone;
    uint32_t exclusive_edge;
    uint32_t keyboard_interactivity;
} WmLayerInfo;
WlrBridge *wlr_bridge_create(WmEventFn, void*);
bool wlr_bridge_set_socket_name(WlrBridge *bridge, const char *name);
void wlr_bridge_set_pre_destroy_hook(WlrBridge *bridge, WmPreDestroyFn fn, void *userdata);
bool wlr_bridge_start(WlrBridge*);
bool wlr_bridge_render_frame(WlrBridge*, WmOutputId, WmDrawFrameFn, void*);
bool wlr_bridge_run_in_gl(WlrBridge *bridge, WmGlTaskFn fn, void *userdata);
bool wlr_bridge_output_get_info(WlrBridge *bridge, WmOutputId id, WmOutputInfo *info);
bool wlr_bridge_surface_info(WlrBridge *bridge, uint64_t surface_id, WmSurfaceInfo *info);
bool wlr_bridge_surface_frame_done(WlrBridge *bridge, uint64_t surface_id, const struct timespec *when);
bool wlr_bridge_toplevel_get_info(WlrBridge *bridge, uint64_t toplevel_id, WmToplevelInfo *info);
bool wlr_bridge_layer_get_info(WlrBridge *bridge, uint64_t surface_id, WmLayerInfo *info);
bool wlr_bridge_layer_configure(WlrBridge *bridge, uint64_t surface_id, uint32_t width, uint32_t height);
bool wlr_bridge_output_schedule_frame(WlrBridge *bridge, WmOutputId id);
bool wlr_bridge_output_set_scale(WlrBridge *bridge, WmOutputId id, float scale);
bool wlr_bridge_output_set_transform(WlrBridge *bridge, WmOutputId id, uint32_t transform);
bool wlr_bridge_output_set_mode(WlrBridge *bridge, WmOutputId id, uint32_t width, uint32_t height, uint32_t refresh_mhz);
bool wlr_bridge_output_remove(WlrBridge *bridge, WmOutputId id);
uint32_t wlr_bridge_output_buffer_age(WlrBridge *bridge, WmOutputId output_id);
bool wlr_bridge_output_cursor_view(WlrBridge *bridge, WmOutputId output_id, WmCursorView *view);
bool wlr_bridge_seat_pointer_enter(WlrBridge *bridge, uint64_t surface_id, double sx, double sy);
bool wlr_bridge_seat_pointer_leave(WlrBridge *bridge);
bool wlr_bridge_seat_pointer_motion(WlrBridge *bridge, uint64_t surface_id, uint32_t time_msec, double sx, double sy);
bool wlr_bridge_seat_pointer_button(WlrBridge *bridge, uint64_t surface_id, uint32_t time_msec, uint32_t button, bool pressed);
bool wlr_bridge_seat_pointer_axis(WlrBridge *bridge, uint64_t surface_id, uint32_t time_msec, uint32_t axis, double value);
bool wlr_bridge_seat_keyboard_enter(WlrBridge *bridge, uint64_t surface_id);
bool wlr_bridge_cursor_warp(WlrBridge *bridge, double x, double y);
bool wlr_bridge_toplevel_configure(WlrBridge *bridge, uint64_t toplevel_id, uint32_t width, uint32_t height, bool activated, bool tiled);
bool wlr_bridge_toplevel_close(WlrBridge *bridge, uint64_t toplevel_id);
bool wlr_bridge_xdg_popup_unconstrain(WlrBridge *bridge, uint64_t popup_surface_id, int32_t x, int32_t y, uint32_t width, uint32_t height);
int wlr_bridge_run(WlrBridge*);
void wlr_bridge_terminate(WlrBridge*);
void wlr_bridge_destroy(WlrBridge*);
#ifdef __cplusplus
}
#endif

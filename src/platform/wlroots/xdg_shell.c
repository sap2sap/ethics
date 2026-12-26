#include "bridge_internal.h"

#include <stdlib.h>

#include <wayland-server-core.h>
#include <wlr/types/wlr_xdg_shell.h>
#include <wlr/util/edges.h>

#include "wm/util/log_c.h"

#define WM_XDG_SHELL_VERSION 6u

static void wm_bridge_toplevel_free(WmBridgeToplevel *entry) {
	if (entry == NULL) {
		return;
	}
	if (entry->map.link.next != NULL) {
		WM_LISTENER_DETACH(&entry->map);
	}
	if (entry->unmap.link.next != NULL) {
		WM_LISTENER_DETACH(&entry->unmap);
	}
	if (entry->commit.link.next != NULL) {
		WM_LISTENER_DETACH(&entry->commit);
	}
	if (entry->destroy.link.next != NULL) {
		WM_LISTENER_DETACH(&entry->destroy);
	}
	if (entry->request_move.link.next != NULL) {
		WM_LISTENER_DETACH(&entry->request_move);
	}
	if (entry->request_resize.link.next != NULL) {
		WM_LISTENER_DETACH(&entry->request_resize);
	}
	if (entry->request_maximize.link.next != NULL) {
		WM_LISTENER_DETACH(&entry->request_maximize);
	}
	if (entry->request_fullscreen.link.next != NULL) {
		WM_LISTENER_DETACH(&entry->request_fullscreen);
	}
	if (entry->request_minimize.link.next != NULL) {
		WM_LISTENER_DETACH(&entry->request_minimize);
	}
	if (entry->set_title.link.next != NULL) {
		WM_LISTENER_DETACH(&entry->set_title);
	}
	if (entry->set_app_id.link.next != NULL) {
		WM_LISTENER_DETACH(&entry->set_app_id);
	}
	wl_list_remove(&entry->link);
	wl_list_init(&entry->link);
	free(entry);
}

static void wm_bridge_copy_text(char *dest, size_t capacity,
		const char *source) {
	if (capacity == 0) {
		return;
	}
	size_t index = 0;
	if (source != NULL) {
		while (index + 1 < capacity && source[index] != '\0') {
			dest[index] = source[index];
			index++;
		}
	}
	dest[index] = '\0';
}

static void wm_bridge_toplevel_schedule_configure(WmBridgeToplevel *entry) {
	if (entry->toplevel == NULL || entry->toplevel->base == NULL) {
		return;
	}
	wlr_xdg_surface_schedule_configure(entry->toplevel->base);
}

static void wm_bridge_toplevel_emit_state_event(WmBridgeToplevel *entry,
		WmEventType type) {
	WmToplevelStateEvent event = {0};
	event.toplevel_id = entry->surface_id;
	WM_BRIDGE_EMIT_POD(entry->bridge, type, entry->surface_id, event);
	wm_bridge_toplevel_schedule_configure(entry);
}

static void wm_bridge_toplevel_emit_surface_event(WmBridgeToplevel *entry,
		WmEventType type) {
	WmSurfaceEvent event = {0};
	event.surface_id = entry->surface_id;
	event.parent_id = 0;
	WM_BRIDGE_EMIT_POD(entry->bridge, type, entry->surface_id, event);
}

WM_LISTENER_CALLBACK(wm_bridge_handle_toplevel_map) {
	(void)data;
	WmBridgeToplevel *entry = (WmBridgeToplevel *)((char *)listener -
		offsetof(WmBridgeToplevel, map));
	if (entry == NULL || entry->bridge == NULL) {
		return;
	}
	wm_bridge_toplevel_emit_surface_event(entry, WM_EVENT_SURFACE_MAP);
}

WM_LISTENER_CALLBACK(wm_bridge_handle_toplevel_unmap) {
	(void)data;
	WmBridgeToplevel *entry = (WmBridgeToplevel *)((char *)listener -
		offsetof(WmBridgeToplevel, unmap));
	if (entry == NULL || entry->bridge == NULL) {
		return;
	}
	wm_bridge_toplevel_emit_surface_event(entry, WM_EVENT_SURFACE_UNMAP);
}

WM_LISTENER_CALLBACK(wm_bridge_handle_toplevel_commit) {
	(void)data;
	WmBridgeToplevel *entry = (WmBridgeToplevel *)((char *)listener -
		offsetof(WmBridgeToplevel, commit));
	if (entry == NULL || entry->toplevel == NULL ||
			entry->toplevel->base == NULL) {
		return;
	}
	if (entry->toplevel->base->initial_commit) {
		wlr_xdg_surface_schedule_configure(entry->toplevel->base);
	}
}

WM_LISTENER_CALLBACK(wm_bridge_handle_toplevel_destroy) {
	(void)data;
	WmBridgeToplevel *entry = (WmBridgeToplevel *)((char *)listener -
		offsetof(WmBridgeToplevel, destroy));
	if (entry == NULL) {
		return;
	}
	wm_bridge_toplevel_free(entry);
}

WM_LISTENER_CALLBACK(wm_bridge_handle_toplevel_request_move) {
	WmBridgeToplevel *entry = (WmBridgeToplevel *)((char *)listener -
		offsetof(WmBridgeToplevel, request_move));
	if (entry == NULL || entry->bridge == NULL) {
		return;
	}
	const struct wlr_xdg_toplevel_move_event *move = data;
	WmToplevelMoveEvent event = {0};
	event.toplevel_id = entry->surface_id;
	event.serial = move != NULL ? move->serial : 0;
	WM_BRIDGE_EMIT_POD(entry->bridge, WM_EVENT_TOPLEVEL_MOVE,
		entry->surface_id, event);
}

WM_LISTENER_CALLBACK(wm_bridge_handle_toplevel_request_resize) {
	WmBridgeToplevel *entry = (WmBridgeToplevel *)((char *)listener -
		offsetof(WmBridgeToplevel, request_resize));
	if (entry == NULL || entry->bridge == NULL) {
		return;
	}
	const struct wlr_xdg_toplevel_resize_event *resize = data;
	WmToplevelResizeEvent event = {0};
	event.toplevel_id = entry->surface_id;
	event.serial = resize != NULL ? resize->serial : 0;
	event.edges = resize != NULL ? resize->edges : 0;
	WM_BRIDGE_EMIT_POD(entry->bridge, WM_EVENT_TOPLEVEL_RESIZE,
		entry->surface_id, event);
}

WM_LISTENER_CALLBACK(wm_bridge_handle_toplevel_request_maximize) {
	(void)data;
	WmBridgeToplevel *entry = (WmBridgeToplevel *)((char *)listener -
		offsetof(WmBridgeToplevel, request_maximize));
	if (entry == NULL || entry->bridge == NULL) {
		return;
	}
	wm_bridge_toplevel_emit_state_event(entry, WM_EVENT_TOPLEVEL_MAXIMIZE);
}

WM_LISTENER_CALLBACK(wm_bridge_handle_toplevel_request_fullscreen) {
	(void)data;
	WmBridgeToplevel *entry = (WmBridgeToplevel *)((char *)listener -
		offsetof(WmBridgeToplevel, request_fullscreen));
	if (entry == NULL || entry->bridge == NULL) {
		return;
	}
	wm_bridge_toplevel_emit_state_event(entry, WM_EVENT_TOPLEVEL_FULLSCREEN);
}

WM_LISTENER_CALLBACK(wm_bridge_handle_toplevel_request_minimize) {
	(void)data;
	WmBridgeToplevel *entry = (WmBridgeToplevel *)((char *)listener -
		offsetof(WmBridgeToplevel, request_minimize));
	if (entry == NULL || entry->bridge == NULL) {
		return;
	}
	wm_bridge_toplevel_emit_state_event(entry, WM_EVENT_TOPLEVEL_MINIMIZE);
}

WM_LISTENER_CALLBACK(wm_bridge_handle_toplevel_set_title) {
	(void)data;
	WmBridgeToplevel *entry = (WmBridgeToplevel *)((char *)listener -
		offsetof(WmBridgeToplevel, set_title));
	if (entry == NULL || entry->bridge == NULL) {
		return;
	}
	WmToplevelTitleEvent event = {0};
	event.toplevel_id = entry->surface_id;
	if (entry->toplevel != NULL) {
		wm_bridge_copy_text(event.title, sizeof(event.title),
			entry->toplevel->title);
	}
	WM_BRIDGE_EMIT_POD(entry->bridge, WM_EVENT_TOPLEVEL_SET_TITLE,
		entry->surface_id, event);
}

WM_LISTENER_CALLBACK(wm_bridge_handle_toplevel_set_app_id) {
	(void)data;
	WmBridgeToplevel *entry = (WmBridgeToplevel *)((char *)listener -
		offsetof(WmBridgeToplevel, set_app_id));
	if (entry == NULL || entry->bridge == NULL) {
		return;
	}
	WmToplevelAppIdEvent event = {0};
	event.toplevel_id = entry->surface_id;
	if (entry->toplevel != NULL) {
		wm_bridge_copy_text(event.app_id, sizeof(event.app_id),
			entry->toplevel->app_id);
	}
	WM_BRIDGE_EMIT_POD(entry->bridge, WM_EVENT_TOPLEVEL_SET_APP_ID,
		entry->surface_id, event);
}

WM_LISTENER_CALLBACK(wm_bridge_handle_new_toplevel) {
	WlrBridge *bridge = WM_LISTENER_CONTAINER(listener, new_toplevel);
	struct wlr_xdg_toplevel *toplevel = data;
	if (bridge == NULL || toplevel == NULL || toplevel->base == NULL ||
			toplevel->base->surface == NULL) {
		return;
	}
	struct wlr_surface *surface = toplevel->base->surface;
	uint64_t surface_id = wm_bridge_surface_id_for(bridge, surface);
	if (surface_id == 0) {
		wm_log_c(WM_LOG_C_ERROR, "xdg_shell",
			"new toplevel has no registered surface id");
		return;
	}
	WmBridgeToplevel *entry = calloc(1, sizeof(*entry));
	if (entry == NULL) {
		wm_log_c(WM_LOG_C_ERROR, "xdg_shell",
			"failed to allocate toplevel entry");
		return;
	}
	entry->bridge = bridge;
	entry->toplevel = toplevel;
	entry->surface = surface;
	entry->surface_id = surface_id;
	wl_list_insert(bridge->toplevels.prev, &entry->link);
	WM_LISTENER_ATTACH(&entry->map, &surface->events.map,
		wm_bridge_handle_toplevel_map);
	WM_LISTENER_ATTACH(&entry->unmap, &surface->events.unmap,
		wm_bridge_handle_toplevel_unmap);
	WM_LISTENER_ATTACH(&entry->commit, &surface->events.commit,
		wm_bridge_handle_toplevel_commit);
	WM_LISTENER_ATTACH(&entry->destroy, &toplevel->events.destroy,
		wm_bridge_handle_toplevel_destroy);
	WM_LISTENER_ATTACH(&entry->request_move, &toplevel->events.request_move,
		wm_bridge_handle_toplevel_request_move);
	WM_LISTENER_ATTACH(&entry->request_resize,
		&toplevel->events.request_resize,
		wm_bridge_handle_toplevel_request_resize);
	WM_LISTENER_ATTACH(&entry->request_maximize,
		&toplevel->events.request_maximize,
		wm_bridge_handle_toplevel_request_maximize);
	WM_LISTENER_ATTACH(&entry->request_fullscreen,
		&toplevel->events.request_fullscreen,
		wm_bridge_handle_toplevel_request_fullscreen);
	WM_LISTENER_ATTACH(&entry->request_minimize,
		&toplevel->events.request_minimize,
		wm_bridge_handle_toplevel_request_minimize);
	WM_LISTENER_ATTACH(&entry->set_title, &toplevel->events.set_title,
		wm_bridge_handle_toplevel_set_title);
	WM_LISTENER_ATTACH(&entry->set_app_id, &toplevel->events.set_app_id,
		wm_bridge_handle_toplevel_set_app_id);
}

bool wm_bridge_xdg_shell_init(WlrBridge *bridge) {
	if (bridge == NULL || bridge->display == NULL) {
		wm_log_c(WM_LOG_C_ERROR, "xdg_shell",
			"xdg shell init requires bridge and display");
		return false;
	}
	if (bridge->xdg_shell != NULL ||
			bridge->new_toplevel.link.next != NULL) {
		wm_log_c(WM_LOG_C_ERROR, "xdg_shell",
			"xdg shell init requires uninitialized shell fields");
		return false;
	}
	struct wlr_xdg_shell *xdg_shell = wlr_xdg_shell_create(bridge->display,
		WM_XDG_SHELL_VERSION);
	if (xdg_shell == NULL) {
		wm_log_c(WM_LOG_C_ERROR, "xdg_shell",
			"failed to create xdg shell global");
		return false;
	}
	bridge->xdg_shell = xdg_shell;
	WM_LISTENER_ATTACH(&bridge->new_toplevel,
		&xdg_shell->events.new_toplevel, wm_bridge_handle_new_toplevel);
	return true;
}

void wm_bridge_xdg_shell_finish(WlrBridge *bridge) {
	if (bridge == NULL) {
		return;
	}
	if (bridge->new_toplevel.link.next != NULL) {
		WM_LISTENER_DETACH(&bridge->new_toplevel);
	}
	WmBridgeToplevel *entry = NULL;
	WmBridgeToplevel *tmp = NULL;
	wl_list_for_each_safe(entry, tmp, &bridge->toplevels, link) {
		wm_bridge_toplevel_free(entry);
	}
	wl_list_init(&bridge->toplevels);
	bridge->xdg_shell = NULL;
}

struct wlr_xdg_toplevel *wm_bridge_toplevel_from_id(WlrBridge *bridge,
		uint64_t toplevel_id) {
	if (bridge == NULL || toplevel_id == 0) {
		return NULL;
	}
	WmBridgeToplevel *entry = NULL;
	wl_list_for_each(entry, &bridge->toplevels, link) {
		if (entry->surface_id == toplevel_id) {
			return entry->toplevel;
		}
	}
	return NULL;
}

static struct wlr_xdg_toplevel *wm_bridge_live_toplevel(WlrBridge *bridge,
		uint64_t toplevel_id) {
	struct wlr_xdg_toplevel *toplevel =
		wm_bridge_toplevel_from_id(bridge, toplevel_id);
	if (toplevel == NULL || toplevel->base == NULL) {
		return NULL;
	}
	if (toplevel->base->role != WLR_XDG_SURFACE_ROLE_TOPLEVEL ||
			toplevel->base->role_resource == NULL ||
			toplevel->base->toplevel != toplevel) {
		return NULL;
	}
	return toplevel;
}

bool wlr_bridge_toplevel_configure(WlrBridge *bridge, uint64_t toplevel_id,
		uint32_t width, uint32_t height, bool activated, bool tiled) {
	struct wlr_xdg_toplevel *toplevel =
		wm_bridge_live_toplevel(bridge, toplevel_id);
	if (toplevel == NULL) {
		return false;
	}
	uint32_t tiled_edges = tiled
		? (uint32_t)(WLR_EDGE_TOP | WLR_EDGE_BOTTOM |
			WLR_EDGE_LEFT | WLR_EDGE_RIGHT)
		: (uint32_t)WLR_EDGE_NONE;
	wlr_xdg_toplevel_set_size(toplevel, (int32_t)width, (int32_t)height);
	wlr_xdg_toplevel_set_activated(toplevel, activated);
	wlr_xdg_toplevel_set_tiled(toplevel, tiled_edges);
	wlr_xdg_surface_schedule_configure(toplevel->base);
	return true;
}

bool wlr_bridge_toplevel_close(WlrBridge *bridge, uint64_t toplevel_id) {
	struct wlr_xdg_toplevel *toplevel =
		wm_bridge_live_toplevel(bridge, toplevel_id);
	if (toplevel == NULL) {
		return false;
	}
	wlr_xdg_toplevel_send_close(toplevel);
	return true;
}

static uint32_t wm_bridge_toplevel_clamp_dimension(int32_t value) {
	return value < 0 ? 0u : (uint32_t)value;
}

bool wlr_bridge_toplevel_get_info(WlrBridge *bridge, uint64_t toplevel_id,
		WmToplevelInfo *info) {
	if (bridge == NULL || info == NULL) {
		return false;
	}
	struct wlr_xdg_toplevel *toplevel =
		wm_bridge_live_toplevel(bridge, toplevel_id);
	if (toplevel == NULL || toplevel->base == NULL) {
		return false;
	}
	*info = (WmToplevelInfo){0};
	info->toplevel_id = toplevel_id;
	wm_bridge_copy_text(info->title, sizeof(info->title), toplevel->title);
	wm_bridge_copy_text(info->app_id, sizeof(info->app_id),
		toplevel->app_id);
	const struct wlr_box *geometry = &toplevel->base->geometry;
	info->x = geometry->x;
	info->y = geometry->y;
	info->width = wm_bridge_toplevel_clamp_dimension(geometry->width);
	info->height = wm_bridge_toplevel_clamp_dimension(geometry->height);
	info->min_width =
		wm_bridge_toplevel_clamp_dimension(toplevel->current.min_width);
	info->min_height =
		wm_bridge_toplevel_clamp_dimension(toplevel->current.min_height);
	info->max_width =
		wm_bridge_toplevel_clamp_dimension(toplevel->current.max_width);
	info->max_height =
		wm_bridge_toplevel_clamp_dimension(toplevel->current.max_height);
	return true;
}

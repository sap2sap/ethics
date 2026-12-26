#include "bridge_internal.h"

#include <stdlib.h>

#include <wayland-server-core.h>
#include <wlr/types/wlr_fractional_scale_v1.h>
#include <wlr/types/wlr_single_pixel_buffer_v1.h>
#include <wlr/types/wlr_viewporter.h>
#include <wlr/types/wlr_xdg_decoration_v1.h>
#include <wlr/types/wlr_xdg_shell.h>
#include <wlr/util/edges.h>

#include "wm/util/log_c.h"

#define WM_XDG_SHELL_VERSION 6u
#define WM_FRACTIONAL_SCALE_VERSION 1u

typedef struct WmBridgeDecoration {
	struct wl_list link;
	WlrBridge *bridge;
	struct wlr_xdg_toplevel_decoration_v1 *decoration;
	struct wl_listener request_mode;
	struct wl_listener commit;
	struct wl_listener destroy;
} WmBridgeDecoration;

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

static void wm_bridge_decoration_free(WmBridgeDecoration *entry) {
	if (entry == NULL) {
		return;
	}
	if (entry->request_mode.link.next != NULL) {
		WM_LISTENER_DETACH(&entry->request_mode);
	}
	if (entry->commit.link.next != NULL) {
		WM_LISTENER_DETACH(&entry->commit);
	}
	if (entry->destroy.link.next != NULL) {
		WM_LISTENER_DETACH(&entry->destroy);
	}
	wl_list_remove(&entry->link);
	wl_list_init(&entry->link);
	free(entry);
}

static void wm_bridge_decoration_apply_server_side(
		WmBridgeDecoration *entry) {
	if (entry == NULL || entry->decoration == NULL) {
		return;
	}
	struct wlr_xdg_toplevel_decoration_v1 *decoration = entry->decoration;
	if (decoration->toplevel == NULL ||
			decoration->toplevel->base == NULL ||
			!decoration->toplevel->base->initialized) {
		return;
	}
	if (entry->commit.link.next != NULL) {
		WM_LISTENER_DETACH(&entry->commit);
	}
	wlr_xdg_toplevel_decoration_v1_set_mode(decoration,
		WLR_XDG_TOPLEVEL_DECORATION_V1_MODE_SERVER_SIDE);
}

WM_LISTENER_CALLBACK(wm_bridge_handle_decoration_commit) {
	(void)data;
	WmBridgeDecoration *entry = (WmBridgeDecoration *)((char *)listener -
		offsetof(WmBridgeDecoration, commit));
	if (entry == NULL) {
		return;
	}
	wm_bridge_decoration_apply_server_side(entry);
}

WM_LISTENER_CALLBACK(wm_bridge_handle_decoration_request_mode) {
	(void)data;
	WmBridgeDecoration *entry = (WmBridgeDecoration *)((char *)listener -
		offsetof(WmBridgeDecoration, request_mode));
	if (entry == NULL) {
		return;
	}
	wm_bridge_decoration_apply_server_side(entry);
}

WM_LISTENER_CALLBACK(wm_bridge_handle_decoration_destroy) {
	(void)data;
	WmBridgeDecoration *entry = (WmBridgeDecoration *)((char *)listener -
		offsetof(WmBridgeDecoration, destroy));
	if (entry == NULL) {
		return;
	}
	wm_bridge_decoration_free(entry);
}

WM_LISTENER_CALLBACK(wm_bridge_handle_new_toplevel_decoration) {
	WlrBridge *bridge = WM_LISTENER_CONTAINER(listener,
		new_toplevel_decoration);
	struct wlr_xdg_toplevel_decoration_v1 *decoration = data;
	if (bridge == NULL || decoration == NULL) {
		return;
	}
	WmBridgeDecoration *entry = calloc(1, sizeof(*entry));
	if (entry == NULL) {
		wm_log_c(WM_LOG_C_ERROR, "xdg_shell",
			"failed to allocate decoration entry");
		return;
	}
	entry->bridge = bridge;
	entry->decoration = decoration;
	wl_list_insert(bridge->decorations.prev, &entry->link);
	WM_LISTENER_ATTACH(&entry->request_mode,
		&decoration->events.request_mode,
		wm_bridge_handle_decoration_request_mode);
	WM_LISTENER_ATTACH(&entry->destroy, &decoration->events.destroy,
		wm_bridge_handle_decoration_destroy);
	if (decoration->toplevel != NULL &&
			decoration->toplevel->base != NULL &&
			decoration->toplevel->base->surface != NULL) {
		WM_LISTENER_ATTACH(&entry->commit,
			&decoration->toplevel->base->surface->events.commit,
			wm_bridge_handle_decoration_commit);
	}
	wm_bridge_decoration_apply_server_side(entry);
}

static void wm_bridge_popup_free(WmBridgePopup *entry) {
	if (entry == NULL) {
		return;
	}
	if (entry->commit.link.next != NULL) {
		WM_LISTENER_DETACH(&entry->commit);
	}
	if (entry->destroy.link.next != NULL) {
		WM_LISTENER_DETACH(&entry->destroy);
	}
	wl_list_remove(&entry->link);
	wl_list_init(&entry->link);
	free(entry);
}

static WmBridgePopup *wm_bridge_popup_entry(WlrBridge *bridge,
		uint64_t surface_id) {
	if (bridge == NULL || surface_id == 0 ||
			bridge->popups.next == NULL || bridge->popups.prev == NULL) {
		return NULL;
	}
	WmBridgePopup *entry = NULL;
	wl_list_for_each(entry, &bridge->popups, link) {
		if (entry->surface_id != surface_id) {
			continue;
		}
		struct wlr_xdg_popup *popup = entry->popup;
		if (popup == NULL || popup->base == NULL ||
				popup->base->surface == NULL ||
				popup->base->role != WLR_XDG_SURFACE_ROLE_POPUP ||
				popup->base->role_resource == NULL ||
				popup->base->popup != popup) {
			return NULL;
		}
		return entry;
	}
	return NULL;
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

WM_LISTENER_CALLBACK(wm_bridge_handle_popup_commit) {
	(void)data;
	WmBridgePopup *entry = (WmBridgePopup *)((char *)listener -
		offsetof(WmBridgePopup, commit));
	if (entry == NULL || entry->bridge == NULL || entry->popup == NULL ||
			entry->popup->base == NULL) {
		return;
	}
	struct wlr_xdg_surface *base = entry->popup->base;
	if (!base->initial_commit) {
		return;
	}
	if (entry->has_pending_unconstrain) {
		struct wlr_box box = {
			.x = entry->pending_box_x,
			.y = entry->pending_box_y,
			.width = entry->pending_box_width,
			.height = entry->pending_box_height,
		};
		entry->has_pending_unconstrain = false;
		wlr_xdg_popup_unconstrain_from_box(entry->popup, &box);
		return;
	}
	wlr_xdg_surface_schedule_configure(base);
}

WM_LISTENER_CALLBACK(wm_bridge_handle_popup_destroy) {
	(void)data;
	WmBridgePopup *entry = (WmBridgePopup *)((char *)listener -
		offsetof(WmBridgePopup, destroy));
	if (entry == NULL) {
		return;
	}
	wm_bridge_popup_free(entry);
}

WM_LISTENER_CALLBACK(wm_bridge_handle_new_popup) {
	WlrBridge *bridge = WM_LISTENER_CONTAINER(listener, new_popup);
	struct wlr_xdg_popup *popup = data;
	if (bridge == NULL || popup == NULL || popup->base == NULL ||
			popup->base->surface == NULL) {
		return;
	}
	struct wlr_surface *surface = popup->base->surface;
	uint64_t surface_id = wm_bridge_surface_id_for(bridge, surface);
	if (surface_id == 0) {
		wm_log_c(WM_LOG_C_ERROR, "xdg_shell",
			"new popup has no registered surface id");
		return;
	}
	WmBridgePopup *entry = calloc(1, sizeof(*entry));
	if (entry == NULL) {
		wm_log_c(WM_LOG_C_ERROR, "xdg_shell",
			"failed to allocate popup entry");
		return;
	}
	entry->bridge = bridge;
	entry->popup = popup;
	entry->surface = surface;
	entry->surface_id = surface_id;
	entry->parent_id = wm_bridge_surface_id_for(bridge, popup->parent);
	wl_list_insert(bridge->popups.prev, &entry->link);
	WM_LISTENER_ATTACH(&entry->commit, &surface->events.commit,
		wm_bridge_handle_popup_commit);
	WM_LISTENER_ATTACH(&entry->destroy, &popup->events.destroy,
		wm_bridge_handle_popup_destroy);
	WmXdgPopupEvent event = {0};
	event.surface_id = surface_id;
	event.parent_id = entry->parent_id;
	WM_BRIDGE_EMIT_POD(bridge, WM_EVENT_XDG_POPUP_NEW, surface_id, event);
}

bool wm_bridge_xdg_shell_init(WlrBridge *bridge) {
	if (bridge == NULL || bridge->display == NULL) {
		wm_log_c(WM_LOG_C_ERROR, "xdg_shell",
			"xdg shell init requires bridge and display");
		return false;
	}
	if (bridge->xdg_shell != NULL ||
			bridge->new_toplevel.link.next != NULL ||
			bridge->new_popup.link.next != NULL ||
			bridge->xdg_decoration_manager != NULL ||
			bridge->new_toplevel_decoration.link.next != NULL) {
		wm_log_c(WM_LOG_C_ERROR, "xdg_shell",
			"xdg shell init requires uninitialized shell fields");
		return false;
	}
	wl_list_init(&bridge->popups);
	wl_list_init(&bridge->decorations);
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
	WM_LISTENER_ATTACH(&bridge->new_popup,
		&xdg_shell->events.new_popup, wm_bridge_handle_new_popup);

	struct wlr_xdg_decoration_manager_v1 *decoration_manager =
		wlr_xdg_decoration_manager_v1_create(bridge->display);
	if (decoration_manager == NULL) {
		wm_log_c(WM_LOG_C_ERROR, "xdg_shell",
			"failed to create xdg decoration manager global");
		wm_bridge_xdg_shell_finish(bridge);
		return false;
	}
	bridge->xdg_decoration_manager = decoration_manager;
	WM_LISTENER_ATTACH(&bridge->new_toplevel_decoration,
		&decoration_manager->events.new_toplevel_decoration,
		wm_bridge_handle_new_toplevel_decoration);

	bridge->viewporter = wlr_viewporter_create(bridge->display);
	if (bridge->viewporter == NULL) {
		wm_log_c(WM_LOG_C_ERROR, "xdg_shell",
			"failed to create viewporter global");
		wm_bridge_xdg_shell_finish(bridge);
		return false;
	}

	bridge->fractional_scale_manager =
		wlr_fractional_scale_manager_v1_create(bridge->display,
			WM_FRACTIONAL_SCALE_VERSION);
	if (bridge->fractional_scale_manager == NULL) {
		wm_log_c(WM_LOG_C_ERROR, "xdg_shell",
			"failed to create fractional scale manager global");
		wm_bridge_xdg_shell_finish(bridge);
		return false;
	}

	bridge->single_pixel_buffer_manager =
		wlr_single_pixel_buffer_manager_v1_create(bridge->display);
	if (bridge->single_pixel_buffer_manager == NULL) {
		wm_log_c(WM_LOG_C_ERROR, "xdg_shell",
			"failed to create single pixel buffer manager global");
		wm_bridge_xdg_shell_finish(bridge);
		return false;
	}
	return true;
}

void wm_bridge_xdg_shell_finish(WlrBridge *bridge) {
	if (bridge == NULL) {
		return;
	}
	if (bridge->new_toplevel_decoration.link.next != NULL) {
		WM_LISTENER_DETACH(&bridge->new_toplevel_decoration);
	}
	if (bridge->new_toplevel.link.next != NULL) {
		WM_LISTENER_DETACH(&bridge->new_toplevel);
	}
	if (bridge->new_popup.link.next != NULL) {
		WM_LISTENER_DETACH(&bridge->new_popup);
	}
	if (bridge->decorations.next != NULL && bridge->decorations.prev != NULL) {
		WmBridgeDecoration *decoration = NULL;
		WmBridgeDecoration *decoration_tmp = NULL;
		wl_list_for_each_safe(decoration, decoration_tmp,
				&bridge->decorations, link) {
			wm_bridge_decoration_free(decoration);
		}
	}
	wl_list_init(&bridge->decorations);
	WmBridgeToplevel *entry = NULL;
	WmBridgeToplevel *tmp = NULL;
	wl_list_for_each_safe(entry, tmp, &bridge->toplevels, link) {
		wm_bridge_toplevel_free(entry);
	}
	wl_list_init(&bridge->toplevels);
	if (bridge->popups.next != NULL && bridge->popups.prev != NULL) {
		WmBridgePopup *popup_entry = NULL;
		WmBridgePopup *popup_tmp = NULL;
		wl_list_for_each_safe(popup_entry, popup_tmp, &bridge->popups,
				link) {
			wm_bridge_popup_free(popup_entry);
		}
	}
	wl_list_init(&bridge->popups);
	bridge->xdg_decoration_manager = NULL;
	bridge->viewporter = NULL;
	bridge->fractional_scale_manager = NULL;
	bridge->single_pixel_buffer_manager = NULL;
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

struct wlr_xdg_popup *wm_bridge_xdg_popup_from_id(WlrBridge *bridge,
		uint64_t popup_id) {
	WmBridgePopup *entry = wm_bridge_popup_entry(bridge, popup_id);
	return entry != NULL ? entry->popup : NULL;
}

bool wlr_bridge_xdg_popup_unconstrain(WlrBridge *bridge,
		uint64_t popup_surface_id, int32_t x, int32_t y,
		uint32_t width, uint32_t height) {
	WmBridgePopup *entry = wm_bridge_popup_entry(bridge, popup_surface_id);
	if (entry == NULL) {
		return false;
	}
	struct wlr_box box = {
		.x = x,
		.y = y,
		.width = (int32_t)width,
		.height = (int32_t)height,
	};
	struct wlr_xdg_surface *base = entry->popup->base;
	if (base->initialized) {
		entry->has_pending_unconstrain = false;
		wlr_xdg_popup_unconstrain_from_box(entry->popup, &box);
	} else {
		entry->has_pending_unconstrain = true;
		entry->pending_box_x = box.x;
		entry->pending_box_y = box.y;
		entry->pending_box_width = box.width;
		entry->pending_box_height = box.height;
	}
	return true;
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

#include "bridge_internal.h"

#include <stdlib.h>
#include <time.h>

#include <wayland-server-core.h>
#include <wlr/types/wlr_compositor.h>
#include <wlr/types/wlr_subcompositor.h>
#include <wlr/types/wlr_xdg_shell.h>

#include "wm/util/log_c.h"

static struct wlr_surface *wm_bridge_surface_parent(
		struct wlr_surface *surface) {
	if (surface == NULL) {
		return NULL;
	}
	struct wlr_subsurface *subsurface =
		wlr_subsurface_try_from_wlr_surface(surface);
	if (subsurface != NULL) {
		return subsurface->parent;
	}
	struct wlr_xdg_surface *xdg_surface =
		wlr_xdg_surface_try_from_wlr_surface(surface);
	if (xdg_surface != NULL &&
			xdg_surface->role == WLR_XDG_SURFACE_ROLE_POPUP &&
			xdg_surface->popup != NULL) {
		return xdg_surface->popup->parent;
	}
	return NULL;
}

static WmSurfaceEvent wm_bridge_surface_event_for(WlrBridge *bridge,
		WmBridgeSurface *entry) {
	WmSurfaceEvent event = {0};
	event.surface_id = entry->id;
	struct wlr_surface *parent =
		wm_bridge_surface_parent(entry->surface);
	event.parent_id = wm_bridge_surface_id_for(bridge, parent);
	return event;
}

WM_LISTENER_CALLBACK(wm_bridge_handle_surface_commit) {
	(void)data;
	WmBridgeSurface *entry = (WmBridgeSurface *)((char *)listener -
		offsetof(WmBridgeSurface, commit));
	if (entry == NULL || entry->bridge == NULL ||
			entry->surface == NULL) {
		return;
	}
	WmSurfaceEvent event =
		wm_bridge_surface_event_for(entry->bridge, entry);
	WM_BRIDGE_EMIT_POD(entry->bridge, WM_EVENT_SURFACE_COMMIT,
		entry->id, event);
}

WM_LISTENER_CALLBACK(wm_bridge_handle_surface_destroy) {
	(void)data;
	WmBridgeSurface *entry = (WmBridgeSurface *)((char *)listener -
		offsetof(WmBridgeSurface, destroy));
	if (entry == NULL || entry->bridge == NULL) {
		return;
	}
	WlrBridge *bridge = entry->bridge;
	WmSurfaceEvent event = wm_bridge_surface_event_for(bridge, entry);
	WM_BRIDGE_EMIT_POD(bridge, WM_EVENT_SURFACE_DESTROY, entry->id, event);
	if (entry->commit.link.next != NULL) {
		WM_LISTENER_DETACH(&entry->commit);
	}
	if (entry->destroy.link.next != NULL) {
		WM_LISTENER_DETACH(&entry->destroy);
	}
	wm_id_table_free(&bridge->surface_ids, entry->id);
	wl_list_remove(&entry->link);
	wl_list_init(&entry->link);
	free(entry);
}

WM_LISTENER_CALLBACK(wm_bridge_handle_new_surface) {
	WlrBridge *bridge = WM_LISTENER_CONTAINER(listener, new_surface);
	struct wlr_surface *surface = data;
	if (bridge == NULL || surface == NULL) {
		return;
	}
	WmBridgeSurface *entry = calloc(1, sizeof(*entry));
	if (entry == NULL) {
		wm_log_c(WM_LOG_C_ERROR, "surface",
			"failed to allocate surface entry");
		return;
	}
	uint64_t id = 0;
	if (!wm_id_table_alloc(&bridge->surface_ids, surface, &id)) {
		wm_log_c(WM_LOG_C_ERROR, "surface",
			"failed to allocate surface id");
		free(entry);
		return;
	}
	entry->bridge = bridge;
	entry->surface = surface;
	entry->id = id;
	wl_list_insert(bridge->surfaces.prev, &entry->link);
	WM_LISTENER_ATTACH(&entry->commit, &surface->events.commit,
		wm_bridge_handle_surface_commit);
	WM_LISTENER_ATTACH(&entry->destroy, &surface->events.destroy,
		wm_bridge_handle_surface_destroy);
}

bool wm_bridge_surface_init(WlrBridge *bridge) {
	if (bridge == NULL || bridge->compositor == NULL) {
		wm_log_c(WM_LOG_C_ERROR, "surface",
			"surface init requires bridge and compositor");
		return false;
	}
	if (bridge->new_surface.link.next != NULL) {
		wm_log_c(WM_LOG_C_ERROR, "surface",
			"surface init requires uninitialized surface tracking");
		return false;
	}
	WM_LISTENER_ATTACH(&bridge->new_surface,
		&bridge->compositor->events.new_surface,
		wm_bridge_handle_new_surface);
	return true;
}

void wm_bridge_surface_finish(WlrBridge *bridge) {
	if (bridge == NULL) {
		return;
	}
	if (bridge->new_surface.link.next != NULL) {
		WM_LISTENER_DETACH(&bridge->new_surface);
	}
	WmBridgeSurface *entry = NULL;
	WmBridgeSurface *tmp = NULL;
	wl_list_for_each_safe(entry, tmp, &bridge->surfaces, link) {
		if (entry->commit.link.next != NULL) {
			WM_LISTENER_DETACH(&entry->commit);
		}
		if (entry->destroy.link.next != NULL) {
			WM_LISTENER_DETACH(&entry->destroy);
		}
		wl_list_remove(&entry->link);
		wl_list_init(&entry->link);
		wm_id_table_free(&bridge->surface_ids, entry->id);
		free(entry);
	}
	wl_list_init(&bridge->surfaces);
}

struct wlr_surface *wm_bridge_surface_from_id(WlrBridge *bridge,
		uint64_t surface_id) {
	if (bridge == NULL || surface_id == 0) {
		return NULL;
	}
	void *value = NULL;
	if (!wm_id_table_validate(&bridge->surface_ids, surface_id, &value)) {
		return NULL;
	}
	return value;
}

uint64_t wm_bridge_surface_id_for(WlrBridge *bridge,
		struct wlr_surface *surface) {
	if (bridge == NULL || surface == NULL) {
		return 0;
	}
	WmBridgeSurface *entry = NULL;
	wl_list_for_each(entry, &bridge->surfaces, link) {
		if (entry->surface == surface) {
			return entry->id;
		}
	}
	return 0;
}

bool wlr_bridge_surface_info(WlrBridge *bridge, uint64_t surface_id,
		WmSurfaceInfo *info) {
	if (bridge == NULL || info == NULL || surface_id == 0) {
		return false;
	}
	void *value = NULL;
	if (!wm_id_table_validate(&bridge->surface_ids, surface_id, &value) ||
			value == NULL) {
		return false;
	}
	struct wlr_surface *surface = value;
	WmSurfaceInfo result = {0};
	result.id = surface_id;
	struct wlr_surface *parent = wm_bridge_surface_parent(surface);
	result.parent_id = wm_bridge_surface_id_for(bridge, parent);
	struct wlr_subsurface *subsurface =
		wlr_subsurface_try_from_wlr_surface(surface);
	if (subsurface != NULL) {
		result.x = subsurface->current.x;
		result.y = subsurface->current.y;
	} else {
		struct wlr_xdg_surface *xdg_surface =
			wlr_xdg_surface_try_from_wlr_surface(surface);
		if (xdg_surface != NULL &&
				xdg_surface->role == WLR_XDG_SURFACE_ROLE_POPUP) {
			struct wlr_xdg_popup *popup = xdg_surface->popup;
			if (popup != NULL && popup->parent != NULL) {
				struct wlr_xdg_surface *parent_xdg =
					wlr_xdg_surface_try_from_wlr_surface(
						popup->parent);
				if (parent_xdg != NULL) {
					double popup_x = 0.0;
					double popup_y = 0.0;
					wlr_xdg_popup_get_position(popup,
						&popup_x, &popup_y);
					result.x = (int32_t)popup_x;
					result.y = (int32_t)popup_y;
				} else {
					result.x = popup->current.geometry.x -
						xdg_surface->geometry.x;
					result.y = popup->current.geometry.y -
						xdg_surface->geometry.y;
				}
			}
		}
	}
	*info = result;
	return true;
}

bool wlr_bridge_surface_frame_done(WlrBridge *bridge, uint64_t surface_id,
		const struct timespec *when) {
	if (bridge == NULL || surface_id == 0 || when == NULL) {
		return false;
	}
	struct wlr_surface *surface =
		wm_bridge_surface_from_id(bridge, surface_id);
	if (surface == NULL) {
		return false;
	}
	wlr_surface_send_frame_done(surface, when);
	return true;
}

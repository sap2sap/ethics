#include "bridge_internal.h"

#include <stdlib.h>

#include <wayland-server-core.h>
#include <wlr/types/wlr_xdg_shell.h>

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
	wl_list_remove(&entry->link);
	wl_list_init(&entry->link);
	free(entry);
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

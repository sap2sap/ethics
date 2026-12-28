#include "bridge_internal.h"

#include <stdlib.h>

#include <wayland-server-core.h>
#include <wlr/types/wlr_layer_shell_v1.h>
#include <wlr/types/wlr_output.h>

#include "wm/util/log_c.h"

#define WM_LAYER_SHELL_VERSION 5u
#define WM_LAYER_SURFACE_FALLBACK_SIZE 1u

static struct wlr_output *wm_bridge_layer_first_output(WlrBridge *bridge) {
	if (bridge == NULL) {
		return NULL;
	}
	WmBridgeOutput *state = NULL;
	wl_list_for_each(state, &bridge->outputs, link) {
		if (state->output != NULL) {
			return state->output;
		}
	}
	return NULL;
}

static void wm_bridge_layer_free(WmBridgeLayer *entry) {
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

static void wm_bridge_layer_emit_surface_event(WmBridgeLayer *entry,
		WmEventType type) {
	WmSurfaceEvent event = {0};
	event.surface_id = entry->surface_id;
	event.parent_id = 0;
	WM_BRIDGE_EMIT_POD(entry->bridge, type, entry->surface_id, event);
}

WM_LISTENER_CALLBACK(wm_bridge_handle_layer_map) {
	(void)data;
	WmBridgeLayer *entry = (WmBridgeLayer *)((char *)listener -
		offsetof(WmBridgeLayer, map));
	if (entry == NULL || entry->bridge == NULL) {
		return;
	}
	wm_bridge_layer_emit_surface_event(entry, WM_EVENT_SURFACE_MAP);
}

WM_LISTENER_CALLBACK(wm_bridge_handle_layer_unmap) {
	(void)data;
	WmBridgeLayer *entry = (WmBridgeLayer *)((char *)listener -
		offsetof(WmBridgeLayer, unmap));
	if (entry == NULL || entry->bridge == NULL) {
		return;
	}
	wm_bridge_layer_emit_surface_event(entry, WM_EVENT_SURFACE_UNMAP);
}

static void wm_bridge_layer_configure_default(WmBridgeLayer *entry) {
	struct wlr_layer_surface_v1 *layer_surface = entry->layer_surface;
	if (layer_surface == NULL || !layer_surface->initial_commit ||
			!layer_surface->initialized) {
		return;
	}
	uint32_t width = layer_surface->current.desired_width;
	uint32_t height = layer_surface->current.desired_height;
	int output_width = 0;
	int output_height = 0;
	if (layer_surface->output != NULL) {
		wlr_output_effective_resolution(layer_surface->output,
			&output_width, &output_height);
	}
	if (width == 0u) {
		width = output_width > 0
			? (uint32_t)output_width : WM_LAYER_SURFACE_FALLBACK_SIZE;
	}
	if (height == 0u) {
		height = output_height > 0
			? (uint32_t)output_height : WM_LAYER_SURFACE_FALLBACK_SIZE;
	}
	wlr_layer_surface_v1_configure(layer_surface, width, height);
}

WM_LISTENER_CALLBACK(wm_bridge_handle_layer_commit) {
	(void)data;
	WmBridgeLayer *entry = (WmBridgeLayer *)((char *)listener -
		offsetof(WmBridgeLayer, commit));
	if (entry == NULL || entry->bridge == NULL || entry->layer_surface == NULL) {
		return;
	}
	wm_bridge_layer_configure_default(entry);
}

WM_LISTENER_CALLBACK(wm_bridge_handle_layer_destroy) {
	(void)data;
	WmBridgeLayer *entry = (WmBridgeLayer *)((char *)listener -
		offsetof(WmBridgeLayer, destroy));
	if (entry == NULL) {
		return;
	}
	wm_bridge_layer_free(entry);
}

WM_LISTENER_CALLBACK(wm_bridge_handle_new_layer_surface) {
	WlrBridge *bridge = WM_LISTENER_CONTAINER(listener, new_layer_surface);
	struct wlr_layer_surface_v1 *layer_surface = data;
	if (bridge == NULL || layer_surface == NULL ||
			layer_surface->surface == NULL) {
		return;
	}
	if (layer_surface->output == NULL) {
		struct wlr_output *output = wm_bridge_layer_first_output(bridge);
		if (output == NULL) {
			wm_log_c(WM_LOG_C_WARN, "layer_shell",
				"destroying layer surface with no available output");
			wlr_layer_surface_v1_destroy(layer_surface);
			return;
		}
		layer_surface->output = output;
	}
	struct wlr_surface *surface = layer_surface->surface;
	uint64_t surface_id = wm_bridge_surface_id_for(bridge, surface);
	if (surface_id == 0) {
		wm_log_c(WM_LOG_C_ERROR, "layer_shell",
			"new layer surface has no registered surface id");
		return;
	}
	WmBridgeLayer *entry = calloc(1, sizeof(*entry));
	if (entry == NULL) {
		wm_log_c(WM_LOG_C_ERROR, "layer_shell",
			"failed to allocate layer surface entry");
		return;
	}
	entry->bridge = bridge;
	entry->layer_surface = layer_surface;
	entry->surface = surface;
	entry->surface_id = surface_id;
	wl_list_insert(bridge->layers.prev, &entry->link);
	WM_LISTENER_ATTACH(&entry->map, &surface->events.map,
		wm_bridge_handle_layer_map);
	WM_LISTENER_ATTACH(&entry->unmap, &surface->events.unmap,
		wm_bridge_handle_layer_unmap);
	WM_LISTENER_ATTACH(&entry->commit, &surface->events.commit,
		wm_bridge_handle_layer_commit);
	WM_LISTENER_ATTACH(&entry->destroy, &layer_surface->events.destroy,
		wm_bridge_handle_layer_destroy);
}

bool wlr_bridge_layer_configure(WlrBridge *bridge, uint64_t surface_id,
		uint32_t width, uint32_t height) {
	if (bridge == NULL || surface_id == 0 || width == 0 || height == 0) {
		return false;
	}
	WmBridgeLayer *entry = NULL;
	wl_list_for_each(entry, &bridge->layers, link) {
		if (entry->surface_id == surface_id &&
				entry->layer_surface != NULL) {
			if (!entry->layer_surface->initialized) {
				return false;
			}
			wlr_layer_surface_v1_configure(entry->layer_surface,
				width, height);
			return true;
		}
	}
	return false;
}

bool wlr_bridge_layer_get_info(WlrBridge *bridge, uint64_t surface_id,
		WmLayerInfo *info) {
	if (bridge == NULL || info == NULL || surface_id == 0) {
		return false;
	}
	WmBridgeLayer *entry = NULL;
	struct wlr_layer_surface_v1 *layer_surface = NULL;
	wl_list_for_each(entry, &bridge->layers, link) {
		if (entry->surface_id == surface_id && entry->layer_surface != NULL) {
			layer_surface = entry->layer_surface;
			break;
		}
	}
	if (layer_surface == NULL) {
		return false;
	}
	const struct wlr_layer_surface_v1_state *current =
		&layer_surface->current;
	*info = (WmLayerInfo){0};
	info->surface_id = surface_id;
	info->layer = (uint32_t)current->layer;
	info->anchor = current->anchor;
	info->desired_width = current->desired_width;
	info->desired_height = current->desired_height;
	info->margin_top = current->margin.top;
	info->margin_right = current->margin.right;
	info->margin_bottom = current->margin.bottom;
	info->margin_left = current->margin.left;
	info->exclusive_zone = current->exclusive_zone;
	info->exclusive_edge =
		(uint32_t)wlr_layer_surface_v1_get_exclusive_edge(layer_surface);
	info->keyboard_interactivity =
		(uint32_t)current->keyboard_interactive;
	return true;
}

bool wm_bridge_layer_shell_init(WlrBridge *bridge) {
	if (bridge == NULL || bridge->display == NULL) {
		wm_log_c(WM_LOG_C_ERROR, "layer_shell",
			"layer shell init requires bridge and display");
		return false;
	}
	if (bridge->layer_shell != NULL ||
			bridge->new_layer_surface.link.next != NULL) {
		wm_log_c(WM_LOG_C_ERROR, "layer_shell",
			"layer shell init requires uninitialized shell fields");
		return false;
	}
	wl_list_init(&bridge->layers);
	struct wlr_layer_shell_v1 *layer_shell =
		wlr_layer_shell_v1_create(bridge->display, WM_LAYER_SHELL_VERSION);
	if (layer_shell == NULL) {
		wm_log_c(WM_LOG_C_ERROR, "layer_shell",
			"failed to create layer shell global");
		return false;
	}
	bridge->layer_shell = layer_shell;
	WM_LISTENER_ATTACH(&bridge->new_layer_surface,
		&layer_shell->events.new_surface,
		wm_bridge_handle_new_layer_surface);
	return true;
}

void wm_bridge_layer_shell_finish(WlrBridge *bridge) {
	if (bridge == NULL) {
		return;
	}
	if (bridge->new_layer_surface.link.next != NULL) {
		WM_LISTENER_DETACH(&bridge->new_layer_surface);
	}
	if (bridge->layers.next != NULL && bridge->layers.prev != NULL) {
		WmBridgeLayer *entry = NULL;
		WmBridgeLayer *tmp = NULL;
		wl_list_for_each_safe(entry, tmp, &bridge->layers, link) {
			wm_bridge_layer_free(entry);
		}
	}
	wl_list_init(&bridge->layers);
	bridge->layer_shell = NULL;
}

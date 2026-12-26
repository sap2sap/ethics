#define _POSIX_C_SOURCE 200809L

#include "bridge_internal.h"

#include <wayland-server-core.h>
#include <wlr/types/wlr_cursor.h>
#include <wlr/types/wlr_output_layout.h>
#include <wlr/types/wlr_xcursor_manager.h>

#include "wm/util/log_c.h"

#define WM_BRIDGE_CURSOR_SIZE 24u
#define WM_BRIDGE_CURSOR_DEFAULT_SCALE 1.0f

static void wm_bridge_cursor_load_scale(WlrBridge *bridge, float scale) {
	if (bridge == NULL || bridge->xcursor_manager == NULL) {
		return;
	}
	if (!(scale > 0.0f)) {
		scale = WM_BRIDGE_CURSOR_DEFAULT_SCALE;
	}
	if (!wlr_xcursor_manager_load(bridge->xcursor_manager, scale)) {
		wm_log_c(WM_LOG_C_WARN, "cursor",
			"failed to load xcursor theme at scale %.2f", scale);
	}
}

WM_LISTENER_CALLBACK(wm_bridge_handle_layout_add) {
	WlrBridge *bridge = WM_LISTENER_CONTAINER(listener, cursor_layout_add);
	struct wlr_output_layout_output *layout_output = data;
	if (bridge == NULL || layout_output == NULL ||
			layout_output->output == NULL) {
		return;
	}
	wm_bridge_cursor_load_scale(bridge,
		layout_output->output->scale);
}

bool wm_bridge_cursor_init(WlrBridge *bridge) {
	if (bridge == NULL || bridge->output_layout == NULL) {
		wm_log_c(WM_LOG_C_ERROR, "cursor",
			"cursor init requires bridge and output layout");
		return false;
	}
	if (bridge->cursor != NULL || bridge->xcursor_manager != NULL) {
		wm_log_c(WM_LOG_C_ERROR, "cursor",
			"cursor init requires uninitialized cursor");
		return false;
	}
	struct wlr_cursor *cursor = wlr_cursor_create();
	if (cursor == NULL) {
		wm_log_c(WM_LOG_C_ERROR, "cursor", "failed to create cursor");
		return false;
	}
	struct wlr_xcursor_manager *manager = wlr_xcursor_manager_create(NULL,
		WM_BRIDGE_CURSOR_SIZE);
	if (manager == NULL) {
		wm_log_c(WM_LOG_C_ERROR, "cursor",
			"failed to create xcursor manager");
		wlr_cursor_destroy(cursor);
		return false;
	}
	bridge->cursor = cursor;
	bridge->xcursor_manager = manager;
	wlr_cursor_attach_output_layout(cursor, bridge->output_layout);
	wm_bridge_cursor_load_scale(bridge, WM_BRIDGE_CURSOR_DEFAULT_SCALE);
	struct wlr_output_layout_output *layout_output = NULL;
	wl_list_for_each(layout_output, &bridge->output_layout->outputs, link) {
		if (layout_output->output != NULL) {
			wm_bridge_cursor_load_scale(bridge,
				layout_output->output->scale);
		}
	}
	WM_LISTENER_ATTACH(&bridge->cursor_layout_add,
		&bridge->output_layout->events.add,
		wm_bridge_handle_layout_add);
	wlr_cursor_set_xcursor(cursor, manager, "default");
	wm_log_c(WM_LOG_C_DEBUG, "cursor",
		"cursor and xcursor manager attached to output layout");
	return true;
}

void wm_bridge_cursor_finish(WlrBridge *bridge) {
	if (bridge == NULL) {
		return;
	}
	if (bridge->cursor_layout_add.link.next != NULL) {
		WM_LISTENER_DETACH(&bridge->cursor_layout_add);
	}
	if (bridge->xcursor_manager != NULL) {
		wlr_xcursor_manager_destroy(bridge->xcursor_manager);
		bridge->xcursor_manager = NULL;
	}
	if (bridge->cursor != NULL) {
		wlr_cursor_destroy(bridge->cursor);
		bridge->cursor = NULL;
	}
}

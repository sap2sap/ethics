#define _POSIX_C_SOURCE 200809L

#include "bridge_internal.h"

#include <string.h>

#include <wayland-server-core.h>
#include <wlr/types/wlr_cursor.h>
#include <wlr/types/wlr_cursor_shape_v1.h>
#include <wlr/types/wlr_output_layout.h>
#include <wlr/types/wlr_pointer.h>
#include <wlr/types/wlr_seat.h>
#include <wlr/types/wlr_xcursor_manager.h>

#include "wm/util/log_c.h"

#define WM_BRIDGE_CURSOR_SIZE 24u
#define WM_BRIDGE_CURSOR_DEFAULT_SCALE 1.0f
#define WM_BRIDGE_CURSOR_SHAPE_VERSION 1u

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

static void wm_bridge_cursor_queue_flush(WlrBridge *bridge) {
	if (bridge == NULL || bridge->pointer_queue_count == 0) {
		return;
	}
	uint32_t count = bridge->pointer_queue_count;
	WmBridgePointerEvent pending[WM_BRIDGE_POINTER_QUEUE_CAP];
	memcpy(pending, bridge->pointer_queue,
		(size_t)count * sizeof(pending[0]));
	bridge->pointer_queue_count = 0;
	for (uint32_t i = 0; i < count; ++i) {
		switch (pending[i].type) {
		case WM_EVENT_POINTER_MOTION: {
			WmPointerMotionEvent pod = pending[i].payload.motion;
			WM_BRIDGE_EMIT_POD(bridge, WM_EVENT_POINTER_MOTION, 0, pod);
			break;
		}
		case WM_EVENT_POINTER_BUTTON: {
			WmPointerButtonEvent pod = pending[i].payload.button;
			WM_BRIDGE_EMIT_POD(bridge, WM_EVENT_POINTER_BUTTON, 0, pod);
			break;
		}
		case WM_EVENT_POINTER_AXIS: {
			WmPointerAxisEvent pod = pending[i].payload.axis;
			WM_BRIDGE_EMIT_POD(bridge, WM_EVENT_POINTER_AXIS, 0, pod);
			break;
		}
		default:
			break;
		}
	}
}

static void wm_bridge_cursor_queue_push(WlrBridge *bridge,
		const WmBridgePointerEvent *entry) {
	if (bridge == NULL || entry == NULL) {
		return;
	}
	if (bridge->pointer_queue_count >= WM_BRIDGE_POINTER_QUEUE_CAP) {
		wm_bridge_cursor_queue_flush(bridge);
	}
	bridge->pointer_queue[bridge->pointer_queue_count++] = *entry;
}

WM_LISTENER_CALLBACK(wm_bridge_handle_cursor_motion) {
	WlrBridge *bridge = WM_LISTENER_CONTAINER(listener, cursor_motion);
	struct wlr_pointer_motion_event *event = data;
	if (bridge == NULL || bridge->cursor == NULL || event == NULL) {
		return;
	}
	struct wlr_input_device *device =
		event->pointer != NULL ? &event->pointer->base : NULL;
	wlr_cursor_move(bridge->cursor, device, event->delta_x,
		event->delta_y);
	WmBridgePointerEvent entry = {0};
	entry.type = WM_EVENT_POINTER_MOTION;
	entry.payload.motion.time_msec = event->time_msec;
	entry.payload.motion.x = bridge->cursor->x;
	entry.payload.motion.y = bridge->cursor->y;
	entry.payload.motion.dx = event->delta_x;
	entry.payload.motion.dy = event->delta_y;
	wm_bridge_cursor_queue_push(bridge, &entry);
}

WM_LISTENER_CALLBACK(wm_bridge_handle_cursor_motion_absolute) {
	WlrBridge *bridge = WM_LISTENER_CONTAINER(listener,
		cursor_motion_absolute);
	struct wlr_pointer_motion_absolute_event *event = data;
	if (bridge == NULL || bridge->cursor == NULL || event == NULL) {
		return;
	}
	struct wlr_input_device *device =
		event->pointer != NULL ? &event->pointer->base : NULL;
	wlr_cursor_warp_absolute(bridge->cursor, device, event->x, event->y);
	WmBridgePointerEvent entry = {0};
	entry.type = WM_EVENT_POINTER_MOTION;
	entry.payload.motion.time_msec = event->time_msec;
	entry.payload.motion.x = bridge->cursor->x;
	entry.payload.motion.y = bridge->cursor->y;
	entry.payload.motion.dx = 0.0;
	entry.payload.motion.dy = 0.0;
	wm_bridge_cursor_queue_push(bridge, &entry);
}

WM_LISTENER_CALLBACK(wm_bridge_handle_cursor_button) {
	WlrBridge *bridge = WM_LISTENER_CONTAINER(listener, cursor_button);
	struct wlr_pointer_button_event *event = data;
	if (bridge == NULL || bridge->cursor == NULL || event == NULL) {
		return;
	}
	WmBridgePointerEvent entry = {0};
	entry.type = WM_EVENT_POINTER_BUTTON;
	entry.payload.button.time_msec = event->time_msec;
	entry.payload.button.button = event->button;
	entry.payload.button.pressed =
		event->state == WL_POINTER_BUTTON_STATE_PRESSED;
	entry.payload.button.x = bridge->cursor->x;
	entry.payload.button.y = bridge->cursor->y;
	wm_bridge_cursor_queue_push(bridge, &entry);
}

WM_LISTENER_CALLBACK(wm_bridge_handle_cursor_axis) {
	WlrBridge *bridge = WM_LISTENER_CONTAINER(listener, cursor_axis);
	struct wlr_pointer_axis_event *event = data;
	if (bridge == NULL || bridge->cursor == NULL || event == NULL) {
		return;
	}
	WmBridgePointerEvent entry = {0};
	entry.type = WM_EVENT_POINTER_AXIS;
	entry.payload.axis.time_msec = event->time_msec;
	entry.payload.axis.axis = (uint32_t)event->orientation;
	entry.payload.axis.value = event->delta;
	entry.payload.axis.x = bridge->cursor->x;
	entry.payload.axis.y = bridge->cursor->y;
	wm_bridge_cursor_queue_push(bridge, &entry);
}

WM_LISTENER_CALLBACK(wm_bridge_handle_cursor_frame) {
	(void)data;
	WlrBridge *bridge = WM_LISTENER_CONTAINER(listener, cursor_frame);
	if (bridge == NULL) {
		return;
	}
	wm_bridge_cursor_queue_flush(bridge);
}

WM_LISTENER_CALLBACK(wm_bridge_handle_cursor_shape_set_shape) {
	WlrBridge *bridge = WM_LISTENER_CONTAINER(listener,
		cursor_shape_set_shape);
	struct wlr_cursor_shape_manager_v1_request_set_shape_event *event =
		data;
	if (bridge == NULL || bridge->cursor == NULL ||
			bridge->xcursor_manager == NULL || event == NULL) {
		return;
	}
	if (event->device_type !=
			WLR_CURSOR_SHAPE_MANAGER_V1_DEVICE_TYPE_POINTER) {
		return;
	}
	if (bridge->seat == NULL ||
			bridge->seat->pointer_state.focused_client !=
			event->seat_client) {
		return;
	}
	const char *name = wlr_cursor_shape_v1_name(event->shape);
	if (name == NULL) {
		return;
	}
	wlr_cursor_set_xcursor(bridge->cursor, bridge->xcursor_manager, name);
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
	if (bridge == NULL || bridge->display == NULL ||
			bridge->output_layout == NULL) {
		wm_log_c(WM_LOG_C_ERROR, "cursor",
			"cursor init requires bridge, display and output layout");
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
	struct wlr_cursor_shape_manager_v1 *shape_manager =
		wlr_cursor_shape_manager_v1_create(bridge->display,
			WM_BRIDGE_CURSOR_SHAPE_VERSION);
	if (shape_manager == NULL) {
		wm_log_c(WM_LOG_C_ERROR, "cursor",
			"failed to create cursor shape manager");
		wlr_xcursor_manager_destroy(manager);
		wlr_cursor_destroy(cursor);
		return false;
	}
	bridge->cursor = cursor;
	bridge->xcursor_manager = manager;
	bridge->cursor_shape_manager = shape_manager;
	wlr_cursor_attach_output_layout(cursor, bridge->output_layout);
	wm_bridge_cursor_load_scale(bridge, WM_BRIDGE_CURSOR_DEFAULT_SCALE);
	struct wlr_output_layout_output *layout_output = NULL;
	wl_list_for_each(layout_output, &bridge->output_layout->outputs, link) {
		if (layout_output->output != NULL) {
			wm_bridge_cursor_load_scale(bridge,
				layout_output->output->scale);
		}
	}
	WM_LISTENER_ATTACH(&bridge->cursor_shape_set_shape,
		&shape_manager->events.request_set_shape,
		wm_bridge_handle_cursor_shape_set_shape);
	WM_LISTENER_ATTACH(&bridge->cursor_layout_add,
		&bridge->output_layout->events.add,
		wm_bridge_handle_layout_add);
	WM_LISTENER_ATTACH(&bridge->cursor_motion, &cursor->events.motion,
		wm_bridge_handle_cursor_motion);
	WM_LISTENER_ATTACH(&bridge->cursor_motion_absolute,
		&cursor->events.motion_absolute,
		wm_bridge_handle_cursor_motion_absolute);
	WM_LISTENER_ATTACH(&bridge->cursor_button, &cursor->events.button,
		wm_bridge_handle_cursor_button);
	WM_LISTENER_ATTACH(&bridge->cursor_axis, &cursor->events.axis,
		wm_bridge_handle_cursor_axis);
	WM_LISTENER_ATTACH(&bridge->cursor_frame, &cursor->events.frame,
		wm_bridge_handle_cursor_frame);
	wlr_cursor_set_xcursor(cursor, manager, "default");
	wm_log_c(WM_LOG_C_DEBUG, "cursor",
		"cursor and xcursor manager attached to output layout");
	return true;
}

void wm_bridge_cursor_finish(WlrBridge *bridge) {
	if (bridge == NULL) {
		return;
	}
	if (bridge->cursor_shape_set_shape.link.next != NULL) {
		WM_LISTENER_DETACH(&bridge->cursor_shape_set_shape);
	}
	if (bridge->cursor_layout_add.link.next != NULL) {
		WM_LISTENER_DETACH(&bridge->cursor_layout_add);
	}
	if (bridge->cursor_motion.link.next != NULL) {
		WM_LISTENER_DETACH(&bridge->cursor_motion);
	}
	if (bridge->cursor_motion_absolute.link.next != NULL) {
		WM_LISTENER_DETACH(&bridge->cursor_motion_absolute);
	}
	if (bridge->cursor_button.link.next != NULL) {
		WM_LISTENER_DETACH(&bridge->cursor_button);
	}
	if (bridge->cursor_axis.link.next != NULL) {
		WM_LISTENER_DETACH(&bridge->cursor_axis);
	}
	if (bridge->cursor_frame.link.next != NULL) {
		WM_LISTENER_DETACH(&bridge->cursor_frame);
	}
	bridge->pointer_queue_count = 0;
	bridge->cursor_shape_manager = NULL;
	if (bridge->xcursor_manager != NULL) {
		wlr_xcursor_manager_destroy(bridge->xcursor_manager);
		bridge->xcursor_manager = NULL;
	}
	if (bridge->cursor != NULL) {
		wlr_cursor_destroy(bridge->cursor);
		bridge->cursor = NULL;
	}
}

bool wlr_bridge_cursor_warp(WlrBridge *bridge, double x, double y) {
	if (bridge == NULL || bridge->cursor == NULL) {
		return false;
	}
	return wlr_cursor_warp(bridge->cursor, NULL, x, y);
}

#include "bridge_internal.h"

#include <wayland-server-core.h>
#include <wlr/backend.h>
#include <wlr/types/wlr_cursor.h>
#include <wlr/types/wlr_input_device.h>

#include "wm/util/log_c.h"

static void wm_bridge_input_log_device(const char *type,
		const struct wlr_input_device *device) {
	const char *name = device->name != NULL ? device->name : "<unnamed>";
	wm_log_c(WM_LOG_C_DEBUG, "input", "new %s: %s", type, name);
}

static void wm_bridge_input_handle_keyboard(WlrBridge *bridge,
		struct wlr_input_device *device) {
	wm_bridge_input_log_device("keyboard", device);
	wm_bridge_seat_attach_device(bridge, device);
}

static void wm_bridge_input_handle_pointer(WlrBridge *bridge,
		struct wlr_input_device *device) {
	wm_bridge_input_log_device("pointer", device);
	if (bridge->cursor != NULL) {
		wlr_cursor_attach_input_device(bridge->cursor, device);
	}
	wm_bridge_seat_attach_device(bridge, device);
}

static void wm_bridge_input_handle_touch(WlrBridge *bridge,
		struct wlr_input_device *device) {
	wm_bridge_input_log_device("touch", device);
	wm_bridge_seat_attach_device(bridge, device);
}

static void wm_bridge_input_handle_tablet(WlrBridge *bridge,
		struct wlr_input_device *device) {
	(void)bridge;
	wm_bridge_input_log_device("tablet", device);
}

static void wm_bridge_input_handle_switch(WlrBridge *bridge,
		struct wlr_input_device *device) {
	(void)bridge;
	wm_bridge_input_log_device("switch", device);
}

WM_LISTENER_CALLBACK(wm_bridge_handle_new_input) {
	WlrBridge *bridge = WM_LISTENER_CONTAINER(listener, new_input);
	struct wlr_input_device *device = data;
	if (bridge == NULL || device == NULL) {
		return;
	}
	switch (device->type) {
	case WLR_INPUT_DEVICE_KEYBOARD:
		wm_bridge_input_handle_keyboard(bridge, device);
		break;
	case WLR_INPUT_DEVICE_POINTER:
		wm_bridge_input_handle_pointer(bridge, device);
		break;
	case WLR_INPUT_DEVICE_TOUCH:
		wm_bridge_input_handle_touch(bridge, device);
		break;
	case WLR_INPUT_DEVICE_TABLET:
		wm_bridge_input_handle_tablet(bridge, device);
		break;
	case WLR_INPUT_DEVICE_SWITCH:
		wm_bridge_input_handle_switch(bridge, device);
		break;
	default:
		break;
	}
}

bool wm_bridge_input_init(WlrBridge *bridge) {
	if (bridge == NULL || bridge->backend == NULL) {
		wm_log_c(WM_LOG_C_ERROR, "input",
			"input init requires bridge and backend");
		return false;
	}
	if (bridge->new_input.link.next != NULL) {
		WM_LISTENER_DETACH(&bridge->new_input);
	}
	WM_LISTENER_ATTACH(&bridge->new_input, &bridge->backend->events.new_input,
		wm_bridge_handle_new_input);
	return true;
}

void wm_bridge_input_finish(WlrBridge *bridge) {
	if (bridge == NULL) {
		return;
	}
	if (bridge->new_input.link.next != NULL) {
		WM_LISTENER_DETACH(&bridge->new_input);
	}
}

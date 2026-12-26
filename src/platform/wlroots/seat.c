#include "bridge_internal.h"

#include <stdlib.h>

#include <wayland-server-core.h>
#include <wlr/backend.h>
#include <wlr/types/wlr_input_device.h>
#include <wlr/types/wlr_seat.h>

#include "wm/util/log_c.h"

typedef struct WmBridgeSeatDevice {
	struct wl_list link;
	WlrBridge *bridge;
	struct wlr_input_device *device;
	struct wl_listener destroy;
} WmBridgeSeatDevice;

WM_LISTENER_CALLBACK(wm_bridge_handle_seat_device_destroy) {
	(void)data;
	WmBridgeSeatDevice *entry =
		(WmBridgeSeatDevice *)((char *)listener -
			offsetof(WmBridgeSeatDevice, destroy));
	if (entry == NULL) {
		return;
	}
	WlrBridge *bridge = entry->bridge;
	wl_list_remove(&entry->link);
	wl_list_remove(&entry->destroy.link);
	wl_list_init(&entry->destroy.link);
	entry->destroy.notify = NULL;
	free(entry);
	if (bridge != NULL) {
		wm_bridge_seat_update_capabilities(bridge);
	}
}

WM_LISTENER_CALLBACK(wm_bridge_handle_seat_new_input) {
	WlrBridge *bridge = WM_LISTENER_CONTAINER(listener, seat_new_input);
	struct wlr_input_device *device = data;
	if (bridge == NULL || device == NULL || bridge->seat == NULL) {
		return;
	}
	WmBridgeSeatDevice *entry = calloc(1, sizeof(*entry));
	if (entry == NULL) {
		wm_log_c(WM_LOG_C_ERROR, "seat",
			"failed to track input device for seat capabilities");
		return;
	}
	entry->bridge = bridge;
	entry->device = device;
	wl_list_insert(bridge->seat_devices.prev, &entry->link);
	WM_LISTENER_ATTACH(&entry->destroy, &device->events.destroy,
		wm_bridge_handle_seat_device_destroy);
	wm_bridge_seat_update_capabilities(bridge);
}

bool wm_bridge_seat_init(WlrBridge *bridge) {
	if (bridge == NULL || bridge->display == NULL ||
			bridge->backend == NULL) {
		wm_log_c(WM_LOG_C_ERROR, "seat",
			"seat init requires bridge, display and backend");
		return false;
	}
	if (bridge->seat != NULL) {
		wm_log_c(WM_LOG_C_ERROR, "seat",
			"seat init requires uninitialized seat");
		return false;
	}
	struct wlr_seat *seat = wlr_seat_create(bridge->display, "seat0");
	if (seat == NULL) {
		wm_log_c(WM_LOG_C_ERROR, "seat", "failed to create seat");
		return false;
	}
	bridge->seat = seat;
	WM_LISTENER_ATTACH(&bridge->seat_new_input,
		&bridge->backend->events.new_input,
		wm_bridge_handle_seat_new_input);
	wm_bridge_seat_update_capabilities(bridge);
	return true;
}

void wm_bridge_seat_finish(WlrBridge *bridge) {
	if (bridge == NULL) {
		return;
	}
	if (bridge->seat != NULL) {
		WM_LISTENER_DETACH(&bridge->seat_new_input);
		WmBridgeSeatDevice *entry = NULL;
		WmBridgeSeatDevice *tmp = NULL;
		wl_list_for_each_safe(entry, tmp, &bridge->seat_devices, link) {
			wl_list_remove(&entry->link);
			wl_list_remove(&entry->destroy.link);
			wl_list_init(&entry->destroy.link);
			entry->destroy.notify = NULL;
			free(entry);
		}
		wl_list_init(&bridge->seat_devices);
		wlr_seat_destroy(bridge->seat);
		bridge->seat = NULL;
	}
}

void wm_bridge_seat_update_capabilities(WlrBridge *bridge) {
	if (bridge == NULL || bridge->seat == NULL) {
		return;
	}
	uint32_t capabilities = 0;
	WmBridgeSeatDevice *entry = NULL;
	wl_list_for_each(entry, &bridge->seat_devices, link) {
		if (entry->device == NULL) {
			continue;
		}
		switch (entry->device->type) {
		case WLR_INPUT_DEVICE_KEYBOARD:
			capabilities |= WL_SEAT_CAPABILITY_KEYBOARD;
			break;
		case WLR_INPUT_DEVICE_POINTER:
			capabilities |= WL_SEAT_CAPABILITY_POINTER;
			break;
		case WLR_INPUT_DEVICE_TOUCH:
			capabilities |= WL_SEAT_CAPABILITY_TOUCH;
			break;
		default:
			break;
		}
	}
	wlr_seat_set_capabilities(bridge->seat, capabilities);
}

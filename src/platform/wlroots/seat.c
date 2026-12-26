#include "bridge_internal.h"

#include <stdlib.h>

#include <wayland-server-core.h>
#include <wlr/types/wlr_input_device.h>
#include <wlr/types/wlr_keyboard.h>
#include <wlr/types/wlr_seat.h>
#include <xkbcommon/xkbcommon.h>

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
	if (bridge != NULL && bridge->seat != NULL &&
			entry->device != NULL &&
			entry->device->type == WLR_INPUT_DEVICE_KEYBOARD) {
		struct wlr_keyboard *keyboard =
			wlr_keyboard_from_input_device(entry->device);
		if (keyboard != NULL &&
				wlr_seat_get_keyboard(bridge->seat) == keyboard) {
			wlr_seat_set_keyboard(bridge->seat, NULL);
		}
	}
	wl_list_remove(&entry->link);
	wl_list_remove(&entry->destroy.link);
	wl_list_init(&entry->destroy.link);
	entry->destroy.notify = NULL;
	free(entry);
	if (bridge != NULL) {
		wm_bridge_seat_update_capabilities(bridge);
	}
}

void wm_bridge_seat_attach_device(WlrBridge *bridge,
		struct wlr_input_device *device) {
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
	if (device->type == WLR_INPUT_DEVICE_KEYBOARD) {
		struct wlr_keyboard *keyboard =
			wlr_keyboard_from_input_device(device);
		if (keyboard != NULL && bridge->xkb_keymap != NULL) {
			struct xkb_keymap *keymap =
				xkb_keymap_ref(bridge->xkb_keymap);
			if (keymap == NULL ||
					!wlr_keyboard_set_keymap(keyboard, keymap)) {
				wm_log_c(WM_LOG_C_ERROR, "seat",
					"failed to set keyboard keymap");
			}
			if (keymap != NULL) {
				xkb_keymap_unref(keymap);
			}
		}
		if (keyboard != NULL) {
			wlr_seat_set_keyboard(bridge->seat, keyboard);
		}
	}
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
	struct xkb_context *xkb_context = xkb_context_new(XKB_CONTEXT_NO_FLAGS);
	if (xkb_context == NULL) {
		wm_log_c(WM_LOG_C_ERROR, "seat", "failed to create xkb context");
		return false;
	}
	struct xkb_keymap *xkb_keymap = xkb_keymap_new_from_names2(xkb_context,
		NULL, XKB_KEYMAP_FORMAT_TEXT_V1, XKB_KEYMAP_COMPILE_NO_FLAGS);
	if (xkb_keymap == NULL) {
		wm_log_c(WM_LOG_C_ERROR, "seat", "failed to create default keymap");
		xkb_context_unref(xkb_context);
		return false;
	}
	struct wlr_seat *seat = wlr_seat_create(bridge->display, "seat0");
	if (seat == NULL) {
		wm_log_c(WM_LOG_C_ERROR, "seat", "failed to create seat");
		xkb_keymap_unref(xkb_keymap);
		xkb_context_unref(xkb_context);
		return false;
	}
	bridge->xkb_context = xkb_context;
	bridge->xkb_keymap = xkb_keymap;
	bridge->seat = seat;
	wm_bridge_seat_update_capabilities(bridge);
	return true;
}

void wm_bridge_seat_finish(WlrBridge *bridge) {
	if (bridge == NULL) {
		return;
	}
	if (bridge->seat != NULL) {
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
	if (bridge->xkb_keymap != NULL) {
		xkb_keymap_unref(bridge->xkb_keymap);
		bridge->xkb_keymap = NULL;
	}
	if (bridge->xkb_context != NULL) {
		xkb_context_unref(bridge->xkb_context);
		bridge->xkb_context = NULL;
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

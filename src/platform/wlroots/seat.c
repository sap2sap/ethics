#define _POSIX_C_SOURCE 200809L

#include "bridge_internal.h"

#include <stdlib.h>
#include <time.h>

#include <wayland-server-core.h>
#include <wlr/types/wlr_cursor.h>
#include <wlr/types/wlr_input_device.h>
#include <wlr/types/wlr_keyboard.h>
#include <wlr/types/wlr_data_device.h>
#include <wlr/types/wlr_primary_selection.h>
#include <wlr/types/wlr_seat.h>
#include <wlr/types/wlr_compositor.h>
#include <xkbcommon/xkbcommon.h>

#include "wm/util/log_c.h"

#define WM_BRIDGE_KEY_REPEAT_RATE_HZ 25
#define WM_BRIDGE_KEY_REPEAT_DELAY_MS 600

typedef struct WmBridgeSeatDevice {
	struct wl_list link;
	WlrBridge *bridge;
	struct wlr_input_device *device;
	struct wlr_keyboard *keyboard;
	struct wl_listener destroy;
	struct wl_listener key;
	struct wl_listener modifiers;
	bool keyboard_listeners_attached;
} WmBridgeSeatDevice;

static uint32_t wm_bridge_monotonic_msec(void) {
	struct timespec ts;
	if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0) {
		return 0;
	}
	return (uint32_t)((uint64_t)ts.tv_sec * 1000u +
		(uint64_t)ts.tv_nsec / 1000000u);
}

static int wm_bridge_seat_repeat_interval_msec(int32_t rate_hz) {
	if (rate_hz <= 0) {
		return 0;
	}
	int interval = (int)(1000 / rate_hz);
	return interval > 0 ? interval : 1;
}

static void wm_bridge_seat_repeat_stop(WlrBridge *bridge) {
	if (bridge == NULL) {
		return;
	}
	bridge->key_repeat_active = false;
	bridge->key_repeat_keyboard = NULL;
	bridge->key_repeat_keycode = 0;
	bridge->key_repeat_keysym = 0;
	bridge->key_repeat_modifiers = 0;
	if (bridge->key_repeat_timer != NULL) {
		wl_event_source_timer_update(bridge->key_repeat_timer, 0);
	}
}

static void wm_bridge_seat_repeat_destroy(WlrBridge *bridge) {
	if (bridge == NULL) {
		return;
	}
	wm_bridge_seat_repeat_stop(bridge);
	if (bridge->key_repeat_timer != NULL) {
		wl_event_source_remove(bridge->key_repeat_timer);
		bridge->key_repeat_timer = NULL;
	}
}

static int wm_bridge_seat_repeat_timer_cb(void *data) {
	WlrBridge *bridge = data;
	if (bridge == NULL || !bridge->key_repeat_active) {
		return 0;
	}
	struct wlr_keyboard *keyboard = bridge->key_repeat_keyboard;
	if (keyboard == NULL || bridge->seat == NULL ||
			bridge->key_repeat_timer == NULL) {
		wm_bridge_seat_repeat_stop(bridge);
		return 0;
	}
	int interval = wm_bridge_seat_repeat_interval_msec(
		keyboard->repeat_info.rate);
	if (interval <= 0) {
		wm_bridge_seat_repeat_stop(bridge);
		return 0;
	}
	if (wl_event_source_timer_update(bridge->key_repeat_timer,
			interval) != 0) {
		wm_log_c(WM_LOG_C_ERROR, "seat",
			"failed to re-arm key repeat timer");
		wm_bridge_seat_repeat_stop(bridge);
		return 0;
	}
	WmKeyEvent key_event = {0};
	key_event.time_msec = wm_bridge_monotonic_msec();
	key_event.keycode = bridge->key_repeat_keycode;
	key_event.keysym = bridge->key_repeat_keysym;
	key_event.modifiers = bridge->key_repeat_modifiers;
	key_event.pressed = true;
	WM_BRIDGE_EMIT_POD(bridge, WM_EVENT_KEY, 0, key_event);
	return 0;
}

static void wm_bridge_seat_repeat_arm(WlrBridge *bridge,
		struct wlr_keyboard *keyboard,
		const WmKeyEvent *key_event) {
	if (bridge == NULL || keyboard == NULL || key_event == NULL) {
		return;
	}
	if (wm_bridge_seat_repeat_interval_msec(
			keyboard->repeat_info.rate) <= 0) {
		wm_bridge_seat_repeat_stop(bridge);
		return;
	}
	int delay = keyboard->repeat_info.delay > 0
		? keyboard->repeat_info.delay
		: 1;
	if (bridge->key_repeat_timer == NULL) {
		if (bridge->event_loop == NULL) {
			wm_log_c(WM_LOG_C_ERROR, "seat",
				"key repeat requires event loop");
			return;
		}
		bridge->key_repeat_timer = wl_event_loop_add_timer(
			bridge->event_loop, wm_bridge_seat_repeat_timer_cb,
			bridge);
		if (bridge->key_repeat_timer == NULL) {
			wm_log_c(WM_LOG_C_ERROR, "seat",
				"failed to add key repeat timer");
			return;
		}
	}
	bridge->key_repeat_keyboard = keyboard;
	bridge->key_repeat_keycode = key_event->keycode;
	bridge->key_repeat_keysym = key_event->keysym;
	bridge->key_repeat_modifiers = key_event->modifiers;
	bridge->key_repeat_active = true;
	if (wl_event_source_timer_update(bridge->key_repeat_timer,
			delay) != 0) {
		wm_log_c(WM_LOG_C_ERROR, "seat",
			"failed to arm key repeat timer");
		wm_bridge_seat_repeat_stop(bridge);
	}
}

static void wm_bridge_seat_detach_keyboard_listeners(
		WmBridgeSeatDevice *entry) {
	if (entry == NULL || !entry->keyboard_listeners_attached) {
		return;
	}
	WM_LISTENER_DETACH(&entry->key);
	WM_LISTENER_DETACH(&entry->modifiers);
	entry->keyboard_listeners_attached = false;
}

WM_LISTENER_CALLBACK(wm_bridge_handle_seat_request_set_cursor) {
	WlrBridge *bridge = WM_LISTENER_CONTAINER(listener,
		seat_request_set_cursor);
	struct wlr_seat_pointer_request_set_cursor_event *event = data;
	if (bridge == NULL || bridge->seat == NULL ||
			bridge->cursor == NULL || event == NULL) {
		return;
	}
	if (bridge->seat->pointer_state.focused_client !=
			event->seat_client) {
		return;
	}
	wlr_cursor_set_surface(bridge->cursor, event->surface,
		event->hotspot_x, event->hotspot_y);
}

WM_LISTENER_CALLBACK(wm_bridge_handle_seat_request_set_selection) {
	WlrBridge *bridge = WM_LISTENER_CONTAINER(listener,
		seat_request_set_selection);
	struct wlr_seat_request_set_selection_event *event = data;
	if (bridge == NULL || bridge->seat == NULL || event == NULL) {
		return;
	}
	wlr_seat_set_selection(bridge->seat, event->source, event->serial);
}

WM_LISTENER_CALLBACK(wm_bridge_handle_seat_request_set_primary_selection) {
	WlrBridge *bridge = WM_LISTENER_CONTAINER(listener,
		seat_request_set_primary_selection);
	struct wlr_seat_request_set_primary_selection_event *event = data;
	if (bridge == NULL || bridge->seat == NULL || event == NULL) {
		return;
	}
	wlr_seat_set_primary_selection(bridge->seat, event->source,
		event->serial);
}

WM_LISTENER_CALLBACK(wm_bridge_handle_keyboard_key) {
	WmBridgeSeatDevice *entry = (WmBridgeSeatDevice *)((char *)listener -
		offsetof(WmBridgeSeatDevice, key));
	struct wlr_keyboard_key_event *event = data;
	if (entry == NULL || entry->bridge == NULL ||
			entry->keyboard == NULL || event == NULL) {
		return;
	}
	struct wlr_keyboard *keyboard = entry->keyboard;
	WmKeyEvent key_event = {0};
	key_event.time_msec = event->time_msec;
	key_event.keycode = event->keycode;
	if (keyboard->xkb_state != NULL) {
		key_event.keysym = (uint32_t)xkb_state_key_get_one_sym(
			keyboard->xkb_state, event->keycode + 8u);
	}
	key_event.modifiers = wlr_keyboard_get_modifiers(keyboard);
	key_event.pressed = event->state == WL_KEYBOARD_KEY_STATE_PRESSED;
	if (key_event.pressed) {
		wm_bridge_seat_repeat_arm(entry->bridge, keyboard, &key_event);
	} else {
		wm_bridge_seat_repeat_stop(entry->bridge);
	}
	WM_BRIDGE_EMIT_POD(entry->bridge, WM_EVENT_KEY, 0, key_event);
}

WM_LISTENER_CALLBACK(wm_bridge_handle_keyboard_modifiers) {
	(void)data;
	WmBridgeSeatDevice *entry = (WmBridgeSeatDevice *)((char *)listener -
		offsetof(WmBridgeSeatDevice, modifiers));
	if (entry == NULL || entry->bridge == NULL ||
			entry->keyboard == NULL) {
		return;
	}
	WmModifiersEvent modifiers_event = {0};
	modifiers_event.time_msec = wm_bridge_monotonic_msec();
	modifiers_event.modifiers =
		wlr_keyboard_get_modifiers(entry->keyboard);
	WM_BRIDGE_EMIT_POD(entry->bridge, WM_EVENT_KEY_MODIFIERS, 0,
		modifiers_event);
}

static void wm_bridge_seat_attach_keyboard_listeners(
		WmBridgeSeatDevice *entry) {
	if (entry == NULL || entry->keyboard == NULL ||
			entry->keyboard_listeners_attached) {
		return;
	}
	WM_LISTENER_ATTACH(&entry->key, &entry->keyboard->events.key,
		wm_bridge_handle_keyboard_key);
	WM_LISTENER_ATTACH(&entry->modifiers,
		&entry->keyboard->events.modifiers,
		wm_bridge_handle_keyboard_modifiers);
	entry->keyboard_listeners_attached = true;
}

WM_LISTENER_CALLBACK(wm_bridge_handle_seat_device_destroy) {
	(void)data;
	WmBridgeSeatDevice *entry =
		(WmBridgeSeatDevice *)((char *)listener -
			offsetof(WmBridgeSeatDevice, destroy));
	if (entry == NULL) {
		return;
	}
	WlrBridge *bridge = entry->bridge;
	if (bridge != NULL && entry->keyboard != NULL &&
			bridge->key_repeat_keyboard == entry->keyboard) {
		wm_bridge_seat_repeat_stop(bridge);
	}
	wm_bridge_seat_detach_keyboard_listeners(entry);
	if (bridge != NULL && bridge->seat != NULL &&
			entry->device != NULL &&
			entry->device->type == WLR_INPUT_DEVICE_KEYBOARD) {
		struct wlr_keyboard *keyboard = entry->keyboard;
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
		entry->keyboard = keyboard;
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
			wlr_keyboard_set_repeat_info(keyboard,
				WM_BRIDGE_KEY_REPEAT_RATE_HZ,
				WM_BRIDGE_KEY_REPEAT_DELAY_MS);
			wlr_seat_set_keyboard(bridge->seat, keyboard);
		}
		wm_bridge_seat_attach_keyboard_listeners(entry);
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
	WM_LISTENER_ATTACH(&bridge->seat_request_set_cursor,
		&seat->events.request_set_cursor,
		wm_bridge_handle_seat_request_set_cursor);
	WM_LISTENER_ATTACH(&bridge->seat_request_set_selection,
		&seat->events.request_set_selection,
		wm_bridge_handle_seat_request_set_selection);
	WM_LISTENER_ATTACH(&bridge->seat_request_set_primary_selection,
		&seat->events.request_set_primary_selection,
		wm_bridge_handle_seat_request_set_primary_selection);
	wm_bridge_seat_update_capabilities(bridge);
	return true;
}

void wm_bridge_seat_finish(WlrBridge *bridge) {
	if (bridge == NULL) {
		return;
	}
	wm_bridge_seat_repeat_destroy(bridge);
	if (bridge->seat != NULL) {
		WmBridgeSeatDevice *entry = NULL;
		WmBridgeSeatDevice *tmp = NULL;
		wl_list_for_each_safe(entry, tmp, &bridge->seat_devices, link) {
			wm_bridge_seat_detach_keyboard_listeners(entry);
			wl_list_remove(&entry->link);
			wl_list_remove(&entry->destroy.link);
			wl_list_init(&entry->destroy.link);
			entry->destroy.notify = NULL;
			free(entry);
		}
		wl_list_init(&bridge->seat_devices);
		if (bridge->seat_request_set_cursor.link.next != NULL) {
			WM_LISTENER_DETACH(&bridge->seat_request_set_cursor);
		}
		if (bridge->seat_request_set_selection.link.next != NULL) {
			WM_LISTENER_DETACH(&bridge->seat_request_set_selection);
		}
		if (bridge->seat_request_set_primary_selection.link.next != NULL) {
			WM_LISTENER_DETACH(
				&bridge->seat_request_set_primary_selection);
		}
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

static struct wlr_surface *wm_bridge_seat_lookup_surface(WlrBridge *bridge,
		uint64_t surface_id) {
	if (bridge == NULL || bridge->seat == NULL || surface_id == 0) {
		return NULL;
	}
	void *value = NULL;
	if (!wm_id_table_validate(&bridge->surface_ids, surface_id, &value)) {
		return NULL;
	}
	return value;
}

bool wlr_bridge_seat_pointer_enter(WlrBridge *bridge, uint64_t surface_id,
		double sx, double sy) {
	struct wlr_surface *surface =
		wm_bridge_seat_lookup_surface(bridge, surface_id);
	if (surface == NULL) {
		return false;
	}
	if (bridge->seat->pointer_state.focused_surface != surface) {
		wlr_seat_pointer_notify_enter(bridge->seat, surface, sx, sy);
	}
	wlr_seat_pointer_notify_frame(bridge->seat);
	return true;
}

bool wlr_bridge_seat_pointer_leave(WlrBridge *bridge) {
	if (bridge == NULL || bridge->seat == NULL) {
		return false;
	}
	if (bridge->seat->pointer_state.focused_surface == NULL) {
		return false;
	}
	wlr_seat_pointer_clear_focus(bridge->seat);
	wlr_seat_pointer_notify_frame(bridge->seat);
	return true;
}

static bool wm_bridge_seat_pointer_focus_matches(WlrBridge *bridge,
		uint64_t surface_id) {
	struct wlr_surface *surface =
		wm_bridge_seat_lookup_surface(bridge, surface_id);
	return surface != NULL &&
		bridge->seat->pointer_state.focused_surface == surface;
}

bool wlr_bridge_seat_pointer_motion(WlrBridge *bridge, uint64_t surface_id,
		uint32_t time_msec, double sx, double sy) {
	if (!wm_bridge_seat_pointer_focus_matches(bridge, surface_id)) {
		return false;
	}
	wlr_seat_pointer_notify_motion(bridge->seat, time_msec, sx, sy);
	wlr_seat_pointer_notify_frame(bridge->seat);
	return true;
}

bool wlr_bridge_seat_pointer_button(WlrBridge *bridge, uint64_t surface_id,
		uint32_t time_msec, uint32_t button, bool pressed) {
	if (!wm_bridge_seat_pointer_focus_matches(bridge, surface_id)) {
		return false;
	}
	enum wl_pointer_button_state state = pressed
		? WL_POINTER_BUTTON_STATE_PRESSED
		: WL_POINTER_BUTTON_STATE_RELEASED;
	wlr_seat_pointer_notify_button(bridge->seat, time_msec, button, state);
	wlr_seat_pointer_notify_frame(bridge->seat);
	return true;
}

bool wlr_bridge_seat_pointer_axis(WlrBridge *bridge, uint64_t surface_id,
		uint32_t time_msec, uint32_t axis, double value) {
	if (!wm_bridge_seat_pointer_focus_matches(bridge, surface_id)) {
		return false;
	}
	wlr_seat_pointer_notify_axis(bridge->seat, time_msec,
		(enum wl_pointer_axis)axis, value, 0,
		WL_POINTER_AXIS_SOURCE_WHEEL,
		WL_POINTER_AXIS_RELATIVE_DIRECTION_IDENTICAL);
	wlr_seat_pointer_notify_frame(bridge->seat);
	return true;
}

bool wlr_bridge_seat_keyboard_enter(WlrBridge *bridge, uint64_t surface_id) {
	struct wlr_surface *surface =
		wm_bridge_seat_lookup_surface(bridge, surface_id);
	if (surface == NULL) {
		return false;
	}
	struct wlr_keyboard *keyboard = wlr_seat_get_keyboard(bridge->seat);
	const uint32_t *keycodes = NULL;
	size_t num_keycodes = 0;
	const struct wlr_keyboard_modifiers *modifiers = NULL;
	if (keyboard != NULL) {
		keycodes = keyboard->keycodes;
		num_keycodes = keyboard->num_keycodes;
		modifiers = &keyboard->modifiers;
	}
	wlr_seat_keyboard_notify_enter(bridge->seat, surface, keycodes,
		num_keycodes, modifiers);
	return true;
}

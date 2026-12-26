#include "bridge_internal.h"

#include <wayland-server-core.h>
#include <wlr/backend.h>
#include <wlr/backend/session.h>
#include <wlr/types/wlr_input_device.h>
#include <wlr/types/wlr_output.h>

#include "wm/util/log_c.h"

static const char *wm_bridge_input_type_name(enum wlr_input_device_type type) {
	switch (type) {
	case WLR_INPUT_DEVICE_KEYBOARD:
		return "keyboard";
	case WLR_INPUT_DEVICE_POINTER:
		return "pointer";
	case WLR_INPUT_DEVICE_TOUCH:
		return "touch";
	case WLR_INPUT_DEVICE_TABLET:
		return "tablet";
	case WLR_INPUT_DEVICE_TABLET_PAD:
		return "tablet-pad";
	case WLR_INPUT_DEVICE_SWITCH:
		return "switch";
	default:
		return "unknown";
	}
}

static void wm_bridge_handle_new_output(struct wl_listener *listener,
		void *data) {
	WlrBridge *bridge = wl_container_of(listener, bridge, new_output);
	struct wlr_output *output = data;
	if (bridge == NULL || output == NULL) {
		return;
	}
	const char *name = output->name != NULL ? output->name : "<unnamed>";
	wm_log_c(WM_LOG_C_DEBUG, "backend", "new output: %s", name);
}

static void wm_bridge_handle_new_input(struct wl_listener *listener,
		void *data) {
	WlrBridge *bridge = wl_container_of(listener, bridge, new_input);
	struct wlr_input_device *device = data;
	if (bridge == NULL || device == NULL) {
		return;
	}
	const char *name = device->name != NULL ? device->name : "<unnamed>";
	wm_log_c(WM_LOG_C_DEBUG, "backend", "new input: %s (%s)", name,
		wm_bridge_input_type_name(device->type));
}

bool wm_bridge_backend_init(WlrBridge *bridge) {
	if (bridge == NULL || bridge->event_loop == NULL) {
		return false;
	}
	if (bridge->backend != NULL || bridge->session != NULL) {
		return false;
	}

	struct wlr_session *session = NULL;
	struct wlr_backend *backend =
		wlr_backend_autocreate(bridge->event_loop, &session);
	if (backend == NULL) {
		wm_log_c(WM_LOG_C_ERROR, "backend", "failed to autocreate backend");
		return false;
	}

	bridge->backend = backend;
	bridge->session = session;
	wl_list_init(&bridge->new_output.link);
	wl_list_init(&bridge->new_input.link);
	bridge->new_output.notify = wm_bridge_handle_new_output;
	bridge->new_input.notify = wm_bridge_handle_new_input;
	wl_signal_add(&backend->events.new_output, &bridge->new_output);
	wl_signal_add(&backend->events.new_input, &bridge->new_input);

	wm_log_c(WM_LOG_C_DEBUG, "backend", "backend autocreated%s",
		session != NULL ? " with session" : " without session");
	return true;
}

void wm_bridge_backend_finish(WlrBridge *bridge) {
	if (bridge == NULL) {
		return;
	}
	if (bridge->backend != NULL) {
		wl_list_remove(&bridge->new_output.link);
		wl_list_remove(&bridge->new_input.link);
		wlr_backend_destroy(bridge->backend);
		bridge->backend = NULL;
	}
	if (bridge->session != NULL) {
		wlr_session_destroy(bridge->session);
		bridge->session = NULL;
	}
	wl_list_init(&bridge->new_output.link);
	wl_list_init(&bridge->new_input.link);
	bridge->new_output.notify = NULL;
	bridge->new_input.notify = NULL;
}

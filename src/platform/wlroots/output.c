#include "bridge_internal.h"

#include <wayland-server-core.h>
#include <wlr/backend.h>
#include <wlr/types/wlr_output.h>

#include "wm/util/log_c.h"

static void wm_bridge_output_enable_commit(struct wlr_output *output) {
	struct wlr_output_state state;
	wlr_output_state_init(&state);
	wlr_output_state_set_enabled(&state, true);
	struct wlr_output_mode *preferred = wlr_output_preferred_mode(output);
	if (preferred != NULL) {
		wlr_output_state_set_mode(&state, preferred);
	}
	if (!wlr_output_commit_state(output, &state)) {
		wm_log_c(WM_LOG_C_ERROR, "output", "failed to enable output %s",
			output->name != NULL ? output->name : "<unnamed>");
	} else {
		wm_log_c(WM_LOG_C_DEBUG, "output", "enabled output %s",
			output->name != NULL ? output->name : "<unnamed>");
	}
	wlr_output_state_finish(&state);
}

WM_LISTENER_CALLBACK(wm_bridge_handle_new_output) {
	WlrBridge *bridge = WM_LISTENER_CONTAINER(listener, new_output);
	struct wlr_output *output = data;
	if (bridge == NULL || output == NULL) {
		return;
	}
	const char *name = output->name != NULL ? output->name : "<unnamed>";
	if (!wlr_output_init_render(output, bridge->allocator, bridge->renderer)) {
		wm_log_c(WM_LOG_C_ERROR, "output",
			"failed to initialize render for output %s", name);
		return;
	}
	wm_log_c(WM_LOG_C_DEBUG, "output", "new output: %s", name);
	wm_bridge_output_enable_commit(output);
}

bool wm_bridge_output_init(WlrBridge *bridge) {
	if (bridge == NULL || bridge->backend == NULL) {
		return false;
	}
	WM_LISTENER_ATTACH(&bridge->new_output, &bridge->backend->events.new_output,
		wm_bridge_handle_new_output);
	return true;
}

void wm_bridge_output_finish(WlrBridge *bridge) {
	if (bridge == NULL) {
		return;
	}
	WM_LISTENER_DETACH(&bridge->new_output);
}

#include "bridge_internal.h"

#include <wayland-server-core.h>
#include <wlr/types/wlr_screencopy_v1.h>

#include "wm/util/log_c.h"

bool wm_bridge_screencopy_init(WlrBridge *bridge) {
	if (bridge == NULL || bridge->display == NULL) {
		wm_log_c(WM_LOG_C_ERROR, "screencopy",
			"screencopy init requires bridge and display");
		return false;
	}
	if (bridge->screencopy_manager != NULL) {
		wm_log_c(WM_LOG_C_ERROR, "screencopy",
			"screencopy init requires uninitialized manager field");
		return false;
	}

	struct wlr_screencopy_manager_v1 *manager =
		wlr_screencopy_manager_v1_create(bridge->display);
	if (manager == NULL) {
		wm_log_c(WM_LOG_C_ERROR, "screencopy",
			"failed to create screencopy manager global");
		return false;
	}
	bridge->screencopy_manager = manager;

	wm_log_c(WM_LOG_C_DEBUG, "screencopy",
		"screencopy manager created");
	return true;
}

void wm_bridge_screencopy_finish(WlrBridge *bridge) {
	if (bridge == NULL) {
		return;
	}
	bridge->screencopy_manager = NULL;
}

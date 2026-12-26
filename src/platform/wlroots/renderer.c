#include "bridge_internal.h"

#include <wlr/render/gles2.h>
#include <wlr/render/wlr_renderer.h>

#include "wm/util/log_c.h"

bool wm_bridge_renderer_init(WlrBridge *bridge) {
	if (bridge == NULL || bridge->backend == NULL || bridge->display == NULL) {
		return false;
	}
	if (bridge->renderer != NULL) {
		return false;
	}

	struct wlr_renderer *renderer = wlr_renderer_autocreate(bridge->backend);
	if (renderer == NULL) {
		wm_log_c(WM_LOG_C_ERROR, "renderer", "failed to autocreate renderer");
		return false;
	}
	if (!wlr_renderer_is_gles2(renderer)) {
		wm_log_c(WM_LOG_C_ERROR, "renderer", "renderer is not gles2");
		wlr_renderer_destroy(renderer);
		return false;
	}
	if (!wlr_renderer_init_wl_display(renderer, bridge->display)) {
		wm_log_c(WM_LOG_C_ERROR, "renderer",
			"failed to initialize renderer on wl_display");
		wlr_renderer_destroy(renderer);
		return false;
	}

	bridge->renderer = renderer;
	wm_log_c(WM_LOG_C_DEBUG, "renderer", "gles2 renderer created");
	return true;
}

void wm_bridge_renderer_finish(WlrBridge *bridge) {
	if (bridge == NULL) {
		return;
	}
	if (bridge->renderer != NULL) {
		wlr_renderer_destroy(bridge->renderer);
		bridge->renderer = NULL;
	}
}

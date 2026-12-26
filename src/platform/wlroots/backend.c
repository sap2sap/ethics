#define _POSIX_C_SOURCE 200809L

#include "bridge_internal.h"

#include <stdlib.h>

#include <wayland-server-core.h>
#include <wlr/backend.h>
#include <wlr/backend/session.h>
#include <wlr/types/wlr_output.h>

#include "wm/util/log_c.h"

bool wm_bridge_backend_init(WlrBridge *bridge) {
	if (bridge == NULL || bridge->event_loop == NULL) {
		return false;
	}
	if (bridge->backend != NULL || bridge->session != NULL) {
		return false;
	}

	setenv("WLR_HEADLESS_OUTPUTS", "0", 1);
	struct wlr_session *session = NULL;
	struct wlr_backend *backend =
		wlr_backend_autocreate(bridge->event_loop, &session);
	if (backend == NULL) {
		wm_log_c(WM_LOG_C_ERROR, "backend", "failed to autocreate backend");
		return false;
	}

	bridge->backend = backend;
	bridge->session = session;
	if (!wm_bridge_output_init(bridge)) {
		wlr_backend_destroy(backend);
		bridge->backend = NULL;
		bridge->session = NULL;
		if (session != NULL) {
			wlr_session_destroy(session);
		}
		return false;
	}

	wm_log_c(WM_LOG_C_DEBUG, "backend", "backend autocreated%s",
		session != NULL ? " with session" : " without session");
	return true;
}

void wm_bridge_backend_finish(WlrBridge *bridge) {
	if (bridge == NULL) {
		return;
	}
	if (bridge->backend != NULL) {
		wm_bridge_output_finish(bridge);
		wlr_backend_destroy(bridge->backend);
		bridge->backend = NULL;
	}
	if (bridge->session != NULL) {
		wlr_session_destroy(bridge->session);
		bridge->session = NULL;
	}
}

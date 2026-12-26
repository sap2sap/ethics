#include "bridge_internal.h"

#include <wayland-server-core.h>
#include <wlr/backend.h>
#include <wlr/render/allocator.h>
#include <wlr/render/wlr_renderer.h>
#include <wlr/types/wlr_compositor.h>
#include <wlr/types/wlr_data_device.h>
#include <wlr/types/wlr_primary_selection_v1.h>
#include <wlr/types/wlr_subcompositor.h>

#include "wm/util/log_c.h"

#define WM_COMPOSITOR_VERSION \
	((uint32_t)(WL_COMPOSITOR_RELEASE_SINCE_VERSION - 1u))

static void wm_bridge_core_release(WlrBridge *bridge) {
	if (bridge->allocator != NULL) {
		wlr_allocator_destroy(bridge->allocator);
		bridge->allocator = NULL;
	}
	bridge->compositor = NULL;
	bridge->subcompositor = NULL;
	bridge->data_device_manager = NULL;
	bridge->primary_selection_manager = NULL;
}

bool wm_bridge_core_init(WlrBridge *bridge) {
	if (bridge == NULL || bridge->display == NULL ||
			bridge->backend == NULL || bridge->renderer == NULL) {
		wm_log_c(WM_LOG_C_ERROR, "compositor",
			"core init requires bridge, display, backend and renderer");
		return false;
	}
	if (bridge->allocator != NULL || bridge->compositor != NULL ||
			bridge->subcompositor != NULL ||
			bridge->data_device_manager != NULL) {
		wm_log_c(WM_LOG_C_ERROR, "compositor",
			"core init requires uninitialized core fields");
		return false;
	}

	struct wlr_allocator *allocator =
		wlr_allocator_autocreate(bridge->backend, bridge->renderer);
	if (allocator == NULL) {
		wm_log_c(WM_LOG_C_ERROR, "compositor",
			"failed to autocreate allocator");
		return false;
	}
	bridge->allocator = allocator;

	struct wlr_compositor *compositor = wlr_compositor_create(bridge->display,
		WM_COMPOSITOR_VERSION, bridge->renderer);
	if (compositor == NULL) {
		wm_log_c(WM_LOG_C_ERROR, "compositor",
			"failed to create compositor global");
		wm_bridge_core_release(bridge);
		return false;
	}
	bridge->compositor = compositor;

	struct wlr_subcompositor *subcompositor =
		wlr_subcompositor_create(bridge->display);
	if (subcompositor == NULL) {
		wm_log_c(WM_LOG_C_ERROR, "compositor",
			"failed to create subcompositor global");
		wm_bridge_core_release(bridge);
		return false;
	}
	bridge->subcompositor = subcompositor;

	struct wlr_data_device_manager *data_device_manager =
		wlr_data_device_manager_create(bridge->display);
	if (data_device_manager == NULL) {
		wm_log_c(WM_LOG_C_ERROR, "compositor",
			"failed to create data device manager global");
		wm_bridge_core_release(bridge);
		return false;
	}
	bridge->data_device_manager = data_device_manager;

	struct wlr_primary_selection_v1_device_manager *primary_selection_manager =
		wlr_primary_selection_v1_device_manager_create(bridge->display);
	if (primary_selection_manager == NULL) {
		wm_log_c(WM_LOG_C_ERROR, "compositor",
			"failed to create primary selection device manager global");
		wm_bridge_core_release(bridge);
		return false;
	}
	bridge->primary_selection_manager = primary_selection_manager;

	wm_log_c(WM_LOG_C_DEBUG, "compositor",
		"allocator, compositor, subcompositor and data device manager created");
	return true;
}

void wm_bridge_core_finish(WlrBridge *bridge) {
	if (bridge == NULL) {
		return;
	}
	wm_bridge_core_release(bridge);
}

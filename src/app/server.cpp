#include "wm/app/server.hpp"

#include "wm/platform/wlroots_bridge.h"
#include "wm/util/log.hpp"

#include <new>

namespace {

struct ServerState {
    WlrBridge* bridge = nullptr;
    bool stop_requested = false;
};

ServerState* g_server = nullptr;

void server_pre_destroy(void* userdata) {
    ServerState* state = static_cast<ServerState*>(userdata);
    if (state != nullptr) {
        state->bridge = nullptr;
    }
    try {
        LOG_I("server", "pre-destroy hook: releasing c++ resources before bridge teardown");
    } catch (...) {
    }
}

void dispatch_output_event(const char* name, uint64_t id, const void* payload) {
    const auto* event = static_cast<const WmOutputEvent*>(payload);
    if (event == nullptr) {
        LOG_D("event", "%s id=%llu payload=null", name,
              static_cast<unsigned long long>(id));
        return;
    }
    LOG_D("event", "%s id=%llu name=%s %dx%d+%d+%d scale=%d transform=%u", name,
          static_cast<unsigned long long>(event->id), event->name,
          static_cast<int>(event->width), static_cast<int>(event->height),
          event->x, event->y, event->scale, event->transform);
}

void dispatch_surface_event(const char* name, uint64_t id, const void* payload) {
    const auto* event = static_cast<const WmSurfaceEvent*>(payload);
    if (event == nullptr) {
        LOG_D("event", "%s id=%llu payload=null", name,
              static_cast<unsigned long long>(id));
        return;
    }
    LOG_D("event", "%s id=%llu surface=%llu parent=%llu", name,
          static_cast<unsigned long long>(id),
          static_cast<unsigned long long>(event->surface_id),
          static_cast<unsigned long long>(event->parent_id));
}

void server_event_cb(void* userdata, uint32_t type, uint64_t id, const void* payload) {
    (void)userdata;
    try {
    switch (static_cast<WmEventType>(type)) {
    case WM_EVENT_NONE:
        LOG_D("event", "none id=%llu", static_cast<unsigned long long>(id));
        break;
    case WM_EVENT_OUTPUT_ADDED:
        dispatch_output_event("output_added", id, payload);
        break;
    case WM_EVENT_OUTPUT_REMOVED:
        dispatch_output_event("output_removed", id, payload);
        break;
    case WM_EVENT_OUTPUT_FRAME:
        dispatch_output_event("output_frame", id, payload);
        break;
    case WM_EVENT_SURFACE_MAP:
        dispatch_surface_event("surface_map", id, payload);
        break;
    case WM_EVENT_SURFACE_UNMAP:
        dispatch_surface_event("surface_unmap", id, payload);
        break;
    case WM_EVENT_SURFACE_DESTROY:
        dispatch_surface_event("surface_destroy", id, payload);
        break;
    case WM_EVENT_SURFACE_COMMIT:
        dispatch_surface_event("surface_commit", id, payload);
        break;
    case WM_EVENT_KEY: {
        const auto* event = static_cast<const WmKeyEvent*>(payload);
        if (event == nullptr) {
            LOG_D("event", "key id=%llu payload=null", static_cast<unsigned long long>(id));
            break;
        }
        LOG_D("event", "key time=%u keycode=%u keysym=%u modifiers=%u pressed=%d",
              event->time_msec, event->keycode, event->keysym, event->modifiers,
              event->pressed ? 1 : 0);
        break;
    }
    case WM_EVENT_KEY_MODIFIERS: {
        const auto* event = static_cast<const WmModifiersEvent*>(payload);
        if (event == nullptr) {
            LOG_D("event", "key_modifiers id=%llu payload=null",
                  static_cast<unsigned long long>(id));
            break;
        }
        LOG_D("event", "key_modifiers time=%u modifiers=%u",
              event->time_msec, event->modifiers);
        break;
    }
    case WM_EVENT_POINTER_MOTION: {
        const auto* event = static_cast<const WmPointerMotionEvent*>(payload);
        if (event == nullptr) {
            LOG_D("event", "pointer_motion id=%llu payload=null",
                  static_cast<unsigned long long>(id));
            break;
        }
        LOG_D("event", "pointer_motion time=%u x=%.2f y=%.2f dx=%.2f dy=%.2f",
              event->time_msec, event->x, event->y, event->dx, event->dy);
        break;
    }
    case WM_EVENT_POINTER_BUTTON: {
        const auto* event = static_cast<const WmPointerButtonEvent*>(payload);
        if (event == nullptr) {
            LOG_D("event", "pointer_button id=%llu payload=null",
                  static_cast<unsigned long long>(id));
            break;
        }
        LOG_D("event", "pointer_button time=%u button=%u pressed=%d x=%.2f y=%.2f",
              event->time_msec, event->button, event->pressed ? 1 : 0,
              event->x, event->y);
        break;
    }
    case WM_EVENT_POINTER_AXIS: {
        const auto* event = static_cast<const WmPointerAxisEvent*>(payload);
        if (event == nullptr) {
            LOG_D("event", "pointer_axis id=%llu payload=null",
                  static_cast<unsigned long long>(id));
            break;
        }
        LOG_D("event", "pointer_axis time=%u axis=%u value=%.2f x=%.2f y=%.2f",
              event->time_msec, event->axis, event->value, event->x, event->y);
        break;
    }
    default:
        LOG_D("event", "unknown type=%u id=%llu", type,
              static_cast<unsigned long long>(id));
        break;
    }
    } catch (...) {
    }
}

} // namespace

namespace wm {

bool server_start(const ServerOptions& options) {
    if (g_server != nullptr) {
        LOG_E("server", "server already active");
        return false;
    }

    ServerState* state = new (std::nothrow) ServerState();
    if (state == nullptr) {
        LOG_E("server", "failed to allocate server state");
        return false;
    }

    WlrBridge* bridge = wlr_bridge_create(server_event_cb, state);
    if (bridge == nullptr) {
        LOG_E("server", "failed to create wlroots bridge");
        delete state;
        return false;
    }
    state->bridge = bridge;
    wlr_bridge_set_pre_destroy_hook(bridge, server_pre_destroy, state);

    if (!options.socket_name.empty()) {
        if (!wlr_bridge_set_socket_name(bridge, options.socket_name.c_str())) {
            LOG_E("server", "failed to set socket name '%s'",
                  options.socket_name.c_str());
            wlr_bridge_destroy(bridge);
            delete state;
            return false;
        }
    }

    g_server = state;
    if (!wlr_bridge_start(bridge)) {
        LOG_E("server", "failed to start bridge");
        g_server = nullptr;
        wlr_bridge_destroy(bridge);
        delete state;
        return false;
    }

    LOG_I("server", "server started (config=%s socket=%s)",
          options.config_path.empty() ? "<default>" : options.config_path.c_str(),
          options.socket_name.empty() ? "<auto>" : options.socket_name.c_str());
    return true;
}

int server_run() {
    if (g_server == nullptr || g_server->bridge == nullptr) {
        LOG_E("server", "server_run called without an active server");
        return 1;
    }
    if (g_server->stop_requested) {
        return 0;
    }
    const int rc = wlr_bridge_run(g_server->bridge);
    if (rc != 0) {
        LOG_E("server", "bridge run loop returned %d", rc);
    }
    return rc;
}

void server_stop() {
    if (g_server == nullptr || g_server->bridge == nullptr) {
        return;
    }
    g_server->stop_requested = true;
    wlr_bridge_terminate(g_server->bridge);
}

void server_shutdown() {
    if (g_server == nullptr) {
        return;
    }
    ServerState* state = g_server;
    g_server = nullptr;
    if (state->bridge != nullptr) {
        wlr_bridge_destroy(state->bridge);
        state->bridge = nullptr;
    }
    delete state;
    LOG_I("server", "server shut down");
}

bool server_active() {
    return g_server != nullptr && g_server->bridge != nullptr;
}

} // namespace wm

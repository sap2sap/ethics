#include "wm/platform/wlroots_bridge.h"
#include "xdg-decoration-unstable-v1-client-protocol.h"
#include "xdg-shell-client-protocol.h"

#include <wayland-client.h>

#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <functional>
#include <iostream>
#include <mutex>
#include <optional>
#include <poll.h>
#include <string>
#include <sys/mman.h>
#include <sys/stat.h>
#include <thread>
#include <unistd.h>
#include <vector>

namespace {

int g_failures = 0;

void check(bool condition, const char* expr, int line, const std::string& detail = {}) {
    if (condition) {
        return;
    }
    ++g_failures;
    std::cerr << "FAIL line " << line << ": " << expr;
    if (!detail.empty()) {
        std::cerr << " (" << detail << ")";
    }
    std::cerr << '\n';
}

#define CHECK(cond) check((cond), #cond, __LINE__)
#define CHECK_MSG(cond, msg) check((cond), #cond, __LINE__, (msg))

struct EnvGuard {
    std::string name;
    std::optional<std::string> old;

    explicit EnvGuard(const char* env_name) : name(env_name) {
        const char* value = std::getenv(env_name);
        if (value != nullptr) {
            old = value;
        }
    }

    ~EnvGuard() {
        if (old.has_value()) {
            ::setenv(name.c_str(), old->c_str(), 1);
        } else {
            ::unsetenv(name.c_str());
        }
    }
};

struct TempDir {
    std::filesystem::path path;

    explicit TempDir(const std::string& tag) {
        const std::filesystem::path base = std::filesystem::temp_directory_path();
        const std::string name =
            "ethics-xdg-" + tag + "-" + std::to_string(static_cast<long long>(::getpid()));
        path = base / name;
        std::error_code ec;
        std::filesystem::remove_all(path, ec);
        std::filesystem::create_directories(path, ec);
        ::chmod(path.c_str(), 0700);
    }

    ~TempDir() {
        std::error_code ec;
        std::filesystem::remove_all(path, ec);
    }
};

struct SurfaceEvent {
    uint32_t type = 0;
    uint64_t id = 0;
    bool has_payload = false;
    WmSurfaceEvent payload{};
};

struct RequestEvent {
    uint32_t type = 0;
    uint64_t id = 0;
    bool has_payload = false;
    uint64_t toplevel_id = 0;
    uint32_t serial = 0;
    uint32_t edges = 0;
    bool string_terminated = false;
    std::string title;
    std::string app_id;
};

struct PopupEvent {
    uint32_t type = 0;
    uint64_t id = 0;
    bool has_payload = false;
    WmXdgPopupEvent payload{};
};

struct MapProbe {
    uint64_t id = 0;
    bool ok = false;
    bool null_rejected = false;
    WmSurfaceInfo info{};
};

struct Harness {
    std::mutex mu;
    std::condition_variable cv;
    WlrBridge* bridge = nullptr;
    std::vector<SurfaceEvent> events;
    std::vector<RequestEvent> requests;
    std::vector<PopupEvent> popups;
    std::vector<MapProbe> map_probes;
    std::function<bool(WlrBridge*)> pending_action;
    bool action_ran = false;
    bool action_result = false;
};

bool is_surface_event(uint32_t type) {
    return type == static_cast<uint32_t>(WM_EVENT_SURFACE_COMMIT) ||
           type == static_cast<uint32_t>(WM_EVENT_SURFACE_DESTROY) ||
           type == static_cast<uint32_t>(WM_EVENT_SURFACE_MAP) ||
           type == static_cast<uint32_t>(WM_EVENT_SURFACE_UNMAP);
}

bool is_toplevel_request_event(uint32_t type) {
    return type == static_cast<uint32_t>(WM_EVENT_TOPLEVEL_MOVE) ||
           type == static_cast<uint32_t>(WM_EVENT_TOPLEVEL_RESIZE) ||
           type == static_cast<uint32_t>(WM_EVENT_TOPLEVEL_MAXIMIZE) ||
           type == static_cast<uint32_t>(WM_EVENT_TOPLEVEL_FULLSCREEN) ||
           type == static_cast<uint32_t>(WM_EVENT_TOPLEVEL_MINIMIZE) ||
           type == static_cast<uint32_t>(WM_EVENT_TOPLEVEL_SET_TITLE) ||
           type == static_cast<uint32_t>(WM_EVENT_TOPLEVEL_SET_APP_ID);
}

RequestEvent capture_request_event(uint32_t type, uint64_t id, const void* payload) {
    RequestEvent ev{};
    ev.type = type;
    ev.id = id;
    ev.has_payload = payload != nullptr;
    if (payload == nullptr) {
        return ev;
    }
    switch (static_cast<WmEventType>(type)) {
    case WM_EVENT_TOPLEVEL_MOVE: {
        const auto* move = static_cast<const WmToplevelMoveEvent*>(payload);
        ev.toplevel_id = move->toplevel_id;
        ev.serial = move->serial;
        break;
    }
    case WM_EVENT_TOPLEVEL_RESIZE: {
        const auto* resize = static_cast<const WmToplevelResizeEvent*>(payload);
        ev.toplevel_id = resize->toplevel_id;
        ev.serial = resize->serial;
        ev.edges = resize->edges;
        break;
    }
    case WM_EVENT_TOPLEVEL_MAXIMIZE:
    case WM_EVENT_TOPLEVEL_FULLSCREEN:
    case WM_EVENT_TOPLEVEL_MINIMIZE: {
        const auto* state = static_cast<const WmToplevelStateEvent*>(payload);
        ev.toplevel_id = state->toplevel_id;
        break;
    }
    case WM_EVENT_TOPLEVEL_SET_TITLE: {
        const auto* title = static_cast<const WmToplevelTitleEvent*>(payload);
        ev.toplevel_id = title->toplevel_id;
        const size_t len = strnlen(title->title, sizeof(title->title));
        ev.string_terminated = len < sizeof(title->title);
        ev.title.assign(title->title, len);
        break;
    }
    case WM_EVENT_TOPLEVEL_SET_APP_ID: {
        const auto* app_id = static_cast<const WmToplevelAppIdEvent*>(payload);
        ev.toplevel_id = app_id->toplevel_id;
        const size_t len = strnlen(app_id->app_id, sizeof(app_id->app_id));
        ev.string_terminated = len < sizeof(app_id->app_id);
        ev.app_id.assign(app_id->app_id, len);
        break;
    }
    default:
        break;
    }
    return ev;
}

void bridge_event_cb(void* userdata, uint32_t type, uint64_t id, const void* payload) {
    auto* h = static_cast<Harness*>(userdata);
    if (h == nullptr) {
        return;
    }
    std::function<bool(WlrBridge*)> action;
    {
        std::lock_guard<std::mutex> lock(h->mu);
        if (is_surface_event(type)) {
            SurfaceEvent ev{};
            ev.type = type;
            ev.id = id;
            if (payload != nullptr) {
                ev.has_payload = true;
                ev.payload = *static_cast<const WmSurfaceEvent*>(payload);
            }
            h->events.push_back(ev);
        }
        if (is_toplevel_request_event(type)) {
            h->requests.push_back(capture_request_event(type, id, payload));
        }
        if (type == static_cast<uint32_t>(WM_EVENT_XDG_POPUP_NEW)) {
            PopupEvent ev{};
            ev.type = type;
            ev.id = id;
            if (payload != nullptr) {
                ev.has_payload = true;
                ev.payload = *static_cast<const WmXdgPopupEvent*>(payload);
            }
            h->popups.push_back(ev);
        }
        if (type == static_cast<uint32_t>(WM_EVENT_SURFACE_MAP) && h->bridge != nullptr) {
            MapProbe probe{};
            probe.id = id;
            probe.null_rejected = !wlr_bridge_surface_info(h->bridge, id, nullptr);
            probe.ok = wlr_bridge_surface_info(h->bridge, id, &probe.info);
            h->map_probes.push_back(probe);
        }
        if (h->pending_action) {
            action = std::move(h->pending_action);
            h->pending_action = nullptr;
        }
        h->cv.notify_all();
    }
    if (action) {
        const bool result = action(h->bridge);
        std::lock_guard<std::mutex> lock(h->mu);
        h->action_result = result;
        h->action_ran = true;
        h->cv.notify_all();
    }
}

constexpr auto kWaitTimeout = std::chrono::milliseconds(5000);

bool wait_until(Harness& h, const std::function<bool()>& pred, const char* what) {
    std::unique_lock<std::mutex> lock(h.mu);
    if (h.cv.wait_for(lock, kWaitTimeout, pred)) {
        return true;
    }
    ++g_failures;
    std::cerr << "FAIL timeout waiting for " << what << '\n';
    return false;
}

size_t event_count(Harness& h) {
    std::lock_guard<std::mutex> lock(h.mu);
    return h.events.size();
}

std::optional<bool> run_on_event_loop(Harness& h, wl_display* display,
                                      wl_surface* trigger,
                                      const std::function<bool(WlrBridge*)>& fn,
                                      const char* what) {
    {
        std::lock_guard<std::mutex> lock(h.mu);
        h.pending_action = fn;
        h.action_ran = false;
        h.action_result = false;
    }
    if (display == nullptr || trigger == nullptr) {
        ++g_failures;
        std::cerr << "FAIL missing client display or trigger surface for " << what << '\n';
        return std::nullopt;
    }
    wl_surface_commit(trigger);
    if (wl_display_flush(display) < 0 && errno != EAGAIN) {
        ++g_failures;
        std::cerr << "FAIL flush error triggering event-loop action for " << what << '\n';
        return std::nullopt;
    }
    if (!wait_until(h, [&]() { return h.action_ran; }, what)) {
        return std::nullopt;
    }
    std::lock_guard<std::mutex> lock(h.mu);
    return h.action_result;
}

std::optional<SurfaceEvent> wait_new_event(
    Harness& h, size_t from, WmEventType type,
    const std::function<bool(uint64_t)>& id_match, const char* what) {
    std::optional<SurfaceEvent> found;
    const bool ok = wait_until(
        h,
        [&]() {
            for (size_t i = from; i < h.events.size(); ++i) {
                if (h.events[i].type == static_cast<uint32_t>(type) &&
                    (!id_match || id_match(h.events[i].id))) {
                    found = h.events[i];
                    return true;
                }
            }
            return false;
        },
        what);
    if (!ok) {
        return std::nullopt;
    }
    return found;
}

size_t count_events_from(Harness& h, size_t from, WmEventType type, uint64_t id) {
    std::lock_guard<std::mutex> lock(h.mu);
    size_t count = 0;
    for (size_t i = from; i < h.events.size(); ++i) {
        if (h.events[i].type == static_cast<uint32_t>(type) && h.events[i].id == id) {
            ++count;
        }
    }
    return count;
}

std::optional<MapProbe> find_map_probe(Harness& h, uint64_t id) {
    std::lock_guard<std::mutex> lock(h.mu);
    for (const MapProbe& probe : h.map_probes) {
        if (probe.id == id) {
            return probe;
        }
    }
    return std::nullopt;
}

size_t request_count(Harness& h) {
    std::lock_guard<std::mutex> lock(h.mu);
    return h.requests.size();
}

std::optional<RequestEvent> wait_request_event(Harness& h, size_t from, WmEventType type,
                                               const char* what) {
    std::optional<RequestEvent> found;
    const bool ok = wait_until(
        h,
        [&]() {
            for (size_t i = from; i < h.requests.size(); ++i) {
                if (h.requests[i].type == static_cast<uint32_t>(type)) {
                    found = h.requests[i];
                    return true;
                }
            }
            return false;
        },
        what);
    if (!ok) {
        return std::nullopt;
    }
    return found;
}

std::vector<RequestEvent> collect_request_events(Harness& h, size_t from, WmEventType type) {
    std::lock_guard<std::mutex> lock(h.mu);
    std::vector<RequestEvent> out;
    for (size_t i = from; i < h.requests.size(); ++i) {
        if (h.requests[i].type == static_cast<uint32_t>(type)) {
            out.push_back(h.requests[i]);
        }
    }
    return out;
}

size_t popup_event_count(Harness& h) {
    std::lock_guard<std::mutex> lock(h.mu);
    return h.popups.size();
}

std::optional<PopupEvent> wait_popup_event(
    Harness& h, size_t from, const std::function<bool(const PopupEvent&)>& pred,
    const char* what) {
    std::optional<PopupEvent> found;
    const bool ok = wait_until(
        h,
        [&]() {
            for (size_t i = from; i < h.popups.size(); ++i) {
                if (!pred || pred(h.popups[i])) {
                    found = h.popups[i];
                    return true;
                }
            }
            return false;
        },
        what);
    if (!ok) {
        return std::nullopt;
    }
    return found;
}

size_t count_popup_events(Harness& h, size_t from, uint64_t id) {
    std::lock_guard<std::mutex> lock(h.mu);
    size_t count = 0;
    for (size_t i = from; i < h.popups.size(); ++i) {
        if (h.popups[i].id == id) {
            ++count;
        }
    }
    return count;
}

size_t count_request_events(Harness& h, size_t from, WmEventType type, uint64_t toplevel_id) {
    std::lock_guard<std::mutex> lock(h.mu);
    size_t count = 0;
    for (size_t i = from; i < h.requests.size(); ++i) {
        if (h.requests[i].type == static_cast<uint32_t>(type) &&
            h.requests[i].toplevel_id == toplevel_id) {
            ++count;
        }
    }
    return count;
}

void surface_handle_enter(void*, wl_surface*, wl_output*) {}
void surface_handle_leave(void*, wl_surface*, wl_output*) {}
void surface_handle_preferred_scale(void*, wl_surface*, int32_t) {}
void surface_handle_preferred_transform(void*, wl_surface*, uint32_t) {}

const wl_surface_listener& surface_listener() {
    static const wl_surface_listener listener = {
        surface_handle_enter,
        surface_handle_leave,
        surface_handle_preferred_scale,
        surface_handle_preferred_transform,
    };
    return listener;
}

void buffer_handle_release(void*, wl_buffer*) {}

const wl_buffer_listener& buffer_listener() {
    static const wl_buffer_listener listener = {
        buffer_handle_release,
    };
    return listener;
}

struct ToplevelState {
    wl_surface* surface = nullptr;
    xdg_surface* xdg_surface = nullptr;
    xdg_toplevel* xdg_toplevel = nullptr;
    bool configured = false;
    uint32_t configure_serial = 0;
    int configure_count = 0;
    int surface_configure_count = 0;
    int close_count = 0;
    int32_t configure_width = 0;
    int32_t configure_height = 0;
    std::vector<uint32_t> configure_states;
};

void xdg_surface_handle_configure(void* data, xdg_surface*, uint32_t serial) {
    auto* state = static_cast<ToplevelState*>(data);
    if (state == nullptr) {
        return;
    }
    state->configured = true;
    state->configure_serial = serial;
    state->surface_configure_count++;
}

const xdg_surface_listener& xdg_surface_listener_instance() {
    static const xdg_surface_listener listener = {
        xdg_surface_handle_configure,
    };
    return listener;
}

void xdg_toplevel_handle_configure(void* data, xdg_toplevel*, int32_t width,
                                   int32_t height, wl_array* states) {
    auto* state = static_cast<ToplevelState*>(data);
    if (state == nullptr) {
        return;
    }
    state->configured = true;
    state->configure_count++;
    state->configure_width = width;
    state->configure_height = height;
    state->configure_states.clear();
    if (states != nullptr && states->data != nullptr) {
        const size_t count = states->size / sizeof(uint32_t);
        const auto* flags = static_cast<const uint32_t*>(states->data);
        state->configure_states.assign(flags, flags + count);
    }
}

void xdg_toplevel_handle_close(void* data, xdg_toplevel*) {
    auto* state = static_cast<ToplevelState*>(data);
    if (state == nullptr) {
        return;
    }
    state->close_count++;
}
void xdg_toplevel_handle_configure_bounds(void*, xdg_toplevel*, int32_t, int32_t) {}
void xdg_toplevel_handle_wm_capabilities(void*, xdg_toplevel*, wl_array*) {}

const xdg_toplevel_listener& xdg_toplevel_listener_instance() {
    static const xdg_toplevel_listener listener = {
        xdg_toplevel_handle_configure,
        xdg_toplevel_handle_close,
        xdg_toplevel_handle_configure_bounds,
        xdg_toplevel_handle_wm_capabilities,
    };
    return listener;
}

struct PopupState {
    wl_surface* surface = nullptr;
    xdg_surface* xdg_surface = nullptr;
    xdg_popup* xdg_popup = nullptr;
    int configure_count = 0;
    int32_t x = 0;
    int32_t y = 0;
    int32_t width = 0;
    int32_t height = 0;
    int surface_configure_count = 0;
    uint32_t configure_serial = 0;
    int popup_done_count = 0;
    int repositioned_count = 0;
};

void popup_surface_handle_configure(void* data, xdg_surface*, uint32_t serial) {
    auto* state = static_cast<PopupState*>(data);
    if (state == nullptr) {
        return;
    }
    state->surface_configure_count++;
    state->configure_serial = serial;
}

const xdg_surface_listener& popup_surface_listener_instance() {
    static const xdg_surface_listener listener = {
        popup_surface_handle_configure,
    };
    return listener;
}

void popup_handle_configure(void* data, xdg_popup*, int32_t x, int32_t y,
                            int32_t width, int32_t height) {
    auto* state = static_cast<PopupState*>(data);
    if (state == nullptr) {
        return;
    }
    state->configure_count++;
    state->x = x;
    state->y = y;
    state->width = width;
    state->height = height;
}

void popup_handle_popup_done(void* data, xdg_popup*) {
    auto* state = static_cast<PopupState*>(data);
    if (state == nullptr) {
        return;
    }
    state->popup_done_count++;
}

void popup_handle_repositioned(void* data, xdg_popup*, uint32_t) {
    auto* state = static_cast<PopupState*>(data);
    if (state == nullptr) {
        return;
    }
    state->repositioned_count++;
}

const xdg_popup_listener& xdg_popup_listener_instance() {
    static const xdg_popup_listener listener = {
        popup_handle_configure,
        popup_handle_popup_done,
        popup_handle_repositioned,
    };
    return listener;
}

void wm_base_handle_ping(void*, xdg_wm_base* base, uint32_t serial) {
    if (base != nullptr) {
        xdg_wm_base_pong(base, serial);
    }
}

const xdg_wm_base_listener& wm_base_listener_instance() {
    static const xdg_wm_base_listener listener = {
        wm_base_handle_ping,
    };
    return listener;
}

void seat_handle_capabilities(void*, wl_seat*, uint32_t) {}
void seat_handle_name(void*, wl_seat*, const char*) {}

const wl_seat_listener& seat_listener() {
    static const wl_seat_listener listener = {
        seat_handle_capabilities,
        seat_handle_name,
    };
    return listener;
}

struct DecorationState {
    zxdg_toplevel_decoration_v1* decoration = nullptr;
    int configure_count = 0;
    uint32_t last_mode = 0;
    std::vector<uint32_t> modes;
};

void decoration_handle_configure(void* data, zxdg_toplevel_decoration_v1*, uint32_t mode) {
    auto* state = static_cast<DecorationState*>(data);
    if (state == nullptr) {
        return;
    }
    state->configure_count++;
    state->last_mode = mode;
    state->modes.push_back(mode);
}

const zxdg_toplevel_decoration_v1_listener& decoration_listener_instance() {
    static const zxdg_toplevel_decoration_v1_listener listener = {
        decoration_handle_configure,
    };
    return listener;
}

struct Client {
    wl_display* display = nullptr;
    wl_registry* registry = nullptr;
    wl_compositor* compositor = nullptr;
    wl_shm* shm = nullptr;
    wl_seat* seat = nullptr;
    xdg_wm_base* wm_base = nullptr;
    zxdg_decoration_manager_v1* decoration_manager = nullptr;
    std::vector<std::string> globals;

    ~Client() {
        if (decoration_manager != nullptr) {
            zxdg_decoration_manager_v1_destroy(decoration_manager);
        }
        if (wm_base != nullptr) {
            xdg_wm_base_destroy(wm_base);
        }
        if (seat != nullptr) {
            wl_seat_destroy(seat);
        }
        if (shm != nullptr) {
            wl_shm_destroy(shm);
        }
        if (compositor != nullptr) {
            wl_compositor_destroy(compositor);
        }
        if (registry != nullptr) {
            wl_registry_destroy(registry);
        }
        if (display != nullptr) {
            wl_display_flush(display);
            wl_display_disconnect(display);
        }
    }
};

void registry_handle_global(void* data, wl_registry* registry, uint32_t name,
                            const char* interface, uint32_t version) {
    auto* client = static_cast<Client*>(data);
    if (client == nullptr) {
        return;
    }
    if (interface == nullptr) {
        return;
    }
    client->globals.emplace_back(interface);
    if (std::strcmp(interface, wl_compositor_interface.name) == 0) {
        const uint32_t bind_version = version < 4u ? version : 4u;
        client->compositor = static_cast<wl_compositor*>(
            wl_registry_bind(registry, name, &wl_compositor_interface, bind_version));
    } else if (std::strcmp(interface, wl_shm_interface.name) == 0) {
        client->shm = static_cast<wl_shm*>(
            wl_registry_bind(registry, name, &wl_shm_interface, 1));
    } else if (std::strcmp(interface, wl_seat_interface.name) == 0) {
        const uint32_t bind_version = version < 4u ? version : 4u;
        client->seat = static_cast<wl_seat*>(
            wl_registry_bind(registry, name, &wl_seat_interface, bind_version));
        if (client->seat != nullptr) {
            wl_seat_add_listener(client->seat, &seat_listener(), nullptr);
        }
    } else if (std::strcmp(interface, xdg_wm_base_interface.name) == 0) {
        const uint32_t bind_version = version < 6u ? version : 6u;
        client->wm_base = static_cast<xdg_wm_base*>(
            wl_registry_bind(registry, name, &xdg_wm_base_interface, bind_version));
    } else if (std::strcmp(interface, zxdg_decoration_manager_v1_interface.name) == 0) {
        const uint32_t bind_version = version < 2u ? version : 2u;
        client->decoration_manager = static_cast<zxdg_decoration_manager_v1*>(
            wl_registry_bind(registry, name, &zxdg_decoration_manager_v1_interface,
                             bind_version));
    }
}

void registry_handle_global_remove(void*, wl_registry*, uint32_t) {}

const wl_registry_listener& registry_listener() {
    static const wl_registry_listener listener = {
        registry_handle_global,
        registry_handle_global_remove,
    };
    return listener;
}

struct BridgeRunner {
    Harness* harness = nullptr;
    WlrBridge* bridge = nullptr;
    std::thread thread;
    int rc = -1;
    bool joined = false;

    bool start(Harness& h, const std::string& socket_name) {
        harness = &h;
        bridge = wlr_bridge_create(bridge_event_cb, &h);
        if (bridge == nullptr) {
            return false;
        }
        h.bridge = bridge;
        if (!wlr_bridge_set_socket_name(bridge, socket_name.c_str()) ||
            !wlr_bridge_start(bridge)) {
            wlr_bridge_destroy(bridge);
            bridge = nullptr;
            h.bridge = nullptr;
            return false;
        }
        thread = std::thread([this]() { rc = wlr_bridge_run(bridge); });
        return true;
    }

    void stop() {
        if (bridge != nullptr && !joined) {
            if (thread.joinable()) {
                wlr_bridge_terminate(bridge);
                thread.join();
            }
            joined = true;
        }
        if (bridge != nullptr) {
            wlr_bridge_destroy(bridge);
            bridge = nullptr;
            if (harness != nullptr) {
                harness->bridge = nullptr;
            }
        }
    }

    ~BridgeRunner() {
        stop();
    }
};

bool client_wait(wl_display* display, const std::function<bool()>& pred, const char* what) {
    const auto deadline = std::chrono::steady_clock::now() + kWaitTimeout;
    while (!pred()) {
        if (wl_display_dispatch_pending(display) < 0) {
            ++g_failures;
            std::cerr << "FAIL dispatch_pending error waiting for " << what << '\n';
            return false;
        }
        if (wl_display_flush(display) < 0 && errno != EAGAIN) {
            ++g_failures;
            std::cerr << "FAIL flush error waiting for " << what << '\n';
            return false;
        }
        if (pred()) {
            return true;
        }
        const auto remaining = deadline - std::chrono::steady_clock::now();
        if (remaining <= std::chrono::steady_clock::duration::zero()) {
            ++g_failures;
            std::cerr << "FAIL timeout waiting for " << what << '\n';
            return false;
        }
        auto wait_ms = std::chrono::duration_cast<std::chrono::milliseconds>(remaining).count();
        if (wait_ms > 100) {
            wait_ms = 100;
        }
        pollfd pfd{};
        pfd.fd = wl_display_get_fd(display);
        pfd.events = POLLIN;
        const int rc = ::poll(&pfd, 1, static_cast<int>(wait_ms));
        if (rc < 0) {
            if (errno == EINTR) {
                continue;
            }
            ++g_failures;
            std::cerr << "FAIL poll error waiting for " << what << '\n';
            return false;
        }
        if (rc > 0 && (pfd.revents & POLLIN) != 0) {
            if (wl_display_dispatch(display) < 0) {
                ++g_failures;
                std::cerr << "FAIL dispatch error waiting for " << what << '\n';
                return false;
            }
        }
    }
    return true;
}

struct ShmBuffer {
    int fd = -1;
    void* data = nullptr;
    size_t size = 0;
    wl_buffer* buffer = nullptr;

    ~ShmBuffer() {
        if (buffer != nullptr) {
            wl_buffer_destroy(buffer);
        }
        if (data != nullptr && data != MAP_FAILED) {
            ::munmap(data, size);
        }
        if (fd >= 0) {
            ::close(fd);
        }
    }
};

bool create_shm_buffer(const TempDir& temp, wl_shm* shm, int32_t width, int32_t height,
                       ShmBuffer* out) {
    if (shm == nullptr || out == nullptr || width <= 0 || height <= 0) {
        return false;
    }
    const std::string pattern = (temp.path / "shm-XXXXXX").string();
    std::vector<char> path(pattern.begin(), pattern.end());
    path.push_back('\0');
    const int fd = ::mkstemp(path.data());
    if (fd < 0) {
        return false;
    }
    ::unlink(path.data());
    const size_t size =
        static_cast<size_t>(width) * static_cast<size_t>(height) * 4u;
    if (::ftruncate(fd, static_cast<off_t>(size)) != 0) {
        ::close(fd);
        return false;
    }
    void* data = ::mmap(nullptr, size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    if (data == MAP_FAILED) {
        ::close(fd);
        return false;
    }
    std::memset(data, 0x33, size);
    wl_shm_pool* pool = wl_shm_create_pool(shm, fd, static_cast<int32_t>(size));
    if (pool == nullptr) {
        ::munmap(data, size);
        ::close(fd);
        return false;
    }
    wl_buffer* buffer = wl_shm_pool_create_buffer(pool, 0, width, height, width * 4,
                                                  WL_SHM_FORMAT_XRGB8888);
    wl_shm_pool_destroy(pool);
    if (buffer == nullptr) {
        ::munmap(data, size);
        ::close(fd);
        return false;
    }
    wl_buffer_add_listener(buffer, &buffer_listener(), nullptr);
    out->fd = fd;
    out->data = data;
    out->size = size;
    out->buffer = buffer;
    return true;
}

struct SyncState {
    bool done = false;
};

void sync_handle_done(void* data, wl_callback*, uint32_t) {
    auto* state = static_cast<SyncState*>(data);
    if (state != nullptr) {
        state->done = true;
    }
}

const wl_callback_listener& sync_listener() {
    static const wl_callback_listener listener = {
        sync_handle_done,
    };
    return listener;
}

bool client_sync_with_timeout(wl_display* display, const char* what) {
    if (display == nullptr) {
        ++g_failures;
        std::cerr << "FAIL missing display for " << what << '\n';
        return false;
    }
    SyncState state;
    wl_callback* callback = wl_display_sync(display);
    if (callback == nullptr) {
        ++g_failures;
        std::cerr << "FAIL wl_display_sync failed for " << what << '\n';
        return false;
    }
    wl_callback_add_listener(callback, &sync_listener(), &state);
    const bool ok = client_wait(display, [&]() { return state.done; }, what);
    wl_callback_destroy(callback);
    return ok;
}

bool create_popup(Client& client, xdg_surface* parent, int32_t anchor_x,
                  int32_t anchor_y, int32_t width, int32_t height,
                  PopupState& state) {
    state = PopupState{};
    xdg_positioner* positioner = xdg_wm_base_create_positioner(client.wm_base);
    if (positioner == nullptr) {
        return false;
    }
    xdg_positioner_set_size(positioner, width, height);
    xdg_positioner_set_anchor_rect(positioner, anchor_x, anchor_y, 1, 1);
    xdg_positioner_set_anchor(positioner, XDG_POSITIONER_ANCHOR_BOTTOM_RIGHT);
    xdg_positioner_set_gravity(positioner, XDG_POSITIONER_GRAVITY_BOTTOM_RIGHT);
    xdg_positioner_set_constraint_adjustment(
        positioner,
        XDG_POSITIONER_CONSTRAINT_ADJUSTMENT_SLIDE_X |
            XDG_POSITIONER_CONSTRAINT_ADJUSTMENT_SLIDE_Y);
    state.surface = wl_compositor_create_surface(client.compositor);
    if (state.surface == nullptr) {
        xdg_positioner_destroy(positioner);
        return false;
    }
    wl_surface_add_listener(state.surface, &surface_listener(), nullptr);
    state.xdg_surface = xdg_wm_base_get_xdg_surface(client.wm_base, state.surface);
    if (state.xdg_surface == nullptr) {
        xdg_positioner_destroy(positioner);
        return false;
    }
    xdg_surface_add_listener(state.xdg_surface, &popup_surface_listener_instance(),
                             &state);
    state.xdg_popup = xdg_surface_get_popup(state.xdg_surface, parent, positioner);
    if (state.xdg_popup == nullptr) {
        xdg_positioner_destroy(positioner);
        return false;
    }
    xdg_popup_add_listener(state.xdg_popup, &xdg_popup_listener_instance(), &state);
    xdg_positioner_destroy(positioner);
    return true;
}

void test_xdg_shell_toplevel_lifecycle() {
    TempDir temp("lifecycle");
    EnvGuard xdg("XDG_RUNTIME_DIR");
    EnvGuard backends("WLR_BACKENDS");
    EnvGuard outputs("ETHICS_HEADLESS_OUTPUTS");
    EnvGuard size("ETHICS_HEADLESS_SIZE");
    EnvGuard display("WAYLAND_DISPLAY");
    EnvGuard wayland_socket("WAYLAND_SOCKET");
    ::setenv("XDG_RUNTIME_DIR", temp.path.c_str(), 1);
    ::setenv("WLR_BACKENDS", "headless", 1);
    ::setenv("ETHICS_HEADLESS_OUTPUTS", "1", 1);
    ::setenv("ETHICS_HEADLESS_SIZE", "640x480", 1);
    ::unsetenv("WAYLAND_DISPLAY");
    ::unsetenv("WAYLAND_SOCKET");

    const std::string socket_name =
        "ethics-xdg-test-" + std::to_string(static_cast<long long>(::getpid()));

    Harness harness;
    BridgeRunner runner;
    CHECK_MSG(runner.start(harness, socket_name), "failed to start headless bridge");
    if (runner.bridge == nullptr) {
        return;
    }

    {
        Client client;
        client.display = wl_display_connect(socket_name.c_str());
        CHECK_MSG(client.display != nullptr, "wl_display_connect failed");
        if (client.display == nullptr) {
            return;
        }
        client.registry = wl_display_get_registry(client.display);
        CHECK_MSG(client.registry != nullptr, "wl_display_get_registry failed");
        if (client.registry != nullptr) {
            wl_registry_add_listener(client.registry, &registry_listener(), &client);
        }
        CHECK_MSG(wl_display_roundtrip(client.display) >= 0, "initial roundtrip failed");
        CHECK_MSG(client.compositor != nullptr, "wl_compositor global missing");
        CHECK_MSG(client.shm != nullptr, "wl_shm global missing");
        CHECK_MSG(client.wm_base != nullptr, "xdg_wm_base global missing");
        if (client.compositor == nullptr || client.shm == nullptr ||
            client.wm_base == nullptr) {
            return;
        }
        xdg_wm_base_add_listener(client.wm_base, &wm_base_listener_instance(), &client);

        const int32_t width = 64;
        const int32_t height = 48;
        ShmBuffer shm;
        CHECK_MSG(create_shm_buffer(temp, client.shm, width, height, &shm),
                  "failed to create shm buffer");
        if (shm.buffer == nullptr) {
            return;
        }

        auto create_toplevel = [&](ToplevelState& state) -> bool {
            state = ToplevelState{};
            state.surface = wl_compositor_create_surface(client.compositor);
            if (state.surface == nullptr) {
                return false;
            }
            wl_surface_add_listener(state.surface, &surface_listener(), nullptr);
            state.xdg_surface =
                xdg_wm_base_get_xdg_surface(client.wm_base, state.surface);
            if (state.xdg_surface == nullptr) {
                return false;
            }
            xdg_surface_add_listener(state.xdg_surface,
                                     &xdg_surface_listener_instance(), &state);
            state.xdg_toplevel = xdg_surface_get_toplevel(state.xdg_surface);
            if (state.xdg_toplevel == nullptr) {
                return false;
            }
            xdg_toplevel_add_listener(state.xdg_toplevel,
                                      &xdg_toplevel_listener_instance(), &state);
            return true;
        };

        auto receive_initial_configure = [&](ToplevelState& state,
                                             const char* what) -> bool {
            wl_surface_commit(state.surface);
            const bool ok = client_wait(
                client.display,
                [&]() {
                    return state.configure_count > 0 &&
                           state.surface_configure_count > 0;
                },
                what);
            CHECK_MSG(ok, std::string("timeout waiting for ") + what);
            if (!ok) {
                return false;
            }
            CHECK_MSG(state.configured, "toplevel must be marked configured");
            CHECK_MSG(state.configure_count == 1,
                      "initial commit must produce exactly one toplevel configure");
            CHECK_MSG(state.surface_configure_count == 1,
                      "initial commit must produce exactly one xdg_surface configure");
            CHECK_MSG(state.configure_serial != 0, "configure serial must be nonzero");
            xdg_surface_ack_configure(state.xdg_surface, state.configure_serial);
            return true;
        };

        ToplevelState first;
        CHECK_MSG(create_toplevel(first), "failed to create first xdg toplevel");
        if (first.xdg_toplevel == nullptr) {
            return;
        }
        if (!receive_initial_configure(first, "first toplevel configure")) {
            return;
        }

        size_t mark = event_count(harness);
        wl_surface_attach(first.surface, shm.buffer, 0, 0);
        wl_surface_damage(first.surface, 0, 0, width, height);
        wl_surface_commit(first.surface);
        CHECK_MSG(wl_display_roundtrip(client.display) >= 0,
                  "roundtrip after first map commit failed");
        auto map_ev = wait_new_event(harness, mark, WM_EVENT_SURFACE_MAP, {},
                                     "first surface map event");
        if (!map_ev.has_value()) {
            return;
        }
        CHECK_MSG(map_ev->id != 0, "map event surface id must be nonzero");
        CHECK_MSG(map_ev->has_payload, "map event missing WmSurfaceEvent payload");
        CHECK_MSG(map_ev->has_payload && map_ev->payload.surface_id == map_ev->id,
                  "map payload surface_id mismatch");
        CHECK_MSG(map_ev->has_payload && map_ev->payload.parent_id == 0,
                  "toplevel map payload parent_id must be 0");
        const uint64_t first_id = map_ev->id;
        CHECK_MSG(count_events_from(harness, mark, WM_EVENT_SURFACE_MAP, first_id) == 1,
                  "map commit must emit exactly one map event");
        CHECK_MSG(first.configure_count == 1 &&
                      first.surface_configure_count == 1,
                  "buffer commit must not schedule another initial configure");

        auto probe = find_map_probe(harness, first_id);
        CHECK_MSG(probe.has_value(), "missing surface info probe for mapped toplevel");
        if (probe.has_value()) {
            CHECK_MSG(probe->ok, "mapped toplevel surface must resolve via surface_info");
            CHECK_MSG(probe->null_rejected, "surface_info must reject null info pointer");
            CHECK_MSG(probe->info.id == first_id, "surface_info id mismatch");
            CHECK_MSG(probe->info.parent_id == 0, "toplevel surface_info parent_id must be 0");
            CHECK_MSG(probe->info.x == 0 && probe->info.y == 0,
                      "toplevel surface_info offset must be 0,0");
        }

        mark = event_count(harness);
        wl_surface_attach(first.surface, nullptr, 0, 0);
        wl_surface_commit(first.surface);
        CHECK_MSG(wl_display_roundtrip(client.display) >= 0,
                  "roundtrip after null-buffer unmap commit failed");
        auto unmap_ev = wait_new_event(
            harness, mark, WM_EVENT_SURFACE_UNMAP,
            [&](uint64_t id) { return id == first_id; }, "first surface unmap event");
        if (!unmap_ev.has_value()) {
            return;
        }
        CHECK_MSG(unmap_ev->has_payload, "unmap event missing WmSurfaceEvent payload");
        CHECK_MSG(unmap_ev->has_payload && unmap_ev->payload.surface_id == first_id,
                  "unmap payload surface_id mismatch");
        CHECK_MSG(unmap_ev->has_payload && unmap_ev->payload.parent_id == 0,
                  "toplevel unmap payload parent_id must be 0");
        CHECK_MSG(count_events_from(harness, mark, WM_EVENT_SURFACE_UNMAP, first_id) == 1,
                  "null-buffer commit must emit exactly one unmap event");

        mark = event_count(harness);
        xdg_toplevel_destroy(first.xdg_toplevel);
        first.xdg_toplevel = nullptr;
        xdg_surface_destroy(first.xdg_surface);
        first.xdg_surface = nullptr;
        wl_surface_destroy(first.surface);
        first.surface = nullptr;
        CHECK_MSG(wl_display_roundtrip(client.display) >= 0,
                  "roundtrip after first toplevel destroy failed");
        auto destroy_ev = wait_new_event(
            harness, mark, WM_EVENT_SURFACE_DESTROY,
            [&](uint64_t id) { return id == first_id; }, "first surface destroy event");
        if (!destroy_ev.has_value()) {
            return;
        }
        CHECK_MSG(destroy_ev->has_payload, "destroy event missing WmSurfaceEvent payload");
        CHECK_MSG(destroy_ev->has_payload &&
                      destroy_ev->payload.surface_id == first_id,
                  "destroy payload surface_id mismatch");
        CHECK_MSG(destroy_ev->has_payload && destroy_ev->payload.parent_id == 0,
                  "toplevel destroy payload parent_id must be 0");
        CHECK_MSG(
            count_events_from(harness, mark, WM_EVENT_SURFACE_DESTROY, first_id) == 1,
            "xdg_shell must not duplicate WM_EVENT_SURFACE_DESTROY");
        CHECK_MSG(count_events_from(harness, mark, WM_EVENT_SURFACE_UNMAP, first_id) == 0,
                  "destroying an unmapped toplevel must not emit unmap");

        ToplevelState second;
        CHECK_MSG(create_toplevel(second), "failed to create second xdg toplevel");
        if (second.xdg_toplevel == nullptr) {
            return;
        }
        if (!receive_initial_configure(second, "second toplevel configure")) {
            return;
        }
        mark = event_count(harness);
        wl_surface_attach(second.surface, shm.buffer, 0, 0);
        wl_surface_damage(second.surface, 0, 0, width, height);
        wl_surface_commit(second.surface);
        CHECK_MSG(wl_display_roundtrip(client.display) >= 0,
                  "roundtrip after second map commit failed");
        auto second_map = wait_new_event(
            harness, mark, WM_EVENT_SURFACE_MAP,
            [&](uint64_t id) { return id != first_id; }, "second surface map event");
        if (!second_map.has_value()) {
            return;
        }
        const uint64_t second_id = second_map->id;
        CHECK_MSG(second_id != 0 && second_id != first_id,
                  "second toplevel surface id must be fresh");
        CHECK_MSG(second_map->has_payload &&
                      second_map->payload.surface_id == second_id &&
                      second_map->payload.parent_id == 0,
                  "second map payload mismatch");
        auto second_probe = find_map_probe(harness, second_id);
        CHECK_MSG(second_probe.has_value() && second_probe->ok &&
                      second_probe->info.id == second_id &&
                      second_probe->info.parent_id == 0,
                  "second mapped toplevel surface_info mismatch");

        mark = event_count(harness);
        xdg_toplevel_destroy(second.xdg_toplevel);
        second.xdg_toplevel = nullptr;
        CHECK_MSG(wl_display_roundtrip(client.display) >= 0,
                  "roundtrip after destroying mapped toplevel failed");
        auto mapped_unmap = wait_new_event(
            harness, mark, WM_EVENT_SURFACE_UNMAP,
            [&](uint64_t id) { return id == second_id; },
            "mapped toplevel destroy unmap event");
        if (!mapped_unmap.has_value()) {
            return;
        }
        CHECK_MSG(mapped_unmap->has_payload &&
                      mapped_unmap->payload.surface_id == second_id &&
                      mapped_unmap->payload.parent_id == 0,
                  "mapped toplevel destroy unmap payload mismatch");
        xdg_surface_destroy(second.xdg_surface);
        second.xdg_surface = nullptr;
        wl_surface_destroy(second.surface);
        second.surface = nullptr;
        CHECK_MSG(wl_display_roundtrip(client.display) >= 0,
                  "roundtrip after second surface destroy failed");
        auto second_destroy = wait_new_event(
            harness, mark, WM_EVENT_SURFACE_DESTROY,
            [&](uint64_t id) { return id == second_id; },
            "second surface destroy event");
        if (!second_destroy.has_value()) {
            return;
        }
        CHECK_MSG(second_destroy->has_payload &&
                      second_destroy->payload.surface_id == second_id &&
                      second_destroy->payload.parent_id == 0,
                  "second destroy payload mismatch");
        CHECK_MSG(
            count_events_from(harness, mark, WM_EVENT_SURFACE_DESTROY, second_id) == 1,
            "toplevel destroy must emit exactly one surface destroy event");
    }

    runner.stop();
    CHECK_MSG(runner.rc == 0,
              "wlr_bridge_run must return 0 after terminate, got " +
                  std::to_string(runner.rc));
}

void test_xdg_shell_toplevel_requests() {
    TempDir temp("requests");
    EnvGuard xdg("XDG_RUNTIME_DIR");
    EnvGuard backends("WLR_BACKENDS");
    EnvGuard outputs("ETHICS_HEADLESS_OUTPUTS");
    EnvGuard size("ETHICS_HEADLESS_SIZE");
    EnvGuard display("WAYLAND_DISPLAY");
    EnvGuard wayland_socket("WAYLAND_SOCKET");
    ::setenv("XDG_RUNTIME_DIR", temp.path.c_str(), 1);
    ::setenv("WLR_BACKENDS", "headless", 1);
    ::setenv("ETHICS_HEADLESS_OUTPUTS", "1", 1);
    ::setenv("ETHICS_HEADLESS_SIZE", "640x480", 1);
    ::unsetenv("WAYLAND_DISPLAY");
    ::unsetenv("WAYLAND_SOCKET");

    const std::string socket_name =
        "ethics-xdg-req-test-" + std::to_string(static_cast<long long>(::getpid()));

    Harness harness;
    BridgeRunner runner;
    CHECK_MSG(runner.start(harness, socket_name),
              "failed to start headless bridge for toplevel request test");
    if (runner.bridge == nullptr) {
        return;
    }

    {
        Client client;
        client.display = wl_display_connect(socket_name.c_str());
        CHECK_MSG(client.display != nullptr, "request test wl_display_connect failed");
        if (client.display == nullptr) {
            return;
        }
        client.registry = wl_display_get_registry(client.display);
        CHECK_MSG(client.registry != nullptr, "request test wl_display_get_registry failed");
        if (client.registry != nullptr) {
            wl_registry_add_listener(client.registry, &registry_listener(), &client);
        }
        CHECK_MSG(wl_display_roundtrip(client.display) >= 0,
                  "request test initial roundtrip failed");
        CHECK_MSG(client.compositor != nullptr, "wl_compositor global missing");
        CHECK_MSG(client.shm != nullptr, "wl_shm global missing");
        CHECK_MSG(client.seat != nullptr, "wl_seat global missing");
        CHECK_MSG(client.wm_base != nullptr, "xdg_wm_base global missing");
        if (client.compositor == nullptr || client.shm == nullptr ||
            client.seat == nullptr || client.wm_base == nullptr) {
            return;
        }
        xdg_wm_base_add_listener(client.wm_base, &wm_base_listener_instance(), &client);

        const int32_t width = 64;
        const int32_t height = 48;
        ShmBuffer shm;
        CHECK_MSG(create_shm_buffer(temp, client.shm, width, height, &shm),
                  "failed to create shm buffer for request test");
        if (shm.buffer == nullptr) {
            return;
        }

        ToplevelState toplevel;
        toplevel.surface = wl_compositor_create_surface(client.compositor);
        CHECK_MSG(toplevel.surface != nullptr, "failed to create request test surface");
        if (toplevel.surface == nullptr) {
            return;
        }
        wl_surface_add_listener(toplevel.surface, &surface_listener(), nullptr);
        toplevel.xdg_surface = xdg_wm_base_get_xdg_surface(client.wm_base, toplevel.surface);
        CHECK_MSG(toplevel.xdg_surface != nullptr, "failed to create request test xdg_surface");
        if (toplevel.xdg_surface == nullptr) {
            return;
        }
        xdg_surface_add_listener(toplevel.xdg_surface, &xdg_surface_listener_instance(),
                                 &toplevel);
        toplevel.xdg_toplevel = xdg_surface_get_toplevel(toplevel.xdg_surface);
        CHECK_MSG(toplevel.xdg_toplevel != nullptr, "failed to create request test toplevel");
        if (toplevel.xdg_toplevel == nullptr) {
            return;
        }
        xdg_toplevel_add_listener(toplevel.xdg_toplevel, &xdg_toplevel_listener_instance(),
                                  &toplevel);

        wl_surface_commit(toplevel.surface);
        const bool initial_configured = client_wait(
            client.display,
            [&]() {
                return toplevel.configure_count > 0 &&
                       toplevel.surface_configure_count > 0;
            },
            "initial configure for request test toplevel");
        CHECK_MSG(initial_configured, "timeout waiting for initial request test configure");
        if (!initial_configured) {
            return;
        }
        CHECK_MSG(toplevel.configure_serial != 0, "initial configure serial must be nonzero");
        xdg_surface_ack_configure(toplevel.xdg_surface, toplevel.configure_serial);

        size_t mark = event_count(harness);
        wl_surface_attach(toplevel.surface, shm.buffer, 0, 0);
        wl_surface_damage(toplevel.surface, 0, 0, width, height);
        wl_surface_commit(toplevel.surface);
        CHECK_MSG(wl_display_roundtrip(client.display) >= 0,
                  "roundtrip after request test map commit failed");
        auto map_ev = wait_new_event(harness, mark, WM_EVENT_SURFACE_MAP, {},
                                     "request test surface map event");
        if (!map_ev.has_value()) {
            return;
        }
        const uint64_t toplevel_id = map_ev->id;
        CHECK_MSG(toplevel_id != 0, "request test toplevel id must be nonzero");

        mark = request_count(harness);
        xdg_toplevel_set_title(toplevel.xdg_toplevel, "Ethics Test Window");
        CHECK_MSG(wl_display_flush(client.display) >= 0, "flush after set_title failed");
        auto title_ev = wait_request_event(harness, mark, WM_EVENT_TOPLEVEL_SET_TITLE,
                                           "toplevel set_title event");
        if (title_ev.has_value()) {
            CHECK_MSG(title_ev->has_payload, "set_title event missing payload");
            CHECK_MSG(title_ev->id == toplevel_id,
                      "set_title callback id mismatch");
            CHECK_MSG(title_ev->toplevel_id == toplevel_id,
                      "set_title payload toplevel_id mismatch");
            CHECK_MSG(title_ev->string_terminated,
                      "set_title payload title must be NUL-terminated");
            CHECK_MSG(title_ev->title == "Ethics Test Window",
                      "set_title payload mismatch: '" + title_ev->title + "'");
        }
        CHECK_MSG(count_request_events(harness, mark, WM_EVENT_TOPLEVEL_SET_TITLE,
                                       toplevel_id) == 1,
                  "set_title must emit exactly one toplevel_set_title event");

        mark = request_count(harness);
        xdg_toplevel_set_app_id(toplevel.xdg_toplevel, "ethics.test");
        CHECK_MSG(wl_display_flush(client.display) >= 0, "flush after set_app_id failed");
        auto app_id_ev = wait_request_event(harness, mark, WM_EVENT_TOPLEVEL_SET_APP_ID,
                                            "toplevel set_app_id event");
        if (app_id_ev.has_value()) {
            CHECK_MSG(app_id_ev->has_payload, "set_app_id event missing payload");
            CHECK_MSG(app_id_ev->id == toplevel_id,
                      "set_app_id callback id mismatch");
            CHECK_MSG(app_id_ev->toplevel_id == toplevel_id,
                      "set_app_id payload toplevel_id mismatch");
            CHECK_MSG(app_id_ev->string_terminated,
                      "set_app_id payload app_id must be NUL-terminated");
            CHECK_MSG(app_id_ev->app_id == "ethics.test",
                      "set_app_id payload mismatch: '" + app_id_ev->app_id + "'");
        }
        CHECK_MSG(count_request_events(harness, mark, WM_EVENT_TOPLEVEL_SET_APP_ID,
                                       toplevel_id) == 1,
                  "set_app_id must emit exactly one toplevel_set_app_id event");

        const uint32_t move_serial = 0x13572468u;
        mark = request_count(harness);
        xdg_toplevel_move(toplevel.xdg_toplevel, client.seat, move_serial);
        CHECK_MSG(wl_display_flush(client.display) >= 0, "flush after move failed");
        auto move_ev = wait_request_event(harness, mark, WM_EVENT_TOPLEVEL_MOVE,
                                          "toplevel move event");
        if (move_ev.has_value()) {
            CHECK_MSG(move_ev->has_payload, "move event missing payload");
            CHECK_MSG(move_ev->id == toplevel_id, "move callback id mismatch");
            CHECK_MSG(move_ev->toplevel_id == toplevel_id, "move payload toplevel_id mismatch");
            CHECK_MSG(move_ev->serial == move_serial, "move payload serial mismatch");
        }
        CHECK_MSG(count_request_events(harness, mark, WM_EVENT_TOPLEVEL_MOVE, toplevel_id) == 1,
                  "move must emit exactly one toplevel_move event");

        const uint32_t resize_serial = 0x24681357u;
        const uint32_t resize_edges = XDG_TOPLEVEL_RESIZE_EDGE_BOTTOM_RIGHT;
        mark = request_count(harness);
        xdg_toplevel_resize(toplevel.xdg_toplevel, client.seat, resize_serial, resize_edges);
        CHECK_MSG(wl_display_flush(client.display) >= 0, "flush after resize failed");
        auto resize_ev = wait_request_event(harness, mark, WM_EVENT_TOPLEVEL_RESIZE,
                                            "toplevel resize event");
        if (resize_ev.has_value()) {
            CHECK_MSG(resize_ev->has_payload, "resize event missing payload");
            CHECK_MSG(resize_ev->id == toplevel_id, "resize callback id mismatch");
            CHECK_MSG(resize_ev->toplevel_id == toplevel_id,
                      "resize payload toplevel_id mismatch");
            CHECK_MSG(resize_ev->serial == resize_serial, "resize payload serial mismatch");
            CHECK_MSG(resize_ev->edges == resize_edges, "resize payload edges mismatch");
        }
        CHECK_MSG(count_request_events(harness, mark, WM_EVENT_TOPLEVEL_RESIZE,
                                       toplevel_id) == 1,
                  "resize must emit exactly one toplevel_resize event");

        auto send_state_request = [&](auto&& issue, WmEventType ev_type, const char* what) {
            const int prev_configure_count = toplevel.configure_count;
            const int prev_surface_configure_count = toplevel.surface_configure_count;
            mark = request_count(harness);
            issue();
            CHECK_MSG(wl_display_flush(client.display) >= 0,
                      std::string("flush failed for ") + what);
            auto state_ev = wait_request_event(harness, mark, ev_type, what);
            if (state_ev.has_value()) {
                CHECK_MSG(state_ev->has_payload, std::string(what) + " missing payload");
                CHECK_MSG(state_ev->id == toplevel_id,
                          std::string(what) + " callback id mismatch");
                CHECK_MSG(state_ev->toplevel_id == toplevel_id,
                          std::string(what) + " toplevel_id mismatch");
            }
            CHECK_MSG(count_request_events(harness, mark, ev_type, toplevel_id) == 1,
                      std::string(what) + " must emit exactly one event");
            const std::string configure_what = std::string("configure after ") + what;
            const bool configured = client_wait(
                client.display,
                [&]() {
                    return toplevel.configure_count > prev_configure_count &&
                           toplevel.surface_configure_count > prev_surface_configure_count;
                },
                configure_what.c_str());
            CHECK_MSG(configured, "timeout waiting for configure after " + std::string(what));
            if (configured) {
                CHECK_MSG(toplevel.configure_serial != 0,
                          "configure serial after " + std::string(what) + " must be nonzero");
                xdg_surface_ack_configure(toplevel.xdg_surface, toplevel.configure_serial);
            }
        };

        send_state_request([&]() { xdg_toplevel_set_maximized(toplevel.xdg_toplevel); },
                           WM_EVENT_TOPLEVEL_MAXIMIZE, "maximize");
        send_state_request(
            [&]() { xdg_toplevel_set_fullscreen(toplevel.xdg_toplevel, nullptr); },
            WM_EVENT_TOPLEVEL_FULLSCREEN, "fullscreen");
        send_state_request([&]() { xdg_toplevel_set_minimized(toplevel.xdg_toplevel); },
                           WM_EVENT_TOPLEVEL_MINIMIZE, "minimize");

        const std::string long_title(400, 'Q');
        const std::string expected_long_title = long_title.substr(0, 255);
        mark = request_count(harness);
        xdg_toplevel_set_title(toplevel.xdg_toplevel, long_title.c_str());
        CHECK_MSG(wl_display_flush(client.display) >= 0, "flush after long title failed");
        CHECK_MSG(wl_display_roundtrip(client.display) >= 0,
                  "roundtrip after long title failed");
        auto long_events = collect_request_events(harness, mark, WM_EVENT_TOPLEVEL_SET_TITLE);
        CHECK_MSG(long_events.size() == 1,
                  "long title must emit exactly one toplevel_set_title event");
        if (!long_events.empty()) {
            const RequestEvent& ev = long_events.front();
            CHECK_MSG(ev.has_payload, "long title event missing payload");
            CHECK_MSG(ev.id == toplevel_id, "long title callback id mismatch");
            CHECK_MSG(ev.toplevel_id == toplevel_id, "long title toplevel_id mismatch");
            CHECK_MSG(ev.string_terminated, "long title payload must be NUL-terminated");
            CHECK_MSG(ev.title.size() == 255, "long title payload must be truncated to 255 bytes");
            CHECK_MSG(!ev.title.empty(), "long title payload must not be empty");
            CHECK_MSG(ev.title == expected_long_title,
                      "long title payload must equal truncated requested title");
        }

        mark = request_count(harness);
        xdg_toplevel_set_title(toplevel.xdg_toplevel, "After Long Title");
        CHECK_MSG(wl_display_flush(client.display) >= 0, "flush after sentinel title failed");
        auto sentinel_ev = wait_request_event(harness, mark, WM_EVENT_TOPLEVEL_SET_TITLE,
                                              "title after long title");
        if (sentinel_ev.has_value()) {
            CHECK_MSG(sentinel_ev->has_payload, "sentinel title event missing payload");
            CHECK_MSG(sentinel_ev->id == toplevel_id,
                      "sentinel title callback id mismatch");
            CHECK_MSG(sentinel_ev->toplevel_id == toplevel_id,
                      "sentinel title toplevel_id mismatch");
            CHECK_MSG(sentinel_ev->string_terminated,
                      "sentinel title payload must be NUL-terminated");
            CHECK_MSG(sentinel_ev->title == "After Long Title",
                      "sentinel title payload mismatch: '" + sentinel_ev->title + "'");
        }
        CHECK_MSG(count_request_events(harness, mark, WM_EVENT_TOPLEVEL_SET_TITLE,
                                       toplevel_id) == 1,
                  "sentinel title must emit exactly one toplevel_set_title event");

        xdg_toplevel_destroy(toplevel.xdg_toplevel);
        toplevel.xdg_toplevel = nullptr;
        xdg_surface_destroy(toplevel.xdg_surface);
        toplevel.xdg_surface = nullptr;
        wl_surface_destroy(toplevel.surface);
        toplevel.surface = nullptr;
        CHECK_MSG(wl_display_roundtrip(client.display) >= 0,
                  "roundtrip after request test toplevel destroy failed");
    }

    runner.stop();
    CHECK_MSG(runner.rc == 0,
              "wlr_bridge_run must return 0 after terminate in request test, got " +
                  std::to_string(runner.rc));
}

bool states_contain(const std::vector<uint32_t>& states, uint32_t flag) {
    return std::find(states.begin(), states.end(), flag) != states.end();
}

void test_xdg_shell_toplevel_configure_close() {
    TempDir temp("configure");
    EnvGuard xdg("XDG_RUNTIME_DIR");
    EnvGuard backends("WLR_BACKENDS");
    EnvGuard outputs("ETHICS_HEADLESS_OUTPUTS");
    EnvGuard size("ETHICS_HEADLESS_SIZE");
    EnvGuard display("WAYLAND_DISPLAY");
    EnvGuard wayland_socket("WAYLAND_SOCKET");
    ::setenv("XDG_RUNTIME_DIR", temp.path.c_str(), 1);
    ::setenv("WLR_BACKENDS", "headless", 1);
    ::setenv("ETHICS_HEADLESS_OUTPUTS", "1", 1);
    ::setenv("ETHICS_HEADLESS_SIZE", "640x480", 1);
    ::unsetenv("WAYLAND_DISPLAY");
    ::unsetenv("WAYLAND_SOCKET");

    const std::string socket_name =
        "ethics-xdg-cfg-test-" + std::to_string(static_cast<long long>(::getpid()));

    CHECK_MSG(!wlr_bridge_toplevel_configure(nullptr, 1, 400, 300, true, true),
              "configure must reject null bridge");
    CHECK_MSG(!wlr_bridge_toplevel_close(nullptr, 1),
              "close must reject null bridge");

    Harness harness;
    BridgeRunner runner;
    CHECK_MSG(runner.start(harness, socket_name),
              "failed to start headless bridge for configure test");
    if (runner.bridge == nullptr) {
        return;
    }

    {
        Client client;
        client.display = wl_display_connect(socket_name.c_str());
        CHECK_MSG(client.display != nullptr, "configure test wl_display_connect failed");
        if (client.display == nullptr) {
            return;
        }
        client.registry = wl_display_get_registry(client.display);
        CHECK_MSG(client.registry != nullptr,
                  "configure test wl_display_get_registry failed");
        if (client.registry != nullptr) {
            wl_registry_add_listener(client.registry, &registry_listener(), &client);
        }
        CHECK_MSG(wl_display_roundtrip(client.display) >= 0,
                  "configure test initial roundtrip failed");
        CHECK_MSG(client.compositor != nullptr, "wl_compositor global missing");
        CHECK_MSG(client.shm != nullptr, "wl_shm global missing");
        CHECK_MSG(client.wm_base != nullptr, "xdg_wm_base global missing");
        if (client.compositor == nullptr || client.shm == nullptr ||
            client.wm_base == nullptr) {
            return;
        }
        xdg_wm_base_add_listener(client.wm_base, &wm_base_listener_instance(), &client);

        wl_surface* trigger = wl_compositor_create_surface(client.compositor);
        CHECK_MSG(trigger != nullptr, "failed to create event-loop trigger surface");
        if (trigger == nullptr) {
            return;
        }

        bool invalid_cfg_zero = false;
        bool invalid_cfg_unknown = false;
        bool invalid_cfg_max = false;
        bool invalid_close_zero = false;
        bool invalid_close_unknown = false;
        bool invalid_close_max = false;
        const auto invalid_ran = run_on_event_loop(
            harness, client.display, trigger,
            [&](WlrBridge* bridge) {
                invalid_cfg_zero =
                    !wlr_bridge_toplevel_configure(bridge, 0, 400, 300, true, true);
                invalid_cfg_unknown = !wlr_bridge_toplevel_configure(
                    bridge, 0xdeadbeefULL, 400, 300, true, true);
                invalid_cfg_max = !wlr_bridge_toplevel_configure(
                    bridge, UINT64_MAX, 400, 300, true, true);
                invalid_close_zero = !wlr_bridge_toplevel_close(bridge, 0);
                invalid_close_unknown =
                    !wlr_bridge_toplevel_close(bridge, 0xdeadbeefULL);
                invalid_close_max = !wlr_bridge_toplevel_close(bridge, UINT64_MAX);
                return true;
            },
            "invalid id configure/close checks on event loop");
        CHECK_MSG(invalid_ran.has_value(),
                  "failed to run invalid id checks on event-loop thread");
        CHECK_MSG(invalid_cfg_zero, "configure must reject id 0");
        CHECK_MSG(invalid_cfg_unknown, "configure must reject unknown id");
        CHECK_MSG(invalid_cfg_max, "configure must reject UINT64_MAX id");
        CHECK_MSG(invalid_close_zero, "close must reject id 0");
        CHECK_MSG(invalid_close_unknown, "close must reject unknown id");
        CHECK_MSG(invalid_close_max, "close must reject UINT64_MAX id");

        const int32_t width = 64;
        const int32_t height = 48;
        ShmBuffer shm;
        CHECK_MSG(create_shm_buffer(temp, client.shm, width, height, &shm),
                  "failed to create shm buffer for configure test");
        if (shm.buffer == nullptr) {
            return;
        }

        ToplevelState toplevel;
        toplevel.surface = wl_compositor_create_surface(client.compositor);
        CHECK_MSG(toplevel.surface != nullptr, "failed to create configure test surface");
        if (toplevel.surface == nullptr) {
            return;
        }
        wl_surface_add_listener(toplevel.surface, &surface_listener(), nullptr);
        toplevel.xdg_surface =
            xdg_wm_base_get_xdg_surface(client.wm_base, toplevel.surface);
        CHECK_MSG(toplevel.xdg_surface != nullptr,
                  "failed to create configure test xdg_surface");
        if (toplevel.xdg_surface == nullptr) {
            return;
        }
        xdg_surface_add_listener(toplevel.xdg_surface, &xdg_surface_listener_instance(),
                                 &toplevel);
        toplevel.xdg_toplevel = xdg_surface_get_toplevel(toplevel.xdg_surface);
        CHECK_MSG(toplevel.xdg_toplevel != nullptr,
                  "failed to create configure test toplevel");
        if (toplevel.xdg_toplevel == nullptr) {
            return;
        }
        xdg_toplevel_add_listener(toplevel.xdg_toplevel,
                                  &xdg_toplevel_listener_instance(), &toplevel);

        wl_surface_commit(toplevel.surface);
        const bool initial_configured = client_wait(
            client.display,
            [&]() {
                return toplevel.configure_count > 0 &&
                       toplevel.surface_configure_count > 0;
            },
            "initial configure for configure test toplevel");
        CHECK_MSG(initial_configured,
                  "timeout waiting for initial configure test configure");
        if (!initial_configured) {
            return;
        }
        CHECK_MSG(toplevel.configure_serial != 0,
                  "initial configure serial must be nonzero");
        xdg_surface_ack_configure(toplevel.xdg_surface, toplevel.configure_serial);

        size_t mark = event_count(harness);
        wl_surface_attach(toplevel.surface, shm.buffer, 0, 0);
        wl_surface_damage(toplevel.surface, 0, 0, width, height);
        wl_surface_commit(toplevel.surface);
        CHECK_MSG(wl_display_roundtrip(client.display) >= 0,
                  "roundtrip after configure test map commit failed");
        auto map_ev = wait_new_event(harness, mark, WM_EVENT_SURFACE_MAP, {},
                                     "configure test surface map event");
        if (!map_ev.has_value()) {
            return;
        }
        const uint64_t toplevel_id = map_ev->id;
        CHECK_MSG(toplevel_id != 0, "configure test toplevel id must be nonzero");

        int prev_cfg = toplevel.configure_count;
        int prev_scfg = toplevel.surface_configure_count;
        const auto cfg_result = run_on_event_loop(
            harness, client.display, trigger,
            [&](WlrBridge* bridge) {
                return wlr_bridge_toplevel_configure(bridge, toplevel_id, 400, 300,
                                                     true, true);
            },
            "configure 400x300 activated tiled on event loop");
        CHECK_MSG(cfg_result.has_value(), "configure did not run on event-loop thread");
        CHECK_MSG(cfg_result.has_value() && *cfg_result,
                  "configure with valid toplevel id must succeed");
        bool got = client_wait(
            client.display,
            [&]() {
                return toplevel.configure_count > prev_cfg &&
                       toplevel.surface_configure_count > prev_scfg;
            },
            "toplevel configure 400x300 activated tiled");
        CHECK_MSG(got, "timeout waiting for 400x300 activated tiled configure");
        if (got) {
            CHECK_MSG(toplevel.configure_width == 400,
                      "configure width must be 400, got " +
                          std::to_string(toplevel.configure_width));
            CHECK_MSG(toplevel.configure_height == 300,
                      "configure height must be 300, got " +
                          std::to_string(toplevel.configure_height));
            const std::vector<uint32_t>& states = toplevel.configure_states;
            CHECK_MSG(states_contain(states, XDG_TOPLEVEL_STATE_ACTIVATED),
                      "configure states must contain activated flag");
            CHECK_MSG(states_contain(states, XDG_TOPLEVEL_STATE_TILED_LEFT),
                      "configure states must contain tiled_left flag");
            CHECK_MSG(states_contain(states, XDG_TOPLEVEL_STATE_TILED_RIGHT),
                      "configure states must contain tiled_right flag");
            CHECK_MSG(states_contain(states, XDG_TOPLEVEL_STATE_TILED_TOP),
                      "configure states must contain tiled_top flag");
            CHECK_MSG(states_contain(states, XDG_TOPLEVEL_STATE_TILED_BOTTOM),
                      "configure states must contain tiled_bottom flag");
            CHECK_MSG(!states_contain(states, XDG_TOPLEVEL_STATE_MAXIMIZED),
                      "configure states must not contain maximized flag");
            CHECK_MSG(!states_contain(states, XDG_TOPLEVEL_STATE_FULLSCREEN),
                      "configure states must not contain fullscreen flag");
            CHECK_MSG(!states_contain(states, XDG_TOPLEVEL_STATE_RESIZING),
                      "configure states must not contain resizing flag");
            CHECK_MSG(states.size() == 5,
                      "configure states must contain exactly activated + four tiled edges, got " +
                          std::to_string(states.size()));
            CHECK_MSG(toplevel.configure_serial != 0,
                      "configure serial must be nonzero");
            xdg_surface_ack_configure(toplevel.xdg_surface, toplevel.configure_serial);
        }

        prev_cfg = toplevel.configure_count;
        prev_scfg = toplevel.surface_configure_count;
        const auto cfg_zero_result = run_on_event_loop(
            harness, client.display, trigger,
            [&](WlrBridge* bridge) {
                return wlr_bridge_toplevel_configure(bridge, toplevel_id, 0, 0,
                                                     false, false);
            },
            "configure 0x0 inactive untiled on event loop");
        CHECK_MSG(cfg_zero_result.has_value(),
                  "configure 0x0 did not run on event-loop thread");
        CHECK_MSG(cfg_zero_result.has_value() && *cfg_zero_result,
                  "configure 0x0 inactive untiled must succeed");
        got = client_wait(
            client.display,
            [&]() {
                return toplevel.configure_count > prev_cfg &&
                       toplevel.surface_configure_count > prev_scfg;
            },
            "toplevel configure 0x0 inactive untiled");
        CHECK_MSG(got, "timeout waiting for 0x0 inactive untiled configure");
        if (got) {
            CHECK_MSG(toplevel.configure_width == 0,
                      "client-decided configure width must be 0, got " +
                          std::to_string(toplevel.configure_width));
            CHECK_MSG(toplevel.configure_height == 0,
                      "client-decided configure height must be 0, got " +
                          std::to_string(toplevel.configure_height));
            const std::vector<uint32_t>& states = toplevel.configure_states;
            CHECK_MSG(!states_contain(states, XDG_TOPLEVEL_STATE_ACTIVATED),
                      "inactive configure must not contain activated flag");
            CHECK_MSG(!states_contain(states, XDG_TOPLEVEL_STATE_TILED_LEFT),
                      "untiled configure must not contain tiled_left flag");
            CHECK_MSG(!states_contain(states, XDG_TOPLEVEL_STATE_TILED_RIGHT),
                      "untiled configure must not contain tiled_right flag");
            CHECK_MSG(!states_contain(states, XDG_TOPLEVEL_STATE_TILED_TOP),
                      "untiled configure must not contain tiled_top flag");
            CHECK_MSG(!states_contain(states, XDG_TOPLEVEL_STATE_TILED_BOTTOM),
                      "untiled configure must not contain tiled_bottom flag");
            CHECK_MSG(states.empty(),
                      "inactive untiled configure states must be empty, got " +
                          std::to_string(states.size()));
            CHECK_MSG(toplevel.configure_serial != 0,
                      "configure serial must be nonzero");
            xdg_surface_ack_configure(toplevel.xdg_surface, toplevel.configure_serial);
        }

        const int prev_close = toplevel.close_count;
        const auto close_result = run_on_event_loop(
            harness, client.display, trigger,
            [&](WlrBridge* bridge) {
                return wlr_bridge_toplevel_close(bridge, toplevel_id);
            },
            "close toplevel on event loop");
        CHECK_MSG(close_result.has_value(), "close did not run on event-loop thread");
        CHECK_MSG(close_result.has_value() && *close_result,
                  "close with valid toplevel id must succeed");
        const bool closed = client_wait(
            client.display,
            [&]() { return toplevel.close_count > prev_close; },
            "toplevel close event");
        CHECK_MSG(closed, "client did not receive xdg_toplevel.close");
        CHECK_MSG(toplevel.close_count == prev_close + 1,
                  "close must deliver exactly one close event");

        mark = event_count(harness);
        xdg_toplevel_destroy(toplevel.xdg_toplevel);
        toplevel.xdg_toplevel = nullptr;
        xdg_surface_destroy(toplevel.xdg_surface);
        toplevel.xdg_surface = nullptr;
        wl_surface_destroy(toplevel.surface);
        toplevel.surface = nullptr;
        CHECK_MSG(wl_display_roundtrip(client.display) >= 0,
                  "roundtrip after configure test toplevel destroy failed");
        auto destroy_ev = wait_new_event(
            harness, mark, WM_EVENT_SURFACE_DESTROY,
            [&](uint64_t id) { return id == toplevel_id; },
            "configure test surface destroy event");
        CHECK_MSG(destroy_ev.has_value(), "missing configure test surface destroy event");

        bool stale_cfg_rejected = false;
        bool stale_close_rejected = false;
        const auto stale_ran = run_on_event_loop(
            harness, client.display, trigger,
            [&](WlrBridge* bridge) {
                stale_cfg_rejected = !wlr_bridge_toplevel_configure(
                    bridge, toplevel_id, 400, 300, true, true);
                stale_close_rejected = !wlr_bridge_toplevel_close(bridge, toplevel_id);
                return true;
            },
            "stale id configure/close checks on event loop");
        CHECK_MSG(stale_ran.has_value(),
                  "failed to run stale id checks on event-loop thread");
        CHECK_MSG(stale_cfg_rejected,
                  "configure must reject destroyed toplevel id (stale generation)");
        CHECK_MSG(stale_close_rejected,
                  "close must reject destroyed toplevel id (stale generation)");

        wl_surface_destroy(trigger);
    }

    runner.stop();
    CHECK_MSG(runner.rc == 0,
              "wlr_bridge_run must return 0 after terminate in configure test, got " +
                  std::to_string(runner.rc));
}

void test_xdg_shell_toplevel_info() {
    TempDir temp("info");
    EnvGuard xdg("XDG_RUNTIME_DIR");
    EnvGuard backends("WLR_BACKENDS");
    EnvGuard outputs("ETHICS_HEADLESS_OUTPUTS");
    EnvGuard size("ETHICS_HEADLESS_SIZE");
    EnvGuard display("WAYLAND_DISPLAY");
    EnvGuard wayland_socket("WAYLAND_SOCKET");
    ::setenv("XDG_RUNTIME_DIR", temp.path.c_str(), 1);
    ::setenv("WLR_BACKENDS", "headless", 1);
    ::setenv("ETHICS_HEADLESS_OUTPUTS", "1", 1);
    ::setenv("ETHICS_HEADLESS_SIZE", "640x480", 1);
    ::unsetenv("WAYLAND_DISPLAY");
    ::unsetenv("WAYLAND_SOCKET");

    const std::string socket_name =
        "ethics-xdg-info-test-" + std::to_string(static_cast<long long>(::getpid()));

    WmToplevelInfo null_info{};
    CHECK_MSG(!wlr_bridge_toplevel_get_info(nullptr, 1, &null_info),
              "toplevel_get_info must reject null bridge");
    CHECK_MSG(!wlr_bridge_toplevel_get_info(nullptr, 1, nullptr),
              "toplevel_get_info must reject null bridge with null info");

    Harness harness;
    BridgeRunner runner;
    CHECK_MSG(runner.start(harness, socket_name),
              "failed to start headless bridge for toplevel info test");
    if (runner.bridge == nullptr) {
        return;
    }

    {
        Client client;
        client.display = wl_display_connect(socket_name.c_str());
        CHECK_MSG(client.display != nullptr, "info test wl_display_connect failed");
        if (client.display == nullptr) {
            return;
        }
        client.registry = wl_display_get_registry(client.display);
        CHECK_MSG(client.registry != nullptr, "info test wl_display_get_registry failed");
        if (client.registry != nullptr) {
            wl_registry_add_listener(client.registry, &registry_listener(), &client);
        }
        CHECK_MSG(wl_display_roundtrip(client.display) >= 0,
                  "info test initial roundtrip failed");
        CHECK_MSG(client.compositor != nullptr, "wl_compositor global missing");
        CHECK_MSG(client.shm != nullptr, "wl_shm global missing");
        CHECK_MSG(client.wm_base != nullptr, "xdg_wm_base global missing");
        if (client.compositor == nullptr || client.shm == nullptr ||
            client.wm_base == nullptr) {
            return;
        }
        xdg_wm_base_add_listener(client.wm_base, &wm_base_listener_instance(), &client);

        wl_surface* trigger = wl_compositor_create_surface(client.compositor);
        CHECK_MSG(trigger != nullptr, "failed to create info test trigger surface");
        if (trigger == nullptr) {
            return;
        }

        bool null_info_rejected = false;
        bool zero_id_rejected = false;
        bool unknown_id_rejected = false;
        bool max_id_rejected = false;
        const auto invalid_ran = run_on_event_loop(
            harness, client.display, trigger,
            [&](WlrBridge* bridge) {
                WmToplevelInfo scratch{};
                null_info_rejected = !wlr_bridge_toplevel_get_info(bridge, 1, nullptr);
                zero_id_rejected = !wlr_bridge_toplevel_get_info(bridge, 0, &scratch);
                unknown_id_rejected =
                    !wlr_bridge_toplevel_get_info(bridge, 0xdeadbeefULL, &scratch);
                max_id_rejected =
                    !wlr_bridge_toplevel_get_info(bridge, UINT64_MAX, &scratch);
                return true;
            },
            "invalid toplevel_get_info checks on event loop");
        CHECK_MSG(invalid_ran.has_value(),
                  "failed to run invalid toplevel_get_info checks on event-loop thread");
        CHECK_MSG(null_info_rejected, "toplevel_get_info must reject null info pointer");
        CHECK_MSG(zero_id_rejected, "toplevel_get_info must reject id 0");
        CHECK_MSG(unknown_id_rejected, "toplevel_get_info must reject unknown id");
        CHECK_MSG(max_id_rejected, "toplevel_get_info must reject UINT64_MAX id");

        const int32_t buffer_width = 400;
        const int32_t buffer_height = 300;
        ShmBuffer shm;
        CHECK_MSG(create_shm_buffer(temp, client.shm, buffer_width, buffer_height, &shm),
                  "failed to create shm buffer for info test");
        if (shm.buffer == nullptr) {
            return;
        }

        ToplevelState toplevel;
        toplevel.surface = wl_compositor_create_surface(client.compositor);
        CHECK_MSG(toplevel.surface != nullptr, "failed to create info test surface");
        if (toplevel.surface == nullptr) {
            return;
        }
        wl_surface_add_listener(toplevel.surface, &surface_listener(), nullptr);
        toplevel.xdg_surface =
            xdg_wm_base_get_xdg_surface(client.wm_base, toplevel.surface);
        CHECK_MSG(toplevel.xdg_surface != nullptr,
                  "failed to create info test xdg_surface");
        if (toplevel.xdg_surface == nullptr) {
            return;
        }
        xdg_surface_add_listener(toplevel.xdg_surface, &xdg_surface_listener_instance(),
                                 &toplevel);
        toplevel.xdg_toplevel = xdg_surface_get_toplevel(toplevel.xdg_surface);
        CHECK_MSG(toplevel.xdg_toplevel != nullptr,
                  "failed to create info test toplevel");
        if (toplevel.xdg_toplevel == nullptr) {
            return;
        }
        xdg_toplevel_add_listener(toplevel.xdg_toplevel,
                                  &xdg_toplevel_listener_instance(), &toplevel);

        xdg_toplevel_set_title(toplevel.xdg_toplevel, "Info Window");
        xdg_toplevel_set_app_id(toplevel.xdg_toplevel, "ethics.info.test");
        xdg_toplevel_set_min_size(toplevel.xdg_toplevel, 320, 200);
        xdg_toplevel_set_max_size(toplevel.xdg_toplevel, 1280, 800);
        wl_surface_commit(toplevel.surface);
        const bool initial_configured = client_wait(
            client.display,
            [&]() {
                return toplevel.configure_count > 0 &&
                       toplevel.surface_configure_count > 0;
            },
            "initial configure for info test toplevel");
        CHECK_MSG(initial_configured,
                  "timeout waiting for initial info test configure");
        if (!initial_configured) {
            return;
        }
        CHECK_MSG(toplevel.configure_serial != 0,
                  "info test initial configure serial must be nonzero");
        xdg_surface_ack_configure(toplevel.xdg_surface, toplevel.configure_serial);

        size_t mark = event_count(harness);
        xdg_surface_set_window_geometry(toplevel.xdg_surface, 10, 20, 300, 250);
        wl_surface_attach(toplevel.surface, shm.buffer, 0, 0);
        wl_surface_damage(toplevel.surface, 0, 0, buffer_width, buffer_height);
        wl_surface_commit(toplevel.surface);
        CHECK_MSG(wl_display_roundtrip(client.display) >= 0,
                  "roundtrip after info test map commit failed");
        auto map_ev = wait_new_event(harness, mark, WM_EVENT_SURFACE_MAP, {},
                                     "info test surface map event");
        if (!map_ev.has_value()) {
            return;
        }
        const uint64_t toplevel_id = map_ev->id;
        CHECK_MSG(toplevel_id != 0, "info test toplevel id must be nonzero");

        WmToplevelInfo info{};
        std::memset(&info, 0x5A, sizeof(info));
        const auto info_ran = run_on_event_loop(
            harness, client.display, trigger,
            [&](WlrBridge* bridge) {
                return wlr_bridge_toplevel_get_info(bridge, toplevel_id, &info);
            },
            "toplevel_get_info for live toplevel on event loop");
        CHECK_MSG(info_ran.has_value(),
                  "toplevel_get_info did not run on event-loop thread");
        CHECK_MSG(info_ran.has_value() && *info_ran,
                  "toplevel_get_info must succeed for live toplevel");
        if (info_ran.has_value() && *info_ran) {
            CHECK_MSG(info.toplevel_id == toplevel_id,
                      "toplevel_get_info toplevel_id mismatch");
            CHECK_MSG(std::string(info.title) == "Info Window",
                      "toplevel_get_info title mismatch: '" +
                          std::string(info.title) + "'");
            CHECK_MSG(std::string(info.app_id) == "ethics.info.test",
                      "toplevel_get_info app_id mismatch: '" +
                          std::string(info.app_id) + "'");
            CHECK_MSG(info.x == 10,
                      "toplevel_get_info x must be 10, got " +
                          std::to_string(info.x));
            CHECK_MSG(info.y == 20,
                      "toplevel_get_info y must be 20, got " +
                          std::to_string(info.y));
            CHECK_MSG(info.width == 300,
                      "toplevel_get_info width must be 300, got " +
                          std::to_string(info.width));
            CHECK_MSG(info.height == 250,
                      "toplevel_get_info height must be 250, got " +
                          std::to_string(info.height));
            CHECK_MSG(info.min_width == 320,
                      "toplevel_get_info min_width must be 320, got " +
                          std::to_string(info.min_width));
            CHECK_MSG(info.min_height == 200,
                      "toplevel_get_info min_height must be 200, got " +
                          std::to_string(info.min_height));
            CHECK_MSG(info.max_width == 1280,
                      "toplevel_get_info max_width must be 1280, got " +
                          std::to_string(info.max_width));
            CHECK_MSG(info.max_height == 800,
                      "toplevel_get_info max_height must be 800, got " +
                          std::to_string(info.max_height));
        }

        const std::string long_title(400, 'T');
        const std::string expected_title = long_title.substr(0, 255);
        const std::string long_app_id(300, 'A');
        const std::string expected_app_id = long_app_id.substr(0, 127);
        xdg_toplevel_set_title(toplevel.xdg_toplevel, long_title.c_str());
        xdg_toplevel_set_app_id(toplevel.xdg_toplevel, long_app_id.c_str());
        CHECK_MSG(wl_display_roundtrip(client.display) >= 0,
                  "roundtrip after long title/app_id for info test failed");

        WmToplevelInfo long_info{};
        std::memset(&long_info, 0x5A, sizeof(long_info));
        const auto long_ran = run_on_event_loop(
            harness, client.display, trigger,
            [&](WlrBridge* bridge) {
                return wlr_bridge_toplevel_get_info(bridge, toplevel_id, &long_info);
            },
            "toplevel_get_info with long title/app_id on event loop");
        CHECK_MSG(long_ran.has_value(),
                  "long title toplevel_get_info did not run on event-loop thread");
        CHECK_MSG(long_ran.has_value() && *long_ran,
                  "toplevel_get_info must succeed with long title/app_id");
        if (long_ran.has_value() && *long_ran) {
            CHECK_MSG(long_info.toplevel_id == toplevel_id,
                      "long title toplevel_get_info id mismatch");
            CHECK_MSG(strnlen(long_info.title, sizeof(long_info.title)) == 255,
                      "long title must be truncated to 255 bytes");
            CHECK_MSG(long_info.title[255] == '\0',
                      "long title must be NUL-terminated at index 255");
            CHECK_MSG(long_info.title[0] == 'T' && long_info.title[254] == 'T',
                      "long title must keep the expected prefix");
            CHECK_MSG(std::string(long_info.title) == expected_title,
                      "long title must equal the truncated requested title");
            CHECK_MSG(strnlen(long_info.app_id, sizeof(long_info.app_id)) == 127,
                      "long app_id must be truncated to 127 bytes");
            CHECK_MSG(long_info.app_id[127] == '\0',
                      "long app_id must be NUL-terminated at index 127");
            CHECK_MSG(long_info.app_id[126] == 'A',
                      "long app_id must keep the expected prefix");
            CHECK_MSG(std::string(long_info.app_id) == expected_app_id,
                      "long app_id must equal the truncated requested app_id");
        }

        xdg_toplevel_destroy(toplevel.xdg_toplevel);
        toplevel.xdg_toplevel = nullptr;
        xdg_surface_destroy(toplevel.xdg_surface);
        toplevel.xdg_surface = nullptr;
        wl_surface_destroy(toplevel.surface);
        toplevel.surface = nullptr;
        CHECK_MSG(wl_display_roundtrip(client.display) >= 0,
                  "roundtrip after info test toplevel destroy failed");

        bool stale_rejected = false;
        const auto stale_ran = run_on_event_loop(
            harness, client.display, trigger,
            [&](WlrBridge* bridge) {
                WmToplevelInfo scratch{};
                stale_rejected =
                    !wlr_bridge_toplevel_get_info(bridge, toplevel_id, &scratch);
                return stale_rejected;
            },
            "stale id toplevel_get_info on event loop");
        CHECK_MSG(stale_ran.has_value(),
                  "stale toplevel_get_info did not run on event-loop thread");
        CHECK_MSG(stale_rejected,
                  "toplevel_get_info must reject destroyed toplevel id");

        wl_surface_destroy(trigger);
    }

    runner.stop();
    CHECK_MSG(runner.rc == 0,
              "wlr_bridge_run must return 0 after terminate in info test, got " +
                  std::to_string(runner.rc));
}

void test_xdg_shell_popup_unconstrain() {
    TempDir temp("popup");
    EnvGuard xdg("XDG_RUNTIME_DIR");
    EnvGuard backends("WLR_BACKENDS");
    EnvGuard outputs("ETHICS_HEADLESS_OUTPUTS");
    EnvGuard size("ETHICS_HEADLESS_SIZE");
    EnvGuard display("WAYLAND_DISPLAY");
    EnvGuard wayland_socket("WAYLAND_SOCKET");
    ::setenv("XDG_RUNTIME_DIR", temp.path.c_str(), 1);
    ::setenv("WLR_BACKENDS", "headless", 1);
    ::setenv("ETHICS_HEADLESS_OUTPUTS", "1", 1);
    ::setenv("ETHICS_HEADLESS_SIZE", "1024x768", 1);
    ::unsetenv("WAYLAND_DISPLAY");
    ::unsetenv("WAYLAND_SOCKET");

    const std::string socket_name =
        "ethics-xdg-popup-test-" + std::to_string(static_cast<long long>(::getpid()));

    CHECK_MSG(!wlr_bridge_xdg_popup_unconstrain(nullptr, 0, 0, 0, 1024, 768),
              "popup unconstrain must reject null bridge with id 0");
    CHECK_MSG(!wlr_bridge_xdg_popup_unconstrain(nullptr, 1, 0, 0, 1024, 768),
              "popup unconstrain must reject null bridge with id 1");
    CHECK_MSG(!wlr_bridge_xdg_popup_unconstrain(nullptr, 0xdeadbeefULL, 0, 0, 1024, 768),
              "popup unconstrain must reject null bridge with unknown id");

    Harness harness;
    BridgeRunner runner;
    CHECK_MSG(runner.start(harness, socket_name),
              "failed to start headless bridge for popup test");
    if (runner.bridge == nullptr) {
        return;
    }

    {
        Client client;
        client.display = wl_display_connect(socket_name.c_str());
        CHECK_MSG(client.display != nullptr, "popup test wl_display_connect failed");
        if (client.display == nullptr) {
            return;
        }
        client.registry = wl_display_get_registry(client.display);
        CHECK_MSG(client.registry != nullptr, "popup test wl_display_get_registry failed");
        if (client.registry != nullptr) {
            wl_registry_add_listener(client.registry, &registry_listener(), &client);
        }
        CHECK_MSG(wl_display_roundtrip(client.display) >= 0,
                  "popup test initial roundtrip failed");
        CHECK_MSG(client.compositor != nullptr, "wl_compositor global missing");
        CHECK_MSG(client.shm != nullptr, "wl_shm global missing");
        CHECK_MSG(client.wm_base != nullptr, "xdg_wm_base global missing");
        if (client.compositor == nullptr || client.shm == nullptr ||
            client.wm_base == nullptr) {
            return;
        }
        xdg_wm_base_add_listener(client.wm_base, &wm_base_listener_instance(), &client);

        wl_surface* trigger = wl_compositor_create_surface(client.compositor);
        CHECK_MSG(trigger != nullptr, "failed to create popup test trigger surface");
        if (trigger == nullptr) {
            return;
        }

        bool invalid_null_bridge = false;
        bool invalid_zero = false;
        bool invalid_unknown = false;
        bool invalid_max = false;
        const auto invalid_ran = run_on_event_loop(
            harness, client.display, trigger,
            [&](WlrBridge* bridge) {
                invalid_null_bridge = !wlr_bridge_xdg_popup_unconstrain(
                    nullptr, 1, 0, 0, 1024, 768);
                invalid_zero =
                    !wlr_bridge_xdg_popup_unconstrain(bridge, 0, 0, 0, 1024, 768);
                invalid_unknown = !wlr_bridge_xdg_popup_unconstrain(
                    bridge, 0xdeadbeefULL, 0, 0, 1024, 768);
                invalid_max = !wlr_bridge_xdg_popup_unconstrain(
                    bridge, UINT64_MAX, 0, 0, 1024, 768);
                return true;
            },
            "invalid popup unconstrain checks on event loop");
        CHECK_MSG(invalid_ran.has_value(),
                  "failed to run invalid popup unconstrain checks on event-loop thread");
        CHECK_MSG(invalid_null_bridge, "popup unconstrain must reject null bridge");
        CHECK_MSG(invalid_zero, "popup unconstrain must reject id 0");
        CHECK_MSG(invalid_unknown, "popup unconstrain must reject unknown id");
        CHECK_MSG(invalid_max, "popup unconstrain must reject UINT64_MAX id");

        const int32_t toplevel_width = 64;
        const int32_t toplevel_height = 48;
        ShmBuffer toplevel_shm;
        CHECK_MSG(create_shm_buffer(temp, client.shm, toplevel_width, toplevel_height,
                                    &toplevel_shm),
                  "failed to create toplevel shm buffer for popup test");
        if (toplevel_shm.buffer == nullptr) {
            return;
        }
        const int32_t popup_width = 200;
        const int32_t popup_height = 100;
        ShmBuffer popup_shm;
        CHECK_MSG(create_shm_buffer(temp, client.shm, popup_width, popup_height,
                                    &popup_shm),
                  "failed to create popup shm buffer for popup test");
        if (popup_shm.buffer == nullptr) {
            return;
        }

        ToplevelState toplevel;
        toplevel.surface = wl_compositor_create_surface(client.compositor);
        CHECK_MSG(toplevel.surface != nullptr,
                  "failed to create popup test toplevel surface");
        if (toplevel.surface == nullptr) {
            return;
        }
        wl_surface_add_listener(toplevel.surface, &surface_listener(), nullptr);
        toplevel.xdg_surface =
            xdg_wm_base_get_xdg_surface(client.wm_base, toplevel.surface);
        CHECK_MSG(toplevel.xdg_surface != nullptr,
                  "failed to create popup test toplevel xdg_surface");
        if (toplevel.xdg_surface == nullptr) {
            return;
        }
        xdg_surface_add_listener(toplevel.xdg_surface, &xdg_surface_listener_instance(),
                                 &toplevel);
        toplevel.xdg_toplevel = xdg_surface_get_toplevel(toplevel.xdg_surface);
        CHECK_MSG(toplevel.xdg_toplevel != nullptr,
                  "failed to create popup test xdg_toplevel");
        if (toplevel.xdg_toplevel == nullptr) {
            return;
        }
        xdg_toplevel_add_listener(toplevel.xdg_toplevel,
                                  &xdg_toplevel_listener_instance(), &toplevel);

        wl_surface_commit(toplevel.surface);
        const bool toplevel_configured = client_wait(
            client.display,
            [&]() {
                return toplevel.configure_count > 0 &&
                       toplevel.surface_configure_count > 0;
            },
            "initial toplevel configure for popup test");
        CHECK_MSG(toplevel_configured,
                  "timeout waiting for popup test toplevel configure");
        if (!toplevel_configured) {
            return;
        }
        CHECK_MSG(toplevel.configure_serial != 0,
                  "popup test toplevel configure serial must be nonzero");
        xdg_surface_ack_configure(toplevel.xdg_surface, toplevel.configure_serial);

        size_t mark = event_count(harness);
        wl_surface_attach(toplevel.surface, toplevel_shm.buffer, 0, 0);
        wl_surface_damage(toplevel.surface, 0, 0, toplevel_width, toplevel_height);
        wl_surface_commit(toplevel.surface);
        CHECK_MSG(wl_display_roundtrip(client.display) >= 0,
                  "roundtrip after popup test toplevel map commit failed");
        auto toplevel_map = wait_new_event(harness, mark, WM_EVENT_SURFACE_MAP, {},
                                           "popup test toplevel map event");
        if (!toplevel_map.has_value()) {
            return;
        }
        const uint64_t toplevel_id = toplevel_map->id;
        CHECK_MSG(toplevel_id != 0, "popup test toplevel id must be nonzero");
        CHECK_MSG(toplevel_map->has_payload &&
                      toplevel_map->payload.surface_id == toplevel_id &&
                      toplevel_map->payload.parent_id == 0,
                  "popup test toplevel map payload mismatch");

        const int32_t naive_x = 1001;
        const int32_t naive_y = 501;
        const size_t popup_start = popup_event_count(harness);
        PopupState popup;
        CHECK_MSG(create_popup(client, toplevel.xdg_surface, 1000, 500, popup_width,
                               popup_height, popup),
                  "failed to create xdg popup");
        if (popup.xdg_popup == nullptr) {
            return;
        }
        CHECK_MSG(wl_display_roundtrip(client.display) >= 0,
                  "roundtrip after xdg popup creation failed");
        auto popup_ev =
            wait_popup_event(harness, popup_start, {}, "xdg popup new event");
        if (!popup_ev.has_value()) {
            return;
        }
        CHECK_MSG(popup_ev->type == static_cast<uint32_t>(WM_EVENT_XDG_POPUP_NEW),
                  "popup event type mismatch");
        CHECK_MSG(popup_ev->has_payload, "popup new event missing WmXdgPopupEvent payload");
        CHECK_MSG(popup_ev->id != 0, "popup new event id must be nonzero");
        const uint64_t popup_id = popup_ev->id;
        CHECK_MSG(popup_ev->has_payload && popup_ev->payload.surface_id == popup_id,
                  "popup new payload surface_id must equal event id");
        CHECK_MSG(popup_ev->has_payload && popup_ev->payload.parent_id == toplevel_id,
                  "popup new payload parent_id must equal toplevel surface id");
        CHECK_MSG(popup_id != toplevel_id, "popup id must differ from toplevel id");
        CHECK_MSG(count_popup_events(harness, popup_start, popup_id) == 1,
                  "creating one popup must emit exactly one xdg_popup_new event");

        WmSurfaceInfo popup_info{};
        const auto popup_info_ran = run_on_event_loop(
            harness, client.display, trigger,
            [&](WlrBridge* bridge) {
                return wlr_bridge_surface_info(bridge, popup_id, &popup_info);
            },
            "popup surface_info on event loop");
        CHECK_MSG(popup_info_ran.has_value(),
                  "popup surface_info did not run on event-loop thread");
        CHECK_MSG(popup_info_ran.has_value() && *popup_info_ran,
                  "popup surface_info must succeed for live popup surface");
        CHECK_MSG(popup_info.id == popup_id, "popup surface_info id mismatch");
        CHECK_MSG(popup_info.parent_id == toplevel_id,
                  "popup surface_info parent_id must equal toplevel id");

        bool toplevel_as_popup_rejected = false;
        const auto toplevel_reject_ran = run_on_event_loop(
            harness, client.display, trigger,
            [&](WlrBridge* bridge) {
                toplevel_as_popup_rejected = !wlr_bridge_xdg_popup_unconstrain(
                    bridge, toplevel_id, 0, 0, 1024, 768);
                return toplevel_as_popup_rejected;
            },
            "toplevel id popup unconstrain rejection on event loop");
        CHECK_MSG(toplevel_reject_ran.has_value(),
                  "failed to run toplevel id popup unconstrain check on event-loop thread");
        CHECK_MSG(toplevel_as_popup_rejected,
                  "popup unconstrain must reject a toplevel surface id");

        wl_surface_commit(popup.surface);
        const bool initial_popup_configured = client_wait(
            client.display,
            [&]() {
                return popup.configure_count > 0 && popup.surface_configure_count > 0;
            },
            "initial xdg popup configure");
        CHECK_MSG(initial_popup_configured,
                  "timeout waiting for initial xdg popup configure");
        if (!initial_popup_configured) {
            return;
        }
        CHECK_MSG(popup.configure_serial != 0,
                  "initial popup configure serial must be nonzero");
        CHECK_MSG(popup.width == popup_width && popup.height == popup_height,
                  "initial popup configure size must match positioner size");
        CHECK_MSG(popup.x == naive_x && popup.y == naive_y,
                  "initial popup configure must use naive unconstrained placement");
        xdg_surface_ack_configure(popup.xdg_surface, popup.configure_serial);

        const int prev_popup_configures = popup.configure_count;
        const int prev_surface_configures = popup.surface_configure_count;
        bool unconstrained = false;
        const auto unconstrain_ran = run_on_event_loop(
            harness, client.display, trigger,
            [&](WlrBridge* bridge) {
                unconstrained = wlr_bridge_xdg_popup_unconstrain(
                    bridge, popup_id, 0, 0, 1024, 768);
                return unconstrained;
            },
            "popup unconstrain on event loop");
        CHECK_MSG(unconstrain_ran.has_value(),
                  "popup unconstrain did not run on event-loop thread");
        CHECK_MSG(unconstrain_ran.has_value() && *unconstrain_ran,
                  "popup unconstrain must succeed for live popup id");
        CHECK_MSG(unconstrained, "popup unconstrain returned false for live popup id");

        const bool constrained_configured = client_wait(
            client.display,
            [&]() {
                return popup.configure_count > prev_popup_configures &&
                       popup.surface_configure_count > prev_surface_configures;
            },
            "constrained xdg popup configure");
        CHECK_MSG(constrained_configured,
                  "timeout waiting for constrained popup configure");
        if (!constrained_configured) {
            return;
        }
        CHECK_MSG(popup.configure_serial != 0,
                  "constrained popup configure serial must be nonzero");
        CHECK_MSG(popup.x >= 0 && popup.y >= 0,
                  "constrained popup position must be non-negative");
        CHECK_MSG(popup.width > 0 && popup.height > 0,
                  "constrained popup size must stay positive");
        CHECK_MSG(popup.x + popup.width <= 1024,
                  "constrained popup right edge must fit policy box width");
        CHECK_MSG(popup.y + popup.height <= 768,
                  "constrained popup bottom edge must fit policy box height");
        CHECK_MSG(!(popup.x == naive_x && popup.y == naive_y),
                  "popup unconstrain must move popup away from naive placement");
        xdg_surface_ack_configure(popup.xdg_surface, popup.configure_serial);

        wl_surface_attach(popup.surface, popup_shm.buffer, 0, 0);
        wl_surface_damage(popup.surface, 0, 0, popup_width, popup_height);
        wl_surface_commit(popup.surface);
        const bool popup_map_synced = client_sync_with_timeout(
            client.display, "popup map commit roundtrip");
        CHECK_MSG(popup_map_synced,
                  "popup surface map commit must complete without hang or protocol error");

        WmSurfaceInfo mapped_popup_info{};
        const auto mapped_info_ran = run_on_event_loop(
            harness, client.display, trigger,
            [&](WlrBridge* bridge) {
                return wlr_bridge_surface_info(bridge, popup_id, &mapped_popup_info);
            },
            "mapped popup surface_info on event loop");
        CHECK_MSG(mapped_info_ran.has_value() && mapped_info_ran.value_or(false),
                  "mapped popup must still resolve via surface_info");
        CHECK_MSG(mapped_popup_info.id == popup_id &&
                      mapped_popup_info.parent_id == toplevel_id,
                  "mapped popup surface_info must keep popup parent id");

        const size_t nested_start = popup_event_count(harness);
        PopupState nested;
        CHECK_MSG(create_popup(client, popup.xdg_surface, 10, 5, 80, 40, nested),
                  "failed to create nested xdg popup");
        if (nested.xdg_popup == nullptr) {
            return;
        }
        CHECK_MSG(wl_display_roundtrip(client.display) >= 0,
                  "roundtrip after nested xdg popup creation failed");
        auto nested_ev =
            wait_popup_event(harness, nested_start, {}, "nested xdg popup new event");
        if (!nested_ev.has_value()) {
            return;
        }
        CHECK_MSG(nested_ev->has_payload, "nested popup event missing payload");
        CHECK_MSG(nested_ev->id != 0, "nested popup id must be nonzero");
        const uint64_t nested_id = nested_ev->id;
        CHECK_MSG(nested_id != popup_id && nested_id != toplevel_id,
                  "nested popup id must be fresh");
        CHECK_MSG(nested_ev->has_payload && nested_ev->payload.surface_id == nested_id,
                  "nested popup payload surface_id must equal event id");
        CHECK_MSG(nested_ev->has_payload && nested_ev->payload.parent_id == popup_id,
                  "nested popup payload parent_id must equal parent popup surface id");

        WmSurfaceInfo nested_info{};
        const auto nested_info_ran = run_on_event_loop(
            harness, client.display, trigger,
            [&](WlrBridge* bridge) {
                return wlr_bridge_surface_info(bridge, nested_id, &nested_info);
            },
            "nested popup surface_info on event loop");
        CHECK_MSG(nested_info_ran.has_value() && nested_info_ran.value_or(false),
                  "nested popup surface_info must succeed");
        CHECK_MSG(nested_info.id == nested_id && nested_info.parent_id == popup_id,
                  "nested popup surface_info parent_id must equal parent popup id");

        size_t nested_destroy_mark = event_count(harness);
        xdg_popup_destroy(nested.xdg_popup);
        nested.xdg_popup = nullptr;
        xdg_surface_destroy(nested.xdg_surface);
        nested.xdg_surface = nullptr;
        wl_surface_destroy(nested.surface);
        nested.surface = nullptr;
        CHECK_MSG(wl_display_roundtrip(client.display) >= 0,
                  "roundtrip after nested popup destroy failed");
        auto nested_destroy = wait_new_event(
            harness, nested_destroy_mark, WM_EVENT_SURFACE_DESTROY,
            [&](uint64_t id) { return id == nested_id; },
            "nested popup surface destroy event");
        CHECK_MSG(nested_destroy.has_value(),
                  "missing nested popup surface destroy event");

        size_t popup_destroy_mark = event_count(harness);
        xdg_popup_destroy(popup.xdg_popup);
        popup.xdg_popup = nullptr;
        xdg_surface_destroy(popup.xdg_surface);
        popup.xdg_surface = nullptr;
        wl_surface_destroy(popup.surface);
        popup.surface = nullptr;
        CHECK_MSG(wl_display_roundtrip(client.display) >= 0,
                  "roundtrip after popup destroy failed");
        auto popup_destroy = wait_new_event(
            harness, popup_destroy_mark, WM_EVENT_SURFACE_DESTROY,
            [&](uint64_t id) { return id == popup_id; },
            "popup surface destroy event");
        CHECK_MSG(popup_destroy.has_value(), "missing popup surface destroy event");

        bool stale_popup_rejected = false;
        bool stale_nested_rejected = false;
        const auto stale_ran = run_on_event_loop(
            harness, client.display, trigger,
            [&](WlrBridge* bridge) {
                stale_popup_rejected = !wlr_bridge_xdg_popup_unconstrain(
                    bridge, popup_id, 0, 0, 1024, 768);
                stale_nested_rejected = !wlr_bridge_xdg_popup_unconstrain(
                    bridge, nested_id, 0, 0, 1024, 768);
                return true;
            },
            "stale popup unconstrain checks on event loop");
        CHECK_MSG(stale_ran.has_value(),
                  "failed to run stale popup unconstrain checks on event-loop thread");
        CHECK_MSG(stale_popup_rejected,
                  "popup unconstrain must reject destroyed popup id");
        CHECK_MSG(stale_nested_rejected,
                  "popup unconstrain must reject destroyed nested popup id");

        const size_t redo_start = popup_event_count(harness);
        PopupState redo_popup;
        CHECK_MSG(create_popup(client, toplevel.xdg_surface, 1000, 500, popup_width,
                               popup_height, redo_popup),
                  "failed to create replacement popup for toplevel destroy test");
        if (redo_popup.xdg_popup == nullptr) {
            return;
        }
        CHECK_MSG(wl_display_roundtrip(client.display) >= 0,
                  "roundtrip after replacement popup creation failed");
        auto redo_ev =
            wait_popup_event(harness, redo_start, {}, "replacement popup new event");
        if (!redo_ev.has_value()) {
            return;
        }
        CHECK_MSG(redo_ev->has_payload && redo_ev->id != 0 &&
                      redo_ev->payload.surface_id == redo_ev->id &&
                      redo_ev->payload.parent_id == toplevel_id,
                  "replacement popup event payload mismatch");
        const uint64_t redo_popup_id = redo_ev->id;

        xdg_toplevel_destroy(toplevel.xdg_toplevel);
        toplevel.xdg_toplevel = nullptr;
        xdg_surface_destroy(toplevel.xdg_surface);
        toplevel.xdg_surface = nullptr;
        wl_surface_destroy(toplevel.surface);
        toplevel.surface = nullptr;
        CHECK_MSG(wl_display_roundtrip(client.display) >= 0,
                  "roundtrip after popup test toplevel destroy failed");

        bool dead_after_toplevel = false;
        const auto dead_ran = run_on_event_loop(
            harness, client.display, trigger,
            [&](WlrBridge* bridge) {
                dead_after_toplevel = !wlr_bridge_xdg_popup_unconstrain(
                    bridge, redo_popup_id, 0, 0, 1024, 768);
                return dead_after_toplevel;
            },
            "popup unconstrain after toplevel destroy on event loop");
        CHECK_MSG(dead_ran.has_value(),
                  "failed to run popup unconstrain check after toplevel destroy");
        CHECK_MSG(dead_after_toplevel,
                  "popup unconstrain must reject popup id after toplevel destroy");

        xdg_popup_destroy(redo_popup.xdg_popup);
        redo_popup.xdg_popup = nullptr;
        xdg_surface_destroy(redo_popup.xdg_surface);
        redo_popup.xdg_surface = nullptr;
        wl_surface_destroy(redo_popup.surface);
        redo_popup.surface = nullptr;
        CHECK_MSG(wl_display_roundtrip(client.display) >= 0,
                  "roundtrip after replacement popup destroy failed");

        wl_surface_destroy(trigger);
    }

    runner.stop();
    CHECK_MSG(runner.rc == 0,
              "wlr_bridge_run must return 0 after terminate in popup test, got " +
                  std::to_string(runner.rc));
}

void test_xdg_shell_decoration_globals() {
    TempDir temp("decoration");
    EnvGuard xdg("XDG_RUNTIME_DIR");
    EnvGuard backends("WLR_BACKENDS");
    EnvGuard outputs("ETHICS_HEADLESS_OUTPUTS");
    EnvGuard size("ETHICS_HEADLESS_SIZE");
    EnvGuard display("WAYLAND_DISPLAY");
    EnvGuard wayland_socket("WAYLAND_SOCKET");
    ::setenv("XDG_RUNTIME_DIR", temp.path.c_str(), 1);
    ::setenv("WLR_BACKENDS", "headless", 1);
    ::setenv("ETHICS_HEADLESS_OUTPUTS", "1", 1);
    ::setenv("ETHICS_HEADLESS_SIZE", "640x480", 1);
    ::unsetenv("WAYLAND_DISPLAY");
    ::unsetenv("WAYLAND_SOCKET");

    const std::string socket_name =
        "ethics-xdg-deco-test-" + std::to_string(static_cast<long long>(::getpid()));

    Harness harness;
    BridgeRunner runner;
    CHECK_MSG(runner.start(harness, socket_name),
              "failed to start headless bridge for decoration test");
    if (runner.bridge == nullptr) {
        return;
    }

    {
        Client client;
        client.display = wl_display_connect(socket_name.c_str());
        CHECK_MSG(client.display != nullptr, "decoration test wl_display_connect failed");
        if (client.display == nullptr) {
            return;
        }
        client.registry = wl_display_get_registry(client.display);
        CHECK_MSG(client.registry != nullptr, "decoration test wl_display_get_registry failed");
        if (client.registry == nullptr) {
            return;
        }
        wl_registry_add_listener(client.registry, &registry_listener(), &client);
        CHECK_MSG(wl_display_roundtrip(client.display) >= 0,
                  "decoration test initial roundtrip failed");

        auto advertised = [&](const char* name) {
            return std::find(client.globals.begin(), client.globals.end(), name) !=
                   client.globals.end();
        };
        CHECK_MSG(advertised("zxdg_decoration_manager_v1"),
                  "registry must advertise zxdg_decoration_manager_v1 global");
        CHECK_MSG(advertised("wp_viewporter"),
                  "registry must advertise wp_viewporter global");
        CHECK_MSG(advertised("wp_fractional_scale_manager_v1"),
                  "registry must advertise wp_fractional_scale_manager_v1 global");
        CHECK_MSG(advertised("wp_single_pixel_buffer_manager_v1"),
                  "registry must advertise wp_single_pixel_buffer_manager_v1 global");
        CHECK_MSG(client.compositor != nullptr, "wl_compositor global missing");
        CHECK_MSG(client.wm_base != nullptr, "xdg_wm_base global missing");
        CHECK_MSG(client.decoration_manager != nullptr,
                  "zxdg_decoration_manager_v1 bind failed");
        if (client.compositor == nullptr || client.wm_base == nullptr ||
            client.decoration_manager == nullptr) {
            return;
        }
        xdg_wm_base_add_listener(client.wm_base, &wm_base_listener_instance(), &client);

        ToplevelState toplevel;
        toplevel.surface = wl_compositor_create_surface(client.compositor);
        CHECK_MSG(toplevel.surface != nullptr,
                  "failed to create decoration test surface");
        if (toplevel.surface == nullptr) {
            return;
        }
        wl_surface_add_listener(toplevel.surface, &surface_listener(), nullptr);
        toplevel.xdg_surface =
            xdg_wm_base_get_xdg_surface(client.wm_base, toplevel.surface);
        CHECK_MSG(toplevel.xdg_surface != nullptr,
                  "failed to create decoration test xdg_surface");
        if (toplevel.xdg_surface == nullptr) {
            return;
        }
        xdg_surface_add_listener(toplevel.xdg_surface,
                                 &xdg_surface_listener_instance(), &toplevel);
        toplevel.xdg_toplevel = xdg_surface_get_toplevel(toplevel.xdg_surface);
        CHECK_MSG(toplevel.xdg_toplevel != nullptr,
                  "failed to create decoration test toplevel");
        if (toplevel.xdg_toplevel == nullptr) {
            return;
        }
        xdg_toplevel_add_listener(toplevel.xdg_toplevel,
                                  &xdg_toplevel_listener_instance(), &toplevel);

        DecorationState decoration;
        decoration.decoration = zxdg_decoration_manager_v1_get_toplevel_decoration(
            client.decoration_manager, toplevel.xdg_toplevel);
        CHECK_MSG(decoration.decoration != nullptr,
                  "failed to create toplevel decoration");
        if (decoration.decoration == nullptr) {
            return;
        }
        zxdg_toplevel_decoration_v1_add_listener(
            decoration.decoration, &decoration_listener_instance(), &decoration);

        wl_surface_commit(toplevel.surface);
        const bool initial_configured = client_wait(
            client.display,
            [&]() {
                return toplevel.configure_count > 0 &&
                       toplevel.surface_configure_count > 0 &&
                       decoration.configure_count > 0;
            },
            "initial configure with decoration mode");
        CHECK_MSG(initial_configured,
                  "timeout waiting for initial configure with decoration mode");
        if (initial_configured) {
            CHECK_MSG(ZXDG_TOPLEVEL_DECORATION_V1_MODE_SERVER_SIDE == 2u,
                      "server-side decoration mode enum must equal 2");
            CHECK_MSG(decoration.configure_count == 1,
                      "initial decoration must receive exactly one configure, got " +
                          std::to_string(decoration.configure_count));
            CHECK_MSG(decoration.last_mode == ZXDG_TOPLEVEL_DECORATION_V1_MODE_SERVER_SIDE,
                      "initial decoration mode must be SERVER_SIDE (2), got " +
                          std::to_string(decoration.last_mode));
            CHECK_MSG(toplevel.configure_serial != 0,
                      "initial configure serial must be nonzero");

            const int prev_count = decoration.configure_count;
            const uint32_t prev_serial = toplevel.configure_serial;
            zxdg_toplevel_decoration_v1_set_mode(
                decoration.decoration, ZXDG_TOPLEVEL_DECORATION_V1_MODE_CLIENT_SIDE);
            CHECK_MSG(wl_display_flush(client.display) >= 0,
                      "flush after client-side decoration mode request failed");
            const bool responded = client_wait(
                client.display,
                [&]() {
                    return decoration.configure_count > prev_count &&
                           toplevel.configure_serial != prev_serial;
                },
                "decoration configure after client-side mode request");
            CHECK_MSG(responded,
                      "timeout waiting for decoration configure after client-side mode request");
            if (responded) {
                CHECK_MSG(decoration.last_mode == ZXDG_TOPLEVEL_DECORATION_V1_MODE_SERVER_SIDE,
                          "decoration mode after client-side request must be forced "
                          "SERVER_SIDE (2), got " +
                              std::to_string(decoration.last_mode));
                CHECK_MSG(toplevel.configure_serial != 0,
                          "configure serial after client-side request must be nonzero");
                xdg_surface_ack_configure(toplevel.xdg_surface,
                                          toplevel.configure_serial);
            }
            CHECK_MSG(std::find(decoration.modes.begin(), decoration.modes.end(),
                                ZXDG_TOPLEVEL_DECORATION_V1_MODE_CLIENT_SIDE) ==
                          decoration.modes.end(),
                      "decoration configure must never report CLIENT_SIDE mode");
        }

        zxdg_toplevel_decoration_v1_destroy(decoration.decoration);
        decoration.decoration = nullptr;
        xdg_toplevel_destroy(toplevel.xdg_toplevel);
        toplevel.xdg_toplevel = nullptr;
        xdg_surface_destroy(toplevel.xdg_surface);
        toplevel.xdg_surface = nullptr;
        wl_surface_destroy(toplevel.surface);
        toplevel.surface = nullptr;
        CHECK_MSG(wl_display_roundtrip(client.display) >= 0,
                  "roundtrip after decoration test toplevel destroy failed");
    }

    runner.stop();
    CHECK_MSG(runner.rc == 0,
              "wlr_bridge_run must return 0 after terminate in decoration test, got " +
                  std::to_string(runner.rc));
}

} // namespace

int main() {
    test_xdg_shell_toplevel_lifecycle();
    test_xdg_shell_toplevel_requests();
    test_xdg_shell_toplevel_configure_close();
    test_xdg_shell_toplevel_info();
    test_xdg_shell_popup_unconstrain();
    test_xdg_shell_decoration_globals();

    if (g_failures != 0) {
        std::cerr << g_failures << " check(s) failed\n";
        return 1;
    }
    std::cout << "all xdg_shell tests passed\n";
    return 0;
}

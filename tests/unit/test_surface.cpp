#include "wm/platform/wlroots_bridge.h"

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
#include <string>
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
            "ethics-surface-" + tag + "-" + std::to_string(static_cast<long long>(::getpid()));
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

void noop_event(void*, uint32_t, uint64_t, const void*) {}

struct SurfaceEvent {
    uint32_t type = 0;
    uint64_t id = 0;
    bool has_payload = false;
    WmSurfaceEvent payload{};
};

struct Harness {
    std::mutex mu;
    std::condition_variable cv;
    WlrBridge* bridge = nullptr;
    std::vector<SurfaceEvent> events;
    bool probe_armed = false;
    uint64_t probe_trigger = 0;
    uint64_t probe_target = 0;
    bool probe_done = false;
    bool probe_ok = false;
    bool probe_null_rejected = false;
    WmSurfaceInfo probe_info{};
};

void surface_event_cb(void* userdata, uint32_t type, uint64_t id, const void* payload) {
    auto* h = static_cast<Harness*>(userdata);
    if (h == nullptr) {
        return;
    }
    std::lock_guard<std::mutex> lock(h->mu);
    if (type == static_cast<uint32_t>(WM_EVENT_SURFACE_COMMIT) ||
        type == static_cast<uint32_t>(WM_EVENT_SURFACE_DESTROY) ||
        type == static_cast<uint32_t>(WM_EVENT_SURFACE_MAP) ||
        type == static_cast<uint32_t>(WM_EVENT_SURFACE_UNMAP)) {
        SurfaceEvent ev{};
        ev.type = type;
        ev.id = id;
        if (payload != nullptr) {
            ev.has_payload = true;
            ev.payload = *static_cast<const WmSurfaceEvent*>(payload);
        }
        h->events.push_back(ev);
    }
    if (type == static_cast<uint32_t>(WM_EVENT_SURFACE_COMMIT) && h->probe_armed &&
        id == h->probe_trigger) {
        h->probe_null_rejected =
            !wlr_bridge_surface_info(h->bridge, h->probe_target, nullptr);
        WmSurfaceInfo info{};
        h->probe_ok = wlr_bridge_surface_info(h->bridge, h->probe_target, &info);
        h->probe_info = info;
        h->probe_armed = false;
        h->probe_done = true;
    }
    h->cv.notify_all();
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

struct Client {
    wl_display* display = nullptr;
    wl_registry* registry = nullptr;
    wl_compositor* compositor = nullptr;
    wl_subcompositor* subcompositor = nullptr;
    std::vector<wl_surface*> surfaces;
    std::vector<wl_subsurface*> subsurfaces;

    ~Client() {
        for (wl_subsurface* sub : subsurfaces) {
            if (sub != nullptr) {
                wl_subsurface_destroy(sub);
            }
        }
        for (wl_surface* surface : surfaces) {
            if (surface != nullptr) {
                wl_surface_destroy(surface);
            }
        }
        if (subcompositor != nullptr) {
            wl_subcompositor_destroy(subcompositor);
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

    wl_surface* create_surface() {
        wl_surface* surface = wl_compositor_create_surface(compositor);
        if (surface != nullptr) {
            wl_surface_add_listener(surface, &surface_listener(), nullptr);
            surfaces.push_back(surface);
        }
        return surface;
    }

    wl_subsurface* create_subsurface(wl_surface* child, wl_surface* parent) {
        wl_subsurface* sub = wl_subcompositor_get_subsurface(subcompositor, child, parent);
        if (sub != nullptr) {
            subsurfaces.push_back(sub);
        }
        return sub;
    }

    void destroy_subsurface(wl_subsurface* sub) {
        if (sub == nullptr) {
            return;
        }
        subsurfaces.erase(std::remove(subsurfaces.begin(), subsurfaces.end(), sub),
                          subsurfaces.end());
        wl_subsurface_destroy(sub);
    }

    void destroy_surface(wl_surface* surface) {
        if (surface == nullptr) {
            return;
        }
        surfaces.erase(std::remove(surfaces.begin(), surfaces.end(), surface), surfaces.end());
        wl_surface_destroy(surface);
    }
};

void registry_handle_global(void* data, wl_registry* registry, uint32_t name,
                            const char* interface, uint32_t version) {
    auto* client = static_cast<Client*>(data);
    if (client == nullptr) {
        return;
    }
    if (std::strcmp(interface, wl_compositor_interface.name) == 0) {
        const uint32_t bind_version = version < 4u ? version : 4u;
        client->compositor = static_cast<wl_compositor*>(
            wl_registry_bind(registry, name, &wl_compositor_interface, bind_version));
    } else if (std::strcmp(interface, wl_subcompositor_interface.name) == 0) {
        client->subcompositor = static_cast<wl_subcompositor*>(
            wl_registry_bind(registry, name, &wl_subcompositor_interface, 1));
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
        bridge = wlr_bridge_create(surface_event_cb, &h);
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

bool probe_surface_info(Harness& h, Client& client, wl_surface* trigger, uint64_t trigger_id,
                        uint64_t target_id, bool* out_ok, WmSurfaceInfo* out_info,
                        const char* what) {
    {
        std::lock_guard<std::mutex> lock(h.mu);
        h.probe_armed = true;
        h.probe_trigger = trigger_id;
        h.probe_target = target_id;
        h.probe_done = false;
        h.probe_ok = false;
        h.probe_null_rejected = false;
        h.probe_info = WmSurfaceInfo{};
    }
    wl_surface_commit(trigger);
    if (wl_display_roundtrip(client.display) < 0) {
        ++g_failures;
        std::cerr << "FAIL roundtrip failed while probing " << what << '\n';
        return false;
    }
    if (!wait_until(h, [&]() { return h.probe_done; }, what)) {
        return false;
    }
    bool null_rejected = false;
    {
        std::lock_guard<std::mutex> lock(h.mu);
        *out_ok = h.probe_ok;
        *out_info = h.probe_info;
        null_rejected = h.probe_null_rejected;
    }
    CHECK_MSG(null_rejected, "null info pointer must be rejected for a live bridge");
    return true;
}

void test_surface_info_rejects_invalid() {
    WmSurfaceInfo info{};
    CHECK_MSG(!wlr_bridge_surface_info(nullptr, 0, &info),
              "null bridge must reject surface info");
    CHECK_MSG(!wlr_bridge_surface_info(nullptr, 1, nullptr),
              "null bridge and info must reject surface info");
    CHECK_MSG(!wlr_bridge_surface_info(nullptr, 0xdeadbeefULL, &info),
              "null bridge must reject unknown surface id");

    TempDir temp("reject");
    EnvGuard xdg("XDG_RUNTIME_DIR");
    EnvGuard backends("WLR_BACKENDS");
    EnvGuard outputs("ETHICS_HEADLESS_OUTPUTS");
    EnvGuard display("WAYLAND_DISPLAY");
    EnvGuard wayland_socket("WAYLAND_SOCKET");
    ::setenv("XDG_RUNTIME_DIR", temp.path.c_str(), 1);
    ::setenv("WLR_BACKENDS", "headless", 1);
    ::setenv("ETHICS_HEADLESS_OUTPUTS", "1", 1);
    ::unsetenv("WAYLAND_DISPLAY");
    ::unsetenv("WAYLAND_SOCKET");

    WlrBridge* bridge = wlr_bridge_create(noop_event, nullptr);
    CHECK_MSG(bridge != nullptr, "wlr_bridge_create failed with headless backend");
    if (bridge != nullptr) {
        CHECK_MSG(!wlr_bridge_surface_info(bridge, 0, &info),
                  "zero surface id must be rejected");
        CHECK_MSG(!wlr_bridge_surface_info(bridge, 0xdeadbeefULL, &info),
                  "unknown surface id must be rejected");
        CHECK_MSG(!wlr_bridge_surface_info(bridge, UINT64_MAX, &info),
                  "all-ones surface id must be rejected");
        CHECK_MSG(!wlr_bridge_surface_info(bridge, 0, nullptr),
                  "null info must be rejected");
        CHECK_MSG(!wlr_bridge_surface_info(bridge, 0xdeadbeefULL, nullptr),
                  "unknown id and null info must be rejected");
        wlr_bridge_destroy(bridge);
    }
}

void test_surface_live_info_subsurface_destroy() {
    TempDir temp("live");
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
        "ethics-surface-test-" + std::to_string(static_cast<long long>(::getpid()));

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
        CHECK_MSG(client.subcompositor != nullptr, "wl_subcompositor global missing");
        if (client.compositor == nullptr || client.subcompositor == nullptr) {
            return;
        }

        wl_surface* trigger_surface = client.create_surface();
        CHECK_MSG(trigger_surface != nullptr, "failed to create trigger surface");
        if (trigger_surface == nullptr) {
            return;
        }

        size_t mark = event_count(harness);
        wl_surface_commit(trigger_surface);
        CHECK_MSG(wl_display_roundtrip(client.display) >= 0,
                  "roundtrip after trigger commit failed");
        auto trigger_ev = wait_new_event(harness, mark, WM_EVENT_SURFACE_COMMIT, {},
                                         "trigger surface commit event");
        if (!trigger_ev.has_value()) {
            return;
        }
        CHECK_MSG(trigger_ev->has_payload, "commit event missing WmSurfaceEvent payload");
        CHECK_MSG(trigger_ev->id != 0, "commit event surface id must be nonzero");
        CHECK_MSG(trigger_ev->has_payload && trigger_ev->payload.surface_id == trigger_ev->id,
                  "commit payload surface_id must match event id");
        CHECK_MSG(trigger_ev->has_payload && trigger_ev->payload.parent_id == 0,
                  "top-level commit payload parent_id must be 0");
        const uint64_t trigger_id = trigger_ev->id;
        if (trigger_id == 0) {
            return;
        }

        auto run_probe = [&](uint64_t target, bool* out_ok, WmSurfaceInfo* out_info,
                             const char* what) -> bool {
            return probe_surface_info(harness, client, trigger_surface, trigger_id, target,
                                      out_ok, out_info, what);
        };

        bool ok = false;
        WmSurfaceInfo info{};
        if (!run_probe(trigger_id, &ok, &info, "trigger info probe")) {
            return;
        }
        CHECK_MSG(ok, "live trigger surface must resolve");
        CHECK_MSG(info.id == trigger_id, "trigger info id mismatch");
        CHECK_MSG(info.parent_id == 0, "trigger parent_id must be 0");
        CHECK_MSG(info.x == 0 && info.y == 0, "trigger offset must be 0,0");

        wl_surface* parent = client.create_surface();
        CHECK_MSG(parent != nullptr, "failed to create parent surface");
        if (parent == nullptr) {
            return;
        }
        mark = event_count(harness);
        wl_surface_commit(parent);
        CHECK_MSG(wl_display_roundtrip(client.display) >= 0,
                  "roundtrip after parent commit failed");
        auto parent_ev = wait_new_event(
            harness, mark, WM_EVENT_SURFACE_COMMIT,
            [&](uint64_t id) { return id != trigger_id; }, "parent surface commit event");
        if (!parent_ev.has_value()) {
            return;
        }
        const uint64_t parent_id = parent_ev->id;
        CHECK_MSG(parent_id != 0 && parent_id != trigger_id,
                  "parent surface id must be fresh");
        CHECK_MSG(parent_ev->has_payload && parent_ev->payload.surface_id == parent_id,
                  "parent commit payload surface_id mismatch");
        CHECK_MSG(parent_ev->has_payload && parent_ev->payload.parent_id == 0,
                  "parent commit payload parent_id must be 0");
        if (parent_id == 0) {
            return;
        }

        ok = false;
        info = {};
        if (!run_probe(parent_id, &ok, &info, "parent info probe")) {
            return;
        }
        CHECK_MSG(ok, "live parent surface must resolve");
        CHECK_MSG(info.id == parent_id, "parent info id mismatch");
        CHECK_MSG(info.parent_id == 0, "non-subsurface parent_id must be 0");
        CHECK_MSG(info.x == 0 && info.y == 0, "non-subsurface offset must be 0,0");

        wl_surface* child = client.create_surface();
        CHECK_MSG(child != nullptr, "failed to create child surface");
        if (child == nullptr) {
            return;
        }
        wl_subsurface* sub = client.create_subsurface(child, parent);
        CHECK_MSG(sub != nullptr, "failed to create wl_subsurface");
        if (sub == nullptr) {
            return;
        }
        const int32_t offset_x = 37;
        const int32_t offset_y = -19;
        wl_subsurface_set_position(sub, offset_x, offset_y);
        mark = event_count(harness);
        wl_surface_commit(child);
        wl_surface_commit(parent);
        CHECK_MSG(wl_display_roundtrip(client.display) >= 0,
                  "roundtrip after subsurface commit failed");

        bool child_seen = false;
        bool parent_commit_seen = false;
        SurfaceEvent child_ev{};
        const bool got_child_events = wait_until(
            harness,
            [&]() {
                for (size_t i = mark; i < harness.events.size(); ++i) {
                    const SurfaceEvent& ev = harness.events[i];
                    if (ev.type != static_cast<uint32_t>(WM_EVENT_SURFACE_COMMIT)) {
                        continue;
                    }
                    if (ev.id == parent_id) {
                        parent_commit_seen = true;
                    } else if (ev.id != trigger_id) {
                        child_seen = true;
                        child_ev = ev;
                    }
                }
                return child_seen && parent_commit_seen;
            },
            "child and parent commit events after subsurface commit");
        if (!got_child_events || !child_seen) {
            return;
        }
        const uint64_t child_id = child_ev.id;
        CHECK_MSG(child_id != 0 && child_id != parent_id && child_id != trigger_id,
                  "child surface id must be distinct");
        CHECK_MSG(child_ev.has_payload && child_ev.payload.surface_id == child_id,
                  "child commit payload surface_id mismatch");
        if (child_id == 0) {
            return;
        }

        ok = false;
        info = {};
        if (!run_probe(child_id, &ok, &info, "subsurface info probe")) {
            return;
        }
        CHECK_MSG(ok, "live subsurface must resolve");
        CHECK_MSG(info.id == child_id, "subsurface info id mismatch");
        CHECK_MSG(info.parent_id == parent_id, "subsurface parent_id mismatch");
        CHECK_MSG(info.x == offset_x && info.y == offset_y,
                  "subsurface offset mismatch: got (" + std::to_string(info.x) + "," +
                      std::to_string(info.y) + ")");

        const int32_t moved_x = -5;
        const int32_t moved_y = 64;
        wl_subsurface_set_position(sub, moved_x, moved_y);
        mark = event_count(harness);
        wl_surface_commit(child);
        wl_surface_commit(parent);
        CHECK_MSG(wl_display_roundtrip(client.display) >= 0,
                  "roundtrip after moved subsurface commit failed");
        auto moved_ev = wait_new_event(
            harness, mark, WM_EVENT_SURFACE_COMMIT,
            [&](uint64_t id) { return id == child_id; },
            "child commit event after offset update");
        if (!moved_ev.has_value()) {
            return;
        }
        CHECK_MSG(moved_ev->has_payload && moved_ev->payload.surface_id == child_id,
                  "moved child commit payload surface_id mismatch");
        CHECK_MSG(moved_ev->has_payload && moved_ev->payload.parent_id == parent_id,
                  "moved child commit payload parent_id mismatch");

        ok = false;
        info = {};
        if (!run_probe(child_id, &ok, &info, "moved subsurface info probe")) {
            return;
        }
        CHECK_MSG(ok, "moved subsurface must resolve");
        CHECK_MSG(info.id == child_id && info.parent_id == parent_id,
                  "moved subsurface ids mismatch");
        CHECK_MSG(info.x == moved_x && info.y == moved_y,
                  "moved subsurface offset mismatch: got (" + std::to_string(info.x) + "," +
                      std::to_string(info.y) + ")");

        ok = false;
        info = {};
        if (!run_probe(parent_id, &ok, &info, "parent after child move probe")) {
            return;
        }
        CHECK_MSG(ok && info.id == parent_id && info.parent_id == 0 && info.x == 0 &&
                      info.y == 0,
                  "parent info must stay top-level (0,0) after child move");

        mark = event_count(harness);
        client.destroy_subsurface(sub);
        sub = nullptr;
        client.destroy_surface(child);
        child = nullptr;
        CHECK_MSG(wl_display_roundtrip(client.display) >= 0,
                  "roundtrip after child destroy failed");
        auto child_destroy_ev = wait_new_event(
            harness, mark, WM_EVENT_SURFACE_DESTROY,
            [&](uint64_t id) { return id == child_id; }, "child surface destroy event");
        if (!child_destroy_ev.has_value()) {
            return;
        }
        CHECK_MSG(child_destroy_ev->has_payload &&
                      child_destroy_ev->payload.surface_id == child_id,
                  "child destroy payload surface_id mismatch");

        ok = true;
        info = {};
        if (!run_probe(child_id, &ok, &info, "destroyed child info probe")) {
            return;
        }
        CHECK_MSG(!ok, "destroyed child surface id must be invalidated");

        ok = false;
        info = {};
        if (!run_probe(parent_id, &ok, &info, "parent after child destroy probe")) {
            return;
        }
        CHECK_MSG(ok && info.id == parent_id && info.parent_id == 0 && info.x == 0 &&
                      info.y == 0,
                  "parent must stay valid after child destroy");

        wl_surface* temp_surface = client.create_surface();
        CHECK_MSG(temp_surface != nullptr, "failed to create temp surface");
        if (temp_surface == nullptr) {
            return;
        }
        mark = event_count(harness);
        wl_surface_commit(temp_surface);
        CHECK_MSG(wl_display_roundtrip(client.display) >= 0,
                  "roundtrip after temp commit failed");
        auto temp_ev = wait_new_event(
            harness, mark, WM_EVENT_SURFACE_COMMIT,
            [&](uint64_t id) { return id != trigger_id && id != parent_id; },
            "temp surface commit event");
        if (!temp_ev.has_value()) {
            return;
        }
        const uint64_t temp_id = temp_ev->id;
        CHECK_MSG(temp_id != 0 && temp_id != child_id,
                  "new surface must not reuse a destroyed surface id without generation bump");
        CHECK_MSG(temp_ev->has_payload && temp_ev->payload.surface_id == temp_id,
                  "temp commit payload surface_id mismatch");
        if (temp_id == 0) {
            return;
        }

        ok = false;
        info = {};
        if (!run_probe(temp_id, &ok, &info, "temp info probe")) {
            return;
        }
        CHECK_MSG(ok && info.id == temp_id && info.parent_id == 0 && info.x == 0 &&
                      info.y == 0,
                  "new temp surface info mismatch");

        ok = true;
        info = {};
        if (!run_probe(child_id, &ok, &info, "stale child id after reuse probe")) {
            return;
        }
        CHECK_MSG(!ok, "stale child id must remain invalid after slot reuse");

        mark = event_count(harness);
        client.destroy_surface(temp_surface);
        temp_surface = nullptr;
        CHECK_MSG(wl_display_roundtrip(client.display) >= 0,
                  "roundtrip after temp destroy failed");
        auto temp_destroy_ev = wait_new_event(
            harness, mark, WM_EVENT_SURFACE_DESTROY,
            [&](uint64_t id) { return id == temp_id; }, "temp surface destroy event");
        if (!temp_destroy_ev.has_value()) {
            return;
        }
        CHECK_MSG(temp_destroy_ev->has_payload &&
                      temp_destroy_ev->payload.surface_id == temp_id,
                  "temp destroy payload surface_id mismatch");

        ok = true;
        info = {};
        if (!run_probe(temp_id, &ok, &info, "destroyed temp info probe")) {
            return;
        }
        CHECK_MSG(!ok, "destroyed temp surface id must be invalidated");

        mark = event_count(harness);
        client.destroy_surface(parent);
        parent = nullptr;
        CHECK_MSG(wl_display_roundtrip(client.display) >= 0,
                  "roundtrip after parent destroy failed");
        auto parent_destroy_ev = wait_new_event(
            harness, mark, WM_EVENT_SURFACE_DESTROY,
            [&](uint64_t id) { return id == parent_id; }, "parent surface destroy event");
        if (!parent_destroy_ev.has_value()) {
            return;
        }
        CHECK_MSG(parent_destroy_ev->has_payload &&
                      parent_destroy_ev->payload.surface_id == parent_id,
                  "parent destroy payload surface_id mismatch");

        ok = true;
        info = {};
        if (!run_probe(parent_id, &ok, &info, "destroyed parent info probe")) {
            return;
        }
        CHECK_MSG(!ok, "destroyed parent surface id must be invalidated");

        mark = event_count(harness);
        client.destroy_surface(trigger_surface);
        trigger_surface = nullptr;
        CHECK_MSG(wl_display_roundtrip(client.display) >= 0,
                  "roundtrip after trigger destroy failed");
        auto trigger_destroy_ev = wait_new_event(
            harness, mark, WM_EVENT_SURFACE_DESTROY,
            [&](uint64_t id) { return id == trigger_id; }, "trigger surface destroy event");
        if (!trigger_destroy_ev.has_value()) {
            return;
        }
        CHECK_MSG(trigger_destroy_ev->has_payload &&
                      trigger_destroy_ev->payload.surface_id == trigger_id,
                  "trigger destroy payload surface_id mismatch");
    }

    runner.stop();
    CHECK_MSG(runner.rc == 0,
              "wlr_bridge_run must return 0 after terminate, got " + std::to_string(runner.rc));
}

} // namespace

int main() {
    test_surface_info_rejects_invalid();
    test_surface_live_info_subsurface_destroy();

    if (g_failures != 0) {
        std::cerr << g_failures << " check(s) failed\n";
        return 1;
    }
    std::cout << "all surface tests passed\n";
    return 0;
}

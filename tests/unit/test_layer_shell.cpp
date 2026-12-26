#include "wm/platform/wlroots_bridge.h"

#include <wayland-client.h>

struct zwlr_layer_shell_v1;
struct zwlr_layer_surface_v1;

extern "C" {
const struct wl_interface* ethics_layer_shell_interface(void);
void ethics_layer_shell_destroy(struct zwlr_layer_shell_v1* shell);
struct zwlr_layer_surface_v1* ethics_layer_shell_get_surface(
    struct zwlr_layer_shell_v1* shell, struct wl_surface* surface,
    struct wl_output* output, uint32_t layer, const char* ns);
void ethics_layer_surface_set_listener(
    struct zwlr_layer_surface_v1* surface, void* user,
    void (*on_configure)(void* user, uint32_t serial, uint32_t width,
                         uint32_t height),
    void (*on_closed)(void* user));
void ethics_layer_surface_set_size(struct zwlr_layer_surface_v1* surface,
                                   uint32_t width, uint32_t height);
void ethics_layer_surface_set_anchor(struct zwlr_layer_surface_v1* surface,
                                     uint32_t anchor);
void ethics_layer_surface_ack_configure(struct zwlr_layer_surface_v1* surface,
                                        uint32_t serial);
void ethics_layer_surface_destroy(struct zwlr_layer_surface_v1* surface);
}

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
            "ethics-layer-" + tag + "-" + std::to_string(static_cast<long long>(::getpid()));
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

struct MapProbe {
    uint64_t id = 0;
    bool ok = false;
    bool null_rejected = false;
    WmSurfaceInfo info{};
};

struct LayerProbe {
    uint64_t id = 0;
    uint32_t event_type = 0;
    bool ok = false;
    bool null_info_rejected = false;
    bool null_bridge_rejected = false;
    bool zero_id_rejected = false;
    bool unknown_id_rejected = false;
    WmLayerInfo info{};
};

struct Harness {
    std::mutex mu;
    std::condition_variable cv;
    WlrBridge* bridge = nullptr;
    std::vector<SurfaceEvent> events;
    std::vector<MapProbe> map_probes;
    std::vector<LayerProbe> layer_probes;
    bool probe_layer = false;
    int output_added = 0;
};

bool is_surface_event(uint32_t type) {
    return type == static_cast<uint32_t>(WM_EVENT_SURFACE_COMMIT) ||
           type == static_cast<uint32_t>(WM_EVENT_SURFACE_DESTROY) ||
           type == static_cast<uint32_t>(WM_EVENT_SURFACE_MAP) ||
           type == static_cast<uint32_t>(WM_EVENT_SURFACE_UNMAP);
}

void bridge_event_cb(void* userdata, uint32_t type, uint64_t id, const void* payload) {
    auto* h = static_cast<Harness*>(userdata);
    if (h == nullptr) {
        return;
    }
    std::lock_guard<std::mutex> lock(h->mu);
    if (type == static_cast<uint32_t>(WM_EVENT_OUTPUT_ADDED)) {
        h->output_added++;
    }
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
    if (type == static_cast<uint32_t>(WM_EVENT_SURFACE_MAP) && h->bridge != nullptr) {
        MapProbe probe{};
        probe.id = id;
        probe.null_rejected = !wlr_bridge_surface_info(h->bridge, id, nullptr);
        probe.ok = wlr_bridge_surface_info(h->bridge, id, &probe.info);
        h->map_probes.push_back(probe);
    }
    if (h->probe_layer && h->bridge != nullptr && is_surface_event(type)) {
        LayerProbe probe{};
        probe.id = id;
        probe.event_type = type;
        WmLayerInfo scratch{};
        probe.ok = wlr_bridge_layer_get_info(h->bridge, id, &probe.info);
        probe.null_info_rejected = !wlr_bridge_layer_get_info(h->bridge, id, nullptr);
        probe.null_bridge_rejected =
            !wlr_bridge_layer_get_info(nullptr, id, &scratch);
        probe.zero_id_rejected = !wlr_bridge_layer_get_info(h->bridge, 0, &scratch);
        probe.unknown_id_rejected = !wlr_bridge_layer_get_info(
            h->bridge, UINT64_C(0x7fffffffffffffff), &scratch);
        h->layer_probes.push_back(probe);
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

size_t count_type_from(Harness& h, size_t from, WmEventType type) {
    std::lock_guard<std::mutex> lock(h.mu);
    size_t count = 0;
    for (size_t i = from; i < h.events.size(); ++i) {
        if (h.events[i].type == static_cast<uint32_t>(type)) {
            ++count;
        }
    }
    return count;
}

std::optional<size_t> find_event_index(
    Harness& h, size_t from, WmEventType type, uint64_t id) {
    std::lock_guard<std::mutex> lock(h.mu);
    for (size_t i = from; i < h.events.size(); ++i) {
        if (h.events[i].type == static_cast<uint32_t>(type) && h.events[i].id == id) {
            return i;
        }
    }
    return std::nullopt;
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

std::optional<LayerProbe> find_layer_probe(Harness& h, uint64_t id,
                                           WmEventType type) {
    std::lock_guard<std::mutex> lock(h.mu);
    for (const LayerProbe& probe : h.layer_probes) {
        if (probe.id == id &&
            probe.event_type == static_cast<uint32_t>(type)) {
            return probe;
        }
    }
    return std::nullopt;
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

struct LayerSurfaceState {
    wl_surface* surface = nullptr;
    zwlr_layer_surface_v1* layer_surface = nullptr;
    int configure_count = 0;
    uint32_t configure_serial = 0;
    uint32_t width = 0;
    uint32_t height = 0;
    int closed_count = 0;
};

constexpr uint32_t kLayerTop = 2;
constexpr uint32_t kAnchorTop = 1;
constexpr uint32_t kAnchorBottom = 2;
constexpr uint32_t kAnchorLeft = 4;
constexpr uint32_t kAnchorRight = 8;
constexpr uint32_t kExclusiveEdgeTop = 1;
constexpr uint32_t kKeyboardInteractivityExclusive = 1;
constexpr uint32_t kOpSetExclusiveZone = 2;
constexpr uint32_t kOpSetMargin = 3;
constexpr uint32_t kOpSetKeyboardInteractivity = 4;

void layer_surface_set_exclusive_zone(zwlr_layer_surface_v1* surface,
                                      int32_t zone) {
    auto* proxy = reinterpret_cast<wl_proxy*>(surface);
    wl_proxy_marshal_flags(proxy, kOpSetExclusiveZone, nullptr,
                           wl_proxy_get_version(proxy), 0, zone);
}

void layer_surface_set_margin(zwlr_layer_surface_v1* surface, int32_t top,
                              int32_t right, int32_t bottom, int32_t left) {
    auto* proxy = reinterpret_cast<wl_proxy*>(surface);
    wl_proxy_marshal_flags(proxy, kOpSetMargin, nullptr,
                           wl_proxy_get_version(proxy), 0, top, right, bottom,
                           left);
}

void layer_surface_set_keyboard_interactivity(zwlr_layer_surface_v1* surface,
                                              uint32_t interactivity) {
    auto* proxy = reinterpret_cast<wl_proxy*>(surface);
    wl_proxy_marshal_flags(proxy, kOpSetKeyboardInteractivity, nullptr,
                           wl_proxy_get_version(proxy), 0, interactivity);
}

void layer_surface_handle_configure(void* data, uint32_t serial,
                                    uint32_t width, uint32_t height) {
    auto* state = static_cast<LayerSurfaceState*>(data);
    if (state == nullptr) {
        return;
    }
    state->configure_count++;
    state->configure_serial = serial;
    state->width = width;
    state->height = height;
}

void layer_surface_handle_closed(void* data) {
    auto* state = static_cast<LayerSurfaceState*>(data);
    if (state == nullptr) {
        return;
    }
    state->closed_count++;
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

struct Client {
    wl_display* display = nullptr;
    wl_registry* registry = nullptr;
    wl_compositor* compositor = nullptr;
    wl_shm* shm = nullptr;
    wl_seat* seat = nullptr;
    zwlr_layer_shell_v1* layer_shell = nullptr;
    std::vector<std::string> globals;

    ~Client() {
        if (layer_shell != nullptr) {
            ethics_layer_shell_destroy(layer_shell);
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
    if (client == nullptr || interface == nullptr) {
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
    } else if (std::strcmp(interface, "zwlr_layer_shell_v1") == 0) {
        const uint32_t bind_version = version < 5u ? version : 5u;
        client->layer_shell = static_cast<zwlr_layer_shell_v1*>(
            wl_registry_bind(registry, name, ethics_layer_shell_interface(),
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

bool create_layer_surface(Client& client, LayerSurfaceState& state, const char* ns) {
    state = LayerSurfaceState{};
    state.surface = wl_compositor_create_surface(client.compositor);
    if (state.surface == nullptr) {
        return false;
    }
    wl_surface_add_listener(state.surface, &surface_listener(), nullptr);
    state.layer_surface = ethics_layer_shell_get_surface(
        client.layer_shell, state.surface, nullptr, kLayerTop, ns);
    if (state.layer_surface == nullptr) {
        return false;
    }
    ethics_layer_surface_set_listener(state.layer_surface, &state,
                                      layer_surface_handle_configure,
                                      layer_surface_handle_closed);
    return true;
}

bool receive_configure(Client& client, LayerSurfaceState& state,
                       uint32_t expected_width, uint32_t expected_height,
                       const char* what) {
    wl_surface_commit(state.surface);
    const bool ok = client_wait(
        client.display,
        [&]() { return state.configure_count > 0 || state.closed_count > 0; },
        what);
    CHECK_MSG(ok, std::string("timeout waiting for ") + what);
    if (!ok) {
        return false;
    }
    CHECK_MSG(state.closed_count == 0,
              std::string(what) + ": layer surface must not be closed");
    CHECK_MSG(state.configure_count == 1,
              std::string(what) + ": initial commit must produce exactly one configure");
    CHECK_MSG(state.configure_serial != 0,
              std::string(what) + ": configure serial must be nonzero");
    CHECK_MSG(state.width == expected_width && state.height == expected_height,
              std::string(what) + ": configure size must be " +
                  std::to_string(expected_width) + "x" +
                  std::to_string(expected_height) + ", got " +
                  std::to_string(state.width) + "x" + std::to_string(state.height));
    if (state.configure_count == 0 || state.closed_count != 0) {
        return false;
    }
    ethics_layer_surface_ack_configure(state.layer_surface, state.configure_serial);
    return true;
}

bool check_surface_payload(const SurfaceEvent& ev, uint64_t expected_id,
                           const char* what) {
    CHECK_MSG(ev.has_payload, std::string(what) + " event missing WmSurfaceEvent payload");
    CHECK_MSG(ev.has_payload && ev.payload.surface_id == expected_id,
              std::string(what) + " payload surface_id mismatch");
    CHECK_MSG(ev.has_payload && ev.payload.parent_id == 0,
              std::string(what) + " payload parent_id must be 0");
    return ev.has_payload && ev.payload.surface_id == expected_id &&
           ev.payload.parent_id == 0;
}

bool setup_client(Client& client, const std::string& socket_name) {
    client.display = wl_display_connect(socket_name.c_str());
    CHECK_MSG(client.display != nullptr, "wl_display_connect failed");
    if (client.display == nullptr) {
        return false;
    }
    client.registry = wl_display_get_registry(client.display);
    CHECK_MSG(client.registry != nullptr, "wl_display_get_registry failed");
    if (client.registry == nullptr) {
        return false;
    }
    wl_registry_add_listener(client.registry, &registry_listener(), &client);
    CHECK_MSG(wl_display_roundtrip(client.display) >= 0, "initial roundtrip failed");
    CHECK_MSG(client.compositor != nullptr, "wl_compositor global missing");
    CHECK_MSG(client.shm != nullptr, "wl_shm global missing");
    CHECK_MSG(client.layer_shell != nullptr, "zwlr_layer_shell_v1 global missing");
    CHECK_MSG(std::find(client.globals.begin(), client.globals.end(),
                        "zwlr_layer_shell_v1") != client.globals.end(),
              "zwlr_layer_shell_v1 not announced by registry");
    return client.compositor != nullptr && client.shm != nullptr &&
           client.layer_shell != nullptr;
}

void set_test_env(const TempDir& temp, const char* outputs, const char* size) {
    ::setenv("XDG_RUNTIME_DIR", temp.path.c_str(), 1);
    ::setenv("WLR_BACKENDS", "headless", 1);
    ::setenv("ETHICS_HEADLESS_OUTPUTS", outputs, 1);
    ::setenv("ETHICS_HEADLESS_SIZE", size, 1);
    ::unsetenv("WAYLAND_DISPLAY");
    ::unsetenv("WAYLAND_SOCKET");
}

void test_layer_shell_lifecycle() {
    TempDir temp("lifecycle");
    EnvGuard xdg("XDG_RUNTIME_DIR");
    EnvGuard backends("WLR_BACKENDS");
    EnvGuard outputs("ETHICS_HEADLESS_OUTPUTS");
    EnvGuard size("ETHICS_HEADLESS_SIZE");
    EnvGuard display("WAYLAND_DISPLAY");
    EnvGuard wayland_socket("WAYLAND_SOCKET");
    set_test_env(temp, "1", "640x480");

    const std::string socket_name =
        "ethics-layer-test-" + std::to_string(static_cast<long long>(::getpid()));

    Harness harness;
    BridgeRunner runner;
    CHECK_MSG(runner.start(harness, socket_name), "failed to start headless bridge");
    if (runner.bridge == nullptr) {
        return;
    }
    CHECK_MSG(wait_until(harness, [&]() { return harness.output_added == 1; },
                         "headless output added"),
              "headless output must be available before layer surface creation");

    {
        Client client;
        if (!setup_client(client, socket_name)) {
            return;
        }
        const int32_t buffer_width = 64;
        const int32_t buffer_height = 48;
        ShmBuffer shm;
        CHECK_MSG(create_shm_buffer(temp, client.shm, buffer_width, buffer_height, &shm),
                  "failed to create shm buffer");
        if (shm.buffer == nullptr) {
            return;
        }

        LayerSurfaceState first;
        CHECK_MSG(create_layer_surface(client, first, "ethics-layer-first"),
                  "failed to create first layer surface");
        if (first.layer_surface == nullptr) {
            return;
        }
        ethics_layer_surface_set_size(first.layer_surface, 0, 0);
        ethics_layer_surface_set_anchor(
            first.layer_surface, kAnchorTop | kAnchorBottom | kAnchorLeft | kAnchorRight);
        if (!receive_configure(client, first, 640, 480,
                               "first layer surface configure from assigned output")) {
            return;
        }

        size_t mark = event_count(harness);
        wl_surface_attach(first.surface, shm.buffer, 0, 0);
        wl_surface_damage(first.surface, 0, 0, buffer_width, buffer_height);
        wl_surface_commit(first.surface);
        CHECK_MSG(wl_display_roundtrip(client.display) >= 0,
                  "roundtrip after first map commit failed");
        auto map_ev = wait_new_event(harness, mark, WM_EVENT_SURFACE_MAP, {},
                                     "first layer surface map event");
        if (!map_ev.has_value()) {
            return;
        }
        CHECK_MSG(map_ev->id != 0, "layer map event surface id must be nonzero");
        if (!check_surface_payload(*map_ev, map_ev->id, "first layer map")) {
            return;
        }
        const uint64_t first_id = map_ev->id;
        CHECK_MSG(count_events_from(harness, mark, WM_EVENT_SURFACE_MAP, first_id) == 1,
                  "layer map commit must emit exactly one map event");
        CHECK_MSG(count_events_from(harness, mark, WM_EVENT_SURFACE_COMMIT, first_id) == 1,
                  "layer commit must not duplicate surface commit event");
        auto probe = find_map_probe(harness, first_id);
        CHECK_MSG(probe.has_value(), "missing surface info probe for mapped layer surface");
        if (probe.has_value()) {
            CHECK_MSG(probe->ok, "mapped layer surface must resolve via surface_info");
            CHECK_MSG(probe->null_rejected, "surface_info must reject null info pointer");
            CHECK_MSG(probe->info.id == first_id, "layer surface_info id mismatch");
            CHECK_MSG(probe->info.parent_id == 0,
                      "layer surface_info parent_id must be 0");
        }

        mark = event_count(harness);
        wl_surface_attach(first.surface, nullptr, 0, 0);
        wl_surface_commit(first.surface);
        CHECK_MSG(wl_display_roundtrip(client.display) >= 0,
                  "roundtrip after null-buffer unmap commit failed");
        auto unmap_ev = wait_new_event(
            harness, mark, WM_EVENT_SURFACE_UNMAP,
            [&](uint64_t id) { return id == first_id; },
            "first layer surface unmap event");
        if (!unmap_ev.has_value()) {
            return;
        }
        check_surface_payload(*unmap_ev, first_id, "first layer unmap");
        CHECK_MSG(count_events_from(harness, mark, WM_EVENT_SURFACE_UNMAP, first_id) == 1,
                  "null-buffer commit must emit exactly one unmap event");
        CHECK_MSG(count_events_from(harness, mark, WM_EVENT_SURFACE_COMMIT, first_id) == 1,
                  "layer unmap commit must not duplicate surface commit event");

        mark = event_count(harness);
        ethics_layer_surface_destroy(first.layer_surface);
        first.layer_surface = nullptr;
        wl_surface_destroy(first.surface);
        first.surface = nullptr;
        CHECK_MSG(wl_display_roundtrip(client.display) >= 0,
                  "roundtrip after first layer destroy failed");
        auto destroy_ev = wait_new_event(
            harness, mark, WM_EVENT_SURFACE_DESTROY,
            [&](uint64_t id) { return id == first_id; },
            "first layer surface destroy event");
        if (!destroy_ev.has_value()) {
            return;
        }
        check_surface_payload(*destroy_ev, first_id, "first layer destroy");
        CHECK_MSG(count_events_from(harness, mark, WM_EVENT_SURFACE_DESTROY, first_id) == 1,
                  "layer destroy must emit exactly one surface destroy event");
        CHECK_MSG(count_events_from(harness, mark, WM_EVENT_SURFACE_UNMAP, first_id) == 0,
                  "destroying an unmapped layer surface must not emit unmap");

        LayerSurfaceState second;
        CHECK_MSG(create_layer_surface(client, second, "ethics-layer-second"),
                  "failed to create second layer surface");
        if (second.layer_surface == nullptr) {
            return;
        }
        ethics_layer_surface_set_size(second.layer_surface, 64, 48);
        ethics_layer_surface_set_anchor(second.layer_surface,
                                        kAnchorTop | kAnchorLeft);
        if (!receive_configure(client, second, 64, 48,
                               "second layer surface desired-size configure")) {
            return;
        }

        mark = event_count(harness);
        wl_surface_attach(second.surface, shm.buffer, 0, 0);
        wl_surface_damage(second.surface, 0, 0, buffer_width, buffer_height);
        wl_surface_commit(second.surface);
        CHECK_MSG(wl_display_roundtrip(client.display) >= 0,
                  "roundtrip after second map commit failed");
        auto second_map = wait_new_event(
            harness, mark, WM_EVENT_SURFACE_MAP,
            [&](uint64_t id) { return id != first_id; },
            "second layer surface map event");
        if (!second_map.has_value()) {
            return;
        }
        const uint64_t second_id = second_map->id;
        CHECK_MSG(second_id != 0 && second_id != first_id,
                  "second layer surface id must be fresh");
        check_surface_payload(*second_map, second_id, "second layer map");
        CHECK_MSG(count_events_from(harness, mark, WM_EVENT_SURFACE_MAP, second_id) == 1,
                  "second layer map commit must emit exactly one map event");
        auto second_probe = find_map_probe(harness, second_id);
        CHECK_MSG(second_probe.has_value() && second_probe->ok &&
                      second_probe->info.id == second_id &&
                      second_probe->info.parent_id == 0,
                  "second mapped layer surface_info mismatch");

        mark = event_count(harness);
        ethics_layer_surface_destroy(second.layer_surface);
        second.layer_surface = nullptr;
        wl_surface_destroy(second.surface);
        second.surface = nullptr;
        CHECK_MSG(wl_display_roundtrip(client.display) >= 0,
                  "roundtrip after mapped layer destroy failed");
        auto mapped_unmap = wait_new_event(
            harness, mark, WM_EVENT_SURFACE_UNMAP,
            [&](uint64_t id) { return id == second_id; },
            "mapped layer destroy unmap event");
        if (!mapped_unmap.has_value()) {
            return;
        }
        check_surface_payload(*mapped_unmap, second_id, "mapped layer destroy unmap");
        auto second_destroy = wait_new_event(
            harness, mark, WM_EVENT_SURFACE_DESTROY,
            [&](uint64_t id) { return id == second_id; },
            "second layer destroy event");
        if (!second_destroy.has_value()) {
            return;
        }
        check_surface_payload(*second_destroy, second_id, "second layer destroy");
        CHECK_MSG(count_events_from(harness, mark, WM_EVENT_SURFACE_UNMAP, second_id) == 1,
                  "destroying mapped layer surface must emit exactly one unmap");
        CHECK_MSG(count_events_from(harness, mark, WM_EVENT_SURFACE_DESTROY, second_id) == 1,
                  "destroying mapped layer surface must emit exactly one destroy");
        auto unmap_index =
            find_event_index(harness, mark, WM_EVENT_SURFACE_UNMAP, second_id);
        auto destroy_index =
            find_event_index(harness, mark, WM_EVENT_SURFACE_DESTROY, second_id);
        CHECK_MSG(unmap_index.has_value() && destroy_index.has_value() &&
                      *unmap_index < *destroy_index,
                  "mapped layer destroy must emit unmap before destroy");
    }

    runner.stop();
    CHECK_MSG(runner.rc == 0,
              "wlr_bridge_run must return 0 after terminate, got " +
                  std::to_string(runner.rc));
}

void test_layer_shell_no_output() {
    TempDir temp("no-output");
    EnvGuard xdg("XDG_RUNTIME_DIR");
    EnvGuard backends("WLR_BACKENDS");
    EnvGuard outputs("ETHICS_HEADLESS_OUTPUTS");
    EnvGuard size("ETHICS_HEADLESS_SIZE");
    EnvGuard display("WAYLAND_DISPLAY");
    EnvGuard wayland_socket("WAYLAND_SOCKET");
    set_test_env(temp, "0", "640x480");

    const std::string socket_name =
        "ethics-layer-noout-test-" + std::to_string(static_cast<long long>(::getpid()));

    Harness harness;
    BridgeRunner runner;
    CHECK_MSG(runner.start(harness, socket_name),
              "failed to start no-output headless bridge");
    if (runner.bridge == nullptr) {
        return;
    }

    {
        Client client;
        if (!setup_client(client, socket_name)) {
            return;
        }
        const size_t mark = event_count(harness);
        LayerSurfaceState state;
        CHECK_MSG(create_layer_surface(client, state, "ethics-layer-no-output"),
                  "failed to create layer surface without outputs");
        if (state.layer_surface == nullptr) {
            return;
        }
        ethics_layer_surface_set_size(state.layer_surface, 64, 48);
        ethics_layer_surface_set_anchor(state.layer_surface,
                                        kAnchorTop | kAnchorLeft);
        wl_surface_commit(state.surface);
        const bool closed = client_wait(
            client.display, [&]() { return state.closed_count > 0; },
            "layer surface closed with no available output");
        CHECK_MSG(closed,
                  "layer surface with no available output must be closed safely");
        CHECK_MSG(state.closed_count == 1,
                  "layer surface without output must receive exactly one closed event");
        CHECK_MSG(state.configure_count == 0,
                  "layer surface without output must not receive configure");
        ethics_layer_surface_destroy(state.layer_surface);
        state.layer_surface = nullptr;
        wl_surface_destroy(state.surface);
        state.surface = nullptr;
        CHECK_MSG(wl_display_roundtrip(client.display) >= 0,
                  "roundtrip after no-output layer destroy failed");
        CHECK_MSG(count_type_from(harness, mark, WM_EVENT_SURFACE_MAP) == 0,
                  "no-output layer surface must not map");
        CHECK_MSG(count_type_from(harness, mark, WM_EVENT_SURFACE_UNMAP) == 0,
                  "no-output layer surface must not unmap");
    }

    runner.stop();
    CHECK_MSG(runner.rc == 0,
              "wlr_bridge_run must return 0 after terminate in no-output test, got " +
                  std::to_string(runner.rc));
}

void test_layer_info() {
    TempDir temp("info");
    EnvGuard xdg("XDG_RUNTIME_DIR");
    EnvGuard backends("WLR_BACKENDS");
    EnvGuard outputs("ETHICS_HEADLESS_OUTPUTS");
    EnvGuard size("ETHICS_HEADLESS_SIZE");
    EnvGuard display("WAYLAND_DISPLAY");
    EnvGuard wayland_socket("WAYLAND_SOCKET");
    set_test_env(temp, "1", "640x480");

    WmLayerInfo scratch{};
    CHECK_MSG(!wlr_bridge_layer_get_info(nullptr, 1, &scratch),
              "layer_get_info must reject null bridge");
    CHECK_MSG(!wlr_bridge_layer_get_info(nullptr, 0, nullptr),
              "layer_get_info must reject null bridge and null info");

    const std::string socket_name =
        "ethics-layer-info-test-" + std::to_string(static_cast<long long>(::getpid()));

    Harness harness;
    BridgeRunner runner;
    CHECK_MSG(runner.start(harness, socket_name),
              "failed to start layer info headless bridge");
    if (runner.bridge == nullptr) {
        return;
    }
    CHECK_MSG(wait_until(harness, [&]() { return harness.output_added == 1; },
                         "headless output added for layer info"),
              "headless output must be available before layer info test");

    {
        Client client;
        if (!setup_client(client, socket_name)) {
            return;
        }
        {
            std::lock_guard<std::mutex> lock(harness.mu);
            harness.probe_layer = true;
        }
        const int32_t buffer_width = 320;
        const int32_t buffer_height = 200;
        ShmBuffer shm;
        CHECK_MSG(create_shm_buffer(temp, client.shm, buffer_width, buffer_height, &shm),
                  "failed to create shm buffer for layer info");
        if (shm.buffer == nullptr) {
            return;
        }

        LayerSurfaceState state;
        CHECK_MSG(create_layer_surface(client, state, "ethics-layer-info"),
                  "failed to create layer surface for info test");
        if (state.layer_surface == nullptr) {
            return;
        }
        ethics_layer_surface_set_size(state.layer_surface, 320, 200);
        ethics_layer_surface_set_anchor(
            state.layer_surface, kAnchorTop | kAnchorLeft | kAnchorRight);
        layer_surface_set_margin(state.layer_surface, 7, 11, 13, 17);
        layer_surface_set_exclusive_zone(state.layer_surface, 42);
        layer_surface_set_keyboard_interactivity(
            state.layer_surface, kKeyboardInteractivityExclusive);
        size_t mark = event_count(harness);
        if (!receive_configure(client, state, 320, 200,
                               "layer info surface configure")) {
            return;
        }
        CHECK_MSG(wl_display_roundtrip(client.display) >= 0,
                  "roundtrip after layer info configure failed");
        auto commit_ev = wait_new_event(harness, mark, WM_EVENT_SURFACE_COMMIT, {},
                                        "layer info initial commit event");
        if (!commit_ev.has_value()) {
            return;
        }
        const uint64_t layer_id = commit_ev->id;
        CHECK_MSG(layer_id != 0, "layer info surface id must be nonzero");

        mark = event_count(harness);
        wl_surface_attach(state.surface, shm.buffer, 0, 0);
        wl_surface_damage(state.surface, 0, 0, buffer_width, buffer_height);
        wl_surface_commit(state.surface);
        CHECK_MSG(wl_display_roundtrip(client.display) >= 0,
                  "roundtrip after layer info map commit failed");
        auto map_ev = wait_new_event(
            harness, mark, WM_EVENT_SURFACE_MAP,
            [&](uint64_t id) { return id == layer_id; },
            "layer info surface map event");
        if (!map_ev.has_value()) {
            return;
        }

        auto probe = find_layer_probe(harness, layer_id, WM_EVENT_SURFACE_MAP);
        CHECK_MSG(probe.has_value(), "missing layer info probe for mapped layer surface");
        if (!probe.has_value()) {
            return;
        }
        CHECK_MSG(probe->ok, "valid layer surface must resolve via layer_get_info");
        CHECK_MSG(probe->null_info_rejected,
                  "layer_get_info must reject null info pointer");
        CHECK_MSG(probe->null_bridge_rejected,
                  "layer_get_info must reject null bridge");
        CHECK_MSG(probe->zero_id_rejected,
                  "layer_get_info must reject surface id 0");
        CHECK_MSG(probe->unknown_id_rejected,
                  "layer_get_info must reject unknown surface id");
        CHECK_MSG(probe->ok && probe->info.surface_id == layer_id,
                  "layer_get_info surface_id mismatch");
        CHECK_MSG(probe->ok && probe->info.layer == kLayerTop,
                  "layer_get_info layer mismatch");
        CHECK_MSG(probe->ok &&
                      probe->info.anchor ==
                          (kAnchorTop | kAnchorLeft | kAnchorRight),
                  "layer_get_info anchor mismatch");
        CHECK_MSG(probe->ok && probe->info.desired_width == 320 &&
                      probe->info.desired_height == 200,
                  "layer_get_info desired size mismatch");
        CHECK_MSG(probe->ok && probe->info.margin_top == 7 &&
                      probe->info.margin_right == 11 &&
                      probe->info.margin_bottom == 13 &&
                      probe->info.margin_left == 17,
                  "layer_get_info margins mismatch");
        CHECK_MSG(probe->ok && probe->info.exclusive_zone == 42,
                  "layer_get_info exclusive zone mismatch");
        CHECK_MSG(probe->ok && probe->info.exclusive_edge == kExclusiveEdgeTop,
                  "layer_get_info exclusive edge must match get_exclusive_edge");
        CHECK_MSG(probe->ok &&
                      probe->info.keyboard_interactivity ==
                          kKeyboardInteractivityExclusive,
                  "layer_get_info keyboard interactivity mismatch");

        mark = event_count(harness);
        wl_surface* plain = wl_compositor_create_surface(client.compositor);
        CHECK_MSG(plain != nullptr, "failed to create non-layer surface");
        if (plain != nullptr) {
            wl_surface_add_listener(plain, &surface_listener(), nullptr);
            wl_surface_attach(plain, shm.buffer, 0, 0);
            wl_surface_damage(plain, 0, 0, buffer_width, buffer_height);
            wl_surface_commit(plain);
            CHECK_MSG(wl_display_roundtrip(client.display) >= 0,
                      "roundtrip after non-layer surface commit failed");
            auto plain_ev = wait_new_event(
                harness, mark, WM_EVENT_SURFACE_COMMIT,
                [&](uint64_t id) { return id != layer_id; },
                "non-layer surface commit event");
            if (plain_ev.has_value()) {
                auto plain_probe = find_layer_probe(
                    harness, plain_ev->id, WM_EVENT_SURFACE_COMMIT);
                CHECK_MSG(plain_probe.has_value(),
                          "missing layer info probe for non-layer surface");
                if (plain_probe.has_value()) {
                    CHECK_MSG(!plain_probe->ok,
                              "non-layer surface must be rejected by layer_get_info");
                }
            }
            wl_surface_destroy(plain);
            CHECK_MSG(wl_display_roundtrip(client.display) >= 0,
                      "roundtrip after non-layer surface destroy failed");
        }

        ethics_layer_surface_destroy(state.layer_surface);
        state.layer_surface = nullptr;
        wl_surface_destroy(state.surface);
        state.surface = nullptr;
        CHECK_MSG(wl_display_roundtrip(client.display) >= 0,
                  "roundtrip after layer info surface destroy failed");
    }

    runner.stop();
    CHECK_MSG(runner.rc == 0,
              "wlr_bridge_run must return 0 after terminate in layer info test, got " +
                  std::to_string(runner.rc));
}

} // namespace

int main() {
    test_layer_shell_lifecycle();
    test_layer_shell_no_output();
    test_layer_info();

    if (g_failures != 0) {
        std::cerr << g_failures << " check(s) failed\n";
        return 1;
    }
    std::cout << "all layer_shell tests passed\n";
    return 0;
}

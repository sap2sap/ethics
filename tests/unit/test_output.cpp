#include "wm/core/output.hpp"
#include "wm/platform/wlroots_bridge.h"

#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <optional>
#include <string>
#include <sys/stat.h>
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

WmOutputInfo make_info(WmOutputId id, uint32_t width, uint32_t height, float scale,
                       uint32_t transform) {
    WmOutputInfo info{};
    info.id = id;
    info.width = width;
    info.height = height;
    info.scale = scale;
    info.transform = transform;
    return info;
}

void test_insert_and_find() {
    wm::OutputRegistry registry;
    CHECK(registry.entries.empty());

    const WmOutputId id = 42;
    wm::Output* inserted = wm::output_registry_upsert(registry, make_info(id, 1920, 1080, 1.5f, 3));
    CHECK(inserted != nullptr);
    CHECK(registry.entries.size() == 1);

    wm::Output* found = wm::output_registry_find(registry, id);
    CHECK(found != nullptr);
    CHECK(found == inserted);
    CHECK(found != nullptr && found->id == id);
    CHECK(found != nullptr && found->width == 1920);
    CHECK(found != nullptr && found->height == 1080);
    CHECK(found != nullptr && found->scale == 1.5f);
    CHECK(found != nullptr && found->transform == 3);

    const wm::OutputRegistry& const_registry = registry;
    const wm::Output* const_found = wm::output_registry_find(const_registry, id);
    CHECK(const_found != nullptr);
    CHECK(const_found == found);
}

void test_full_and_usable_area_mapping() {
    wm::OutputRegistry registry;
    WmOutputInfo info = make_info(7, 1280, 720, 2.0f, 1);
    info.name[0] = 'X';

    wm::Output* out = wm::output_registry_upsert(registry, info);
    CHECK(out != nullptr);
    if (out == nullptr) {
        return;
    }
    CHECK(out->full_area.x == 0.0);
    CHECK(out->full_area.y == 0.0);
    CHECK(out->full_area.width == 1280.0);
    CHECK(out->full_area.height == 720.0);
    CHECK(out->usable_area.x == 0.0);
    CHECK(out->usable_area.y == 0.0);
    CHECK(out->usable_area.width == 1280.0);
    CHECK(out->usable_area.height == 720.0);
}

void test_update_existing() {
    wm::OutputRegistry registry;
    wm::Output* first = wm::output_registry_upsert(registry, make_info(5, 1920, 1080, 1.0f, 0));
    CHECK(first != nullptr);
    if (first == nullptr) {
        return;
    }
    first->full_area.x = 16.0;
    first->full_area.y = 24.0;
    first->usable_area.x = 16.0;
    first->usable_area.y = 24.0;
    first->usable_area.width = 1904.0;
    first->usable_area.height = 1040.0;

    wm::Output* updated =
        wm::output_registry_upsert(registry, make_info(5, 2560, 1440, 1.25f, 6));
    CHECK(updated != nullptr);
    CHECK(updated == first);
    CHECK(registry.entries.size() == 1);

    CHECK(updated != nullptr && updated->id == 5);
    CHECK(updated != nullptr && updated->width == 2560);
    CHECK(updated != nullptr && updated->height == 1440);
    CHECK(updated != nullptr && updated->scale == 1.25f);
    CHECK(updated != nullptr && updated->transform == 6);

    CHECK(updated != nullptr && updated->full_area.x == 16.0);
    CHECK(updated != nullptr && updated->full_area.y == 24.0);
    CHECK(updated != nullptr && updated->full_area.width == 2560.0);
    CHECK(updated != nullptr && updated->full_area.height == 1440.0);

    CHECK(updated != nullptr && updated->usable_area.x == 16.0);
    CHECK(updated != nullptr && updated->usable_area.y == 24.0);
    CHECK(updated != nullptr && updated->usable_area.width == 1904.0);
    CHECK(updated != nullptr && updated->usable_area.height == 1040.0);
}

void test_find_missing() {
    wm::OutputRegistry registry;
    CHECK(wm::output_registry_find(registry, 99) == nullptr);

    wm::output_registry_upsert(registry, make_info(1, 800, 600, 1.0f, 0));
    wm::Output* missing = wm::output_registry_find(registry, 99);
    CHECK(missing == nullptr);

    const wm::OutputRegistry& const_registry = registry;
    CHECK(wm::output_registry_find(const_registry, 99) == nullptr);
}

void test_remove_and_order() {
    wm::OutputRegistry registry;
    wm::output_registry_upsert(registry, make_info(10, 1000, 700, 1.0f, 0));
    wm::output_registry_upsert(registry, make_info(20, 1200, 800, 1.5f, 1));
    wm::output_registry_upsert(registry, make_info(30, 1400, 900, 2.0f, 2));
    CHECK(registry.entries.size() == 3);

    CHECK(wm::output_registry_remove(registry, 999) == false);
    CHECK(registry.entries.size() == 3);

    CHECK(wm::output_registry_remove(registry, 20) == true);
    CHECK(registry.entries.size() == 2);
    CHECK(wm::output_registry_find(registry, 20) == nullptr);
    CHECK(wm::output_registry_find(registry, 10) != nullptr);
    CHECK(wm::output_registry_find(registry, 30) != nullptr);
    CHECK(registry.entries[0].id == 10);
    CHECK(registry.entries[1].id == 30);

    CHECK(wm::output_registry_remove(registry, 20) == false);
    CHECK(registry.entries.size() == 2);

    CHECK(wm::output_registry_remove(registry, 10) == true);
    CHECK(registry.entries.size() == 1);
    CHECK(registry.entries[0].id == 30);

    CHECK(wm::output_registry_remove(registry, 30) == true);
    CHECK(registry.entries.empty());
    CHECK(wm::output_registry_remove(registry, 30) == false);
}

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

    TempDir() {
        const std::filesystem::path base = std::filesystem::temp_directory_path();
        const std::string name =
            "ethics-output-test-" + std::to_string(static_cast<long long>(::getpid()));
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

struct BridgeProbe {
    WlrBridge* bridge = nullptr;
    int expected_outputs = 1;
    uint32_t expected_width = 1024;
    uint32_t expected_height = 768;
    bool remove_all = true;
    int added = 0;
    int removed = 0;
    WmOutputId ids[4] = {};
    WmOutputId removed_ids[4] = {};
    bool info_ok = true;
    bool size_ok = true;
    bool distinct_ok = true;
    bool remove_ok = true;
    bool post_remove_ok = true;
    bool remaining_ok = true;
    bool terminate_ok = true;
};

void bridge_probe_event(void* userdata, uint32_t type, uint64_t id, const void* payload) {
    (void)payload;
    auto* probe = static_cast<BridgeProbe*>(userdata);
    if (probe == nullptr || probe->bridge == nullptr) {
        return;
    }
    if (type == static_cast<uint32_t>(WM_EVENT_OUTPUT_ADDED)) {
        if (probe->added >= 4) {
            probe->info_ok = false;
            return;
        }
        WmOutputInfo info{};
        if (!wlr_bridge_output_get_info(probe->bridge, id, &info)) {
            probe->info_ok = false;
        }
        if (info.width != probe->expected_width || info.height != probe->expected_height) {
            probe->size_ok = false;
        }
        probe->ids[probe->added++] = id;
        if (probe->added == probe->expected_outputs) {
            for (int i = 0; i < probe->added; ++i) {
                for (int j = i + 1; j < probe->added; ++j) {
                    if (probe->ids[i] == probe->ids[j]) {
                        probe->distinct_ok = false;
                    }
                }
            }
            if (probe->remove_all) {
                if (!wlr_bridge_output_remove(probe->bridge, probe->ids[0])) {
                    probe->remove_ok = false;
                }
            } else {
                wlr_bridge_terminate(probe->bridge);
            }
        }
    } else if (type == static_cast<uint32_t>(WM_EVENT_OUTPUT_REMOVED)) {
        if (probe->removed >= 4) {
            probe->post_remove_ok = false;
            return;
        }
        probe->removed_ids[probe->removed++] = id;
        WmOutputInfo info{};
        if (wlr_bridge_output_get_info(probe->bridge, id, &info)) {
            probe->post_remove_ok = false;
        }
        if (wlr_bridge_output_schedule_frame(probe->bridge, id)) {
            probe->post_remove_ok = false;
        }
        if (wlr_bridge_output_remove(probe->bridge, id)) {
            probe->post_remove_ok = false;
        }
        if (probe->removed == 1) {
            for (int i = 1; i < probe->added; ++i) {
                WmOutputInfo other{};
                if (!wlr_bridge_output_get_info(probe->bridge, probe->ids[i], &other)) {
                    probe->remaining_ok = false;
                }
            }
            if (probe->added > 1) {
                if (!wlr_bridge_output_remove(probe->bridge, probe->ids[1])) {
                    probe->remove_ok = false;
                }
            } else {
                wlr_bridge_terminate(probe->bridge);
            }
        } else if (probe->removed == probe->added) {
            wlr_bridge_terminate(probe->bridge);
        }
    }
}

void test_bridge_output_remove_rejects_invalid() {
    CHECK_MSG(!wlr_bridge_output_remove(nullptr, 0),
              "null bridge must reject output removal");
    CHECK_MSG(!wlr_bridge_output_remove(nullptr, 123),
              "null bridge must reject unknown output removal");

    TempDir temp;
    EnvGuard xdg("XDG_RUNTIME_DIR");
    EnvGuard backends("WLR_BACKENDS");
    EnvGuard outputs("ETHICS_HEADLESS_OUTPUTS");
    EnvGuard size("ETHICS_HEADLESS_SIZE");
    ::setenv("XDG_RUNTIME_DIR", temp.path.c_str(), 1);
    ::setenv("WLR_BACKENDS", "headless", 1);
    ::setenv("ETHICS_HEADLESS_OUTPUTS", "1", 1);
    ::setenv("ETHICS_HEADLESS_SIZE", "1024x768", 1);

    WlrBridge* bridge = wlr_bridge_create(bridge_probe_event, nullptr);
    CHECK_MSG(bridge != nullptr, "wlr_bridge_create failed with headless backend");
    if (bridge != nullptr) {
        CHECK_MSG(!wlr_bridge_output_remove(bridge, 0),
                  "bridge must reject output id 0");
        CHECK_MSG(!wlr_bridge_output_remove(bridge, 0xdeadbeefULL),
                  "bridge must reject unknown output id");
        CHECK_MSG(!wlr_bridge_output_remove(bridge, UINT64_MAX),
                  "bridge must reject all-ones output id");
        wlr_bridge_destroy(bridge);
    }
}

void run_bridge_probe(BridgeProbe& probe, const std::string& socket_name) {
    TempDir temp;
    EnvGuard xdg("XDG_RUNTIME_DIR");
    EnvGuard backends("WLR_BACKENDS");
    EnvGuard outputs("ETHICS_HEADLESS_OUTPUTS");
    EnvGuard size("ETHICS_HEADLESS_SIZE");
    EnvGuard display("WAYLAND_DISPLAY");
    ::setenv("XDG_RUNTIME_DIR", temp.path.c_str(), 1);
    ::setenv("WLR_BACKENDS", "headless", 1);
    ::setenv("ETHICS_HEADLESS_OUTPUTS", std::to_string(probe.expected_outputs).c_str(), 1);
    const std::string size_text =
        std::to_string(probe.expected_width) + "x" + std::to_string(probe.expected_height);
    ::setenv("ETHICS_HEADLESS_SIZE", size_text.c_str(), 1);

    WlrBridge* bridge = wlr_bridge_create(bridge_probe_event, &probe);
    CHECK_MSG(bridge != nullptr, "wlr_bridge_create failed with headless backend");
    if (bridge == nullptr) {
        return;
    }
    probe.bridge = bridge;
    CHECK_MSG(wlr_bridge_set_socket_name(bridge, socket_name.c_str()),
              "wlr_bridge_set_socket_name failed");
    CHECK_MSG(wlr_bridge_start(bridge), "wlr_bridge_start failed with headless backend");
    const int rc = wlr_bridge_run(bridge);
    CHECK_MSG(rc == 0, "wlr_bridge_run must return 0 after terminate, got " +
                           std::to_string(rc));
    wlr_bridge_destroy(bridge);
    probe.bridge = nullptr;
}

void test_bridge_single_output_remove_and_shutdown() {
    BridgeProbe probe;
    probe.expected_outputs = 1;
    probe.expected_width = 1024;
    probe.expected_height = 768;
    probe.remove_all = true;
    run_bridge_probe(probe, "ethics-output-single-" +
                                std::to_string(static_cast<long long>(::getpid())));

    CHECK_MSG(probe.added == 1, "expected exactly one OUTPUT_ADDED event");
    CHECK_MSG(probe.removed == 1, "expected exactly one OUTPUT_REMOVED event");
    CHECK_MSG(probe.info_ok, "output info lookup failed for added output");
    CHECK_MSG(probe.size_ok, "headless output size did not match ETHICS_HEADLESS_SIZE");
    CHECK_MSG(probe.remove_ok, "wlr_bridge_output_remove rejected a valid output id");
    CHECK_MSG(probe.post_remove_ok,
              "removed output id must be invalid for info/schedule/remove");
    CHECK_MSG(probe.removed == 1 && probe.removed_ids[0] == probe.ids[0],
              "OUTPUT_REMOVED id must match removed output");
}

void test_bridge_multi_output_remove_and_shutdown() {
    BridgeProbe probe;
    probe.expected_outputs = 2;
    probe.expected_width = 640;
    probe.expected_height = 480;
    probe.remove_all = true;
    run_bridge_probe(probe, "ethics-output-multi-" +
                                std::to_string(static_cast<long long>(::getpid())));

    CHECK_MSG(probe.added == 2, "expected exactly two OUTPUT_ADDED events");
    CHECK_MSG(probe.removed == 2, "expected exactly two OUTPUT_REMOVED events");
    CHECK_MSG(probe.info_ok, "output info lookup failed for added output");
    CHECK_MSG(probe.size_ok, "multi-output size did not match ETHICS_HEADLESS_SIZE");
    CHECK_MSG(probe.distinct_ok, "multi-output ids must be distinct");
    CHECK_MSG(probe.remove_ok, "wlr_bridge_output_remove rejected a valid output id");
    CHECK_MSG(probe.post_remove_ok,
              "removed output id must be invalid for info/schedule/remove");
    CHECK_MSG(probe.remaining_ok, "remaining output must stay valid after removing one");
    CHECK_MSG(probe.removed == 2 && probe.removed_ids[0] == probe.ids[0] &&
                  probe.removed_ids[1] == probe.ids[1],
              "OUTPUT_REMOVED ids must match removed outputs in order");
}

void test_bridge_live_output_clean_shutdown() {
    BridgeProbe probe;
    probe.expected_outputs = 1;
    probe.expected_width = 800;
    probe.expected_height = 600;
    probe.remove_all = false;
    run_bridge_probe(probe, "ethics-output-live-" +
                                std::to_string(static_cast<long long>(::getpid())));

    CHECK_MSG(probe.added == 1, "expected exactly one OUTPUT_ADDED event");
    CHECK_MSG(probe.removed == 0, "no OUTPUT_REMOVED expected before shutdown");
    CHECK_MSG(probe.info_ok, "output info lookup failed for added output");
    CHECK_MSG(probe.size_ok, "headless output size did not match ETHICS_HEADLESS_SIZE");
}

} // namespace

int main() {
    test_insert_and_find();
    test_full_and_usable_area_mapping();
    test_update_existing();
    test_find_missing();
    test_remove_and_order();
    test_bridge_output_remove_rejects_invalid();
    test_bridge_single_output_remove_and_shutdown();
    test_bridge_multi_output_remove_and_shutdown();
    test_bridge_live_output_clean_shutdown();

    if (g_failures != 0) {
        std::cerr << g_failures << " check(s) failed\n";
        return 1;
    }
    std::cout << "all output tests passed\n";
    return 0;
}

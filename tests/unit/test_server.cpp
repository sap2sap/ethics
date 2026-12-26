#include "wm/app/server.hpp"
#include "wm/platform/wlroots_bridge.h"

#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <optional>
#include <string>
#include <sys/stat.h>
#include <thread>
#include <unistd.h>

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

    TempDir() {
        const std::filesystem::path base = std::filesystem::temp_directory_path();
        const std::string name =
            "ethics-server-test-" + std::to_string(static_cast<long long>(::getpid()));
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

void test_safe_before_start() {
    wm::server_stop();
    wm::server_shutdown();
    CHECK_MSG(!wm::server_active(), "server must not be active before start");
}

void noop_event(void*, uint32_t, uint64_t, const void*) {}

void test_output_schedule_frame_rejects_invalid() {
    CHECK_MSG(!wlr_bridge_output_schedule_frame(nullptr, 0),
              "null bridge must reject output frame scheduling");
    CHECK_MSG(!wlr_bridge_output_schedule_frame(nullptr, 123),
              "null bridge must reject unknown output id");

    TempDir temp;
    EnvGuard xdg("XDG_RUNTIME_DIR");
    EnvGuard backends("WLR_BACKENDS");
    ::setenv("XDG_RUNTIME_DIR", temp.path.c_str(), 1);
    ::setenv("WLR_BACKENDS", "headless", 1);

    WlrBridge* bridge = wlr_bridge_create(noop_event, nullptr);
    CHECK_MSG(bridge != nullptr, "wlr_bridge_create failed with headless backend");
    if (bridge != nullptr) {
        CHECK_MSG(!wlr_bridge_output_schedule_frame(bridge, 0),
                  "bridge must reject output id 0");
        CHECK_MSG(!wlr_bridge_output_schedule_frame(bridge, 0xdeadbeefULL),
                  "bridge must reject unknown output id");
        CHECK_MSG(!wlr_bridge_output_schedule_frame(bridge, UINT64_MAX),
                  "bridge must reject all-ones output id");
        wlr_bridge_destroy(bridge);
    }
}

void test_seat_forwarding_rejects_invalid() {
    CHECK_MSG(!wlr_bridge_seat_pointer_enter(nullptr, 1, 0.0, 0.0),
              "null bridge must reject pointer enter");
    CHECK_MSG(!wlr_bridge_seat_pointer_motion(nullptr, 1, 0, 0.0, 0.0),
              "null bridge must reject pointer motion");
    CHECK_MSG(!wlr_bridge_seat_pointer_button(nullptr, 1, 0, 272, true),
              "null bridge must reject pointer button");
    CHECK_MSG(!wlr_bridge_seat_pointer_axis(nullptr, 1, 0, 0, 1.0),
              "null bridge must reject pointer axis");
    CHECK_MSG(!wlr_bridge_seat_keyboard_enter(nullptr, 1),
              "null bridge must reject keyboard enter");

    TempDir temp;
    EnvGuard xdg("XDG_RUNTIME_DIR");
    EnvGuard backends("WLR_BACKENDS");
    ::setenv("XDG_RUNTIME_DIR", temp.path.c_str(), 1);
    ::setenv("WLR_BACKENDS", "headless", 1);

    WlrBridge* bridge = wlr_bridge_create(noop_event, nullptr);
    CHECK_MSG(bridge != nullptr, "wlr_bridge_create failed with headless backend");
    if (bridge != nullptr) {
        CHECK_MSG(!wlr_bridge_seat_pointer_enter(bridge, 0, 0.0, 0.0),
                  "bridge must reject surface id 0");
        CHECK_MSG(!wlr_bridge_seat_pointer_motion(bridge, 0xdeadbeefULL, 0, 1.0, 1.0),
                  "bridge must reject unknown surface id");
        CHECK_MSG(!wlr_bridge_seat_pointer_button(bridge, UINT64_MAX, 0, 272, true),
                  "bridge must reject all-ones surface id");
        CHECK_MSG(!wlr_bridge_seat_pointer_axis(bridge, 0xdeadbeefULL, 0, 0, 1.0),
                  "bridge must reject unknown surface id for axis");
        CHECK_MSG(!wlr_bridge_seat_keyboard_enter(bridge, 0xdeadbeefULL),
                  "bridge must reject unknown surface id for keyboard");
        wlr_bridge_destroy(bridge);
    }
}

void test_headless_start_stop_shutdown() {
    TempDir temp;
    CHECK_MSG(std::filesystem::is_directory(temp.path), "failed to create temp runtime dir");

    const std::string config_path = (temp.path / "ethics.toml").string();
    {
        std::ofstream out(config_path);
        out << "[layout]\n";
    }

    EnvGuard xdg("XDG_RUNTIME_DIR");
    EnvGuard backends("WLR_BACKENDS");
    ::setenv("XDG_RUNTIME_DIR", temp.path.c_str(), 1);
    ::setenv("WLR_BACKENDS", "headless", 1);

    wm::ServerOptions options;
    options.config_path = config_path;
    options.socket_name =
        "ethics-test-" + std::to_string(static_cast<long long>(::getpid()));

    const bool started = wm::server_start(options);
    CHECK_MSG(started, "server_start failed with headless backend");
    if (started) {
        CHECK_MSG(wm::server_active(), "server_active must be true after server_start");

        wm::server_stop();
        const int rc = wm::server_run();
        CHECK_MSG(rc == 0, "server_run must return 0 after server_stop, got " + std::to_string(rc));
    }

    wm::server_shutdown();
    CHECK_MSG(!wm::server_active(), "server_active must be false after server_shutdown");
}

void test_multi_output_headless_run_and_shutdown() {
    TempDir temp;
    CHECK_MSG(std::filesystem::is_directory(temp.path), "failed to create temp runtime dir");

    const std::string config_path = (temp.path / "ethics.toml").string();
    {
        std::ofstream out(config_path);
        out << "[layout]\n";
    }

    EnvGuard xdg("XDG_RUNTIME_DIR");
    EnvGuard backends("WLR_BACKENDS");
    EnvGuard outputs("ETHICS_HEADLESS_OUTPUTS");
    EnvGuard size("ETHICS_HEADLESS_SIZE");
    EnvGuard display("WAYLAND_DISPLAY");
    ::setenv("XDG_RUNTIME_DIR", temp.path.c_str(), 1);
    ::setenv("WLR_BACKENDS", "headless", 1);
    ::setenv("ETHICS_HEADLESS_OUTPUTS", "2", 1);
    ::setenv("ETHICS_HEADLESS_SIZE", "800x600", 1);

    wm::ServerOptions options;
    options.config_path = config_path;
    options.socket_name =
        "ethics-server-multi-" + std::to_string(static_cast<long long>(::getpid()));

    const bool started = wm::server_start(options);
    CHECK_MSG(started, "server_start failed with two headless outputs");
    if (started) {
        int rc = -1;
        std::thread runner([&rc]() { rc = wm::server_run(); });
        std::this_thread::sleep_for(std::chrono::milliseconds(200));
        wm::server_stop();
        runner.join();
        CHECK_MSG(rc == 0, "server_run must return 0 after server_stop, got " +
                               std::to_string(rc));
    }

    wm::server_shutdown();
    CHECK_MSG(!wm::server_active(), "server_active must be false after server_shutdown");
}

} // namespace

int main() {
    test_safe_before_start();
    test_output_schedule_frame_rejects_invalid();
    test_seat_forwarding_rejects_invalid();
    test_headless_start_stop_shutdown();
    test_multi_output_headless_run_and_shutdown();

    if (g_failures != 0) {
        std::cerr << g_failures << " check(s) failed\n";
        return 1;
    }
    std::cout << "all server tests passed\n";
    return 0;
}

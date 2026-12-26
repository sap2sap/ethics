#include "wm/app/server.hpp"

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <optional>
#include <string>
#include <sys/stat.h>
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

} // namespace

int main() {
    test_safe_before_start();
    test_headless_start_stop_shutdown();

    if (g_failures != 0) {
        std::cerr << g_failures << " check(s) failed\n";
        return 1;
    }
    std::cout << "all server tests passed\n";
    return 0;
}

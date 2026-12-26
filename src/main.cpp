#include "version.hpp"
#include "wm/app/lifecycle.hpp"
#include "wm/app/server.hpp"
#include "wm/config/active.hpp"
#include "wm/config/load.hpp"
#include "wm/util/log.hpp"

#include <cstdio>
#include <cstring>
#include <memory>
#include <string>
#include <unordered_set>
#include <utility>
#include <vector>

namespace {

std::string format_rejection(const std::vector<wm::ConfigError>& errors) {
    std::vector<std::string> parts;
    std::unordered_set<std::string> seen;
    bool has_lines = false;

    for (const wm::ConfigError& error : errors) {
        std::string token;
        if (error.line > 0) {
            token = std::to_string(error.line);
            has_lines = true;
        } else {
            token = !error.message.empty() ? error.message : error.key;
            if (token.empty()) {
                token = "unknown error";
            }
        }
        if (seen.insert(token).second) {
            parts.push_back(std::move(token));
        }
    }

    std::string joined;
    for (std::size_t i = 0; i < parts.size(); ++i) {
        if (i > 0) {
            joined += "; ";
        }
        joined += parts[i];
    }

    if (has_lines) {
        return "config rejected at lines: " + joined;
    }
    return "config rejected: " + joined;
}

void print_usage(std::FILE* out, const char* argv0) {
    std::fprintf(out,
        "usage: %s [options]\n"
        "\n"
        "options:\n"
        "  --version        print version and exit\n"
        "  --help           print this help and exit\n"
        "  --config PATH    use ethics.toml at PATH\n"
        "  --socket NAME    listen on wayland socket NAME\n",
        argv0);
}

bool take_value(int argc, char** argv, int& i, const char* opt, const char*& out) {
    if (i + 1 >= argc) {
        std::fprintf(stderr, "ethics: option %s requires an argument\n", opt);
        return false;
    }
    out = argv[++i];
    return true;
}

} // namespace

int main(int argc, char** argv) {
    std::string config_path;
    std::string socket_name;

    for (int i = 1; i < argc; ++i) {
        const char* arg = argv[i];
        if (std::strcmp(arg, "--version") == 0) {
            std::printf("ethics %s\n", wm::kVersion);
            return 0;
        }
        if (std::strcmp(arg, "--help") == 0) {
            print_usage(stdout, argv[0]);
            return 0;
        }
        if (std::strcmp(arg, "--config") == 0 || std::strcmp(arg, "--socket") == 0) {
            const char* value = nullptr;
            if (!take_value(argc, argv, i, arg, value)) {
                return 2;
            }
            if (value[0] == '\0') {
                std::fprintf(stderr, "ethics: option %s requires a non-empty value\n", arg);
                return 2;
            }
            if (std::strcmp(arg, "--config") == 0) {
                config_path = value;
            } else {
                socket_name = value;
            }
            continue;
        }
        std::fprintf(stderr, "ethics: unknown option '%s'\n", arg);
        print_usage(stderr, argv[0]);
        return 2;
    }

    wm::lifecycle_start();
    wm::log::init_from_env();
    const std::filesystem::path config_file = wm::config_file_path(config_path);
    wm::ConfigResult loaded = wm::load_config(config_file);
    if (!loaded.errors.empty()) {
        const std::string message = format_rejection(loaded.errors);
        LOG_W("config", "%s", message.c_str());
    }
    for (const wm::ConfigError& warning : loaded.warnings) {
        LOG_W("config", "unknown key at line %d: %s (%s)", warning.line,
              warning.key.c_str(), warning.message.c_str());
    }
    wm::config_swap(std::make_shared<const wm::Config>(std::move(loaded.config)));
    LOG_D("main", "config=%s socket=%s",
          config_path.empty() ? "<default>" : config_path.c_str(),
          socket_name.empty() ? "<default>" : socket_name.c_str());
    wm::lifecycle_config_loaded(config_file.string(), loaded.errors);

    wm::ServerOptions options;
    options.config_path = config_path;
    options.socket_name = socket_name;
    if (!wm::server_start(options)) {
        wm::lifecycle_fatal("failed to start server");
        return 1;
    }
    wm::lifecycle_renderer_ready("unknown", "unknown");
    wm::lifecycle_backend_ready();

    const int rc = wm::server_run();
    wm::server_shutdown();
    return rc;
}

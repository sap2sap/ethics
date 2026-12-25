#include "wm/util/log.hpp"

#include <cstdio>
#include <cstring>
#include <string>

namespace {

constexpr const char* kVersion = "0.1.0-dev";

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
            std::printf("ethics %s\n", kVersion);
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

    wm::log::init_from_env();
    LOG_D("main", "config=%s socket=%s",
          config_path.empty() ? "<default>" : config_path.c_str(),
          socket_name.empty() ? "<default>" : socket_name.c_str());
    return 0;
}

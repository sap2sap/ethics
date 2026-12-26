#include "wm/config/config.hpp"

#include <cstdlib>

namespace wm {

Config default_config() {
    return Config{};
}

std::filesystem::path config_dir() {
    try {
        const char* xdg = std::getenv("XDG_CONFIG_HOME");
        if (xdg != nullptr && xdg[0] != '\0') {
            return std::filesystem::path(xdg) / "ethics";
        }
        const char* home = std::getenv("HOME");
        if (home != nullptr && home[0] != '\0') {
            return std::filesystem::path(home) / ".config" / "ethics";
        }
        return std::filesystem::path(".") / ".config" / "ethics";
    } catch (...) {
        return std::filesystem::path(".config") / "ethics";
    }
}

std::filesystem::path config_file_path(const std::string& cli_override) {
    if (!cli_override.empty()) {
        return std::filesystem::path(cli_override);
    }
    return config_dir() / "ethics.toml";
}

std::filesystem::path animations_file_path(const std::string& cli_override) {
    return config_file_path(cli_override).parent_path() / "animations.toml";
}

} // namespace wm

#include "wm/config/config.hpp"

#include <cstdlib>
#include <map>
#include <string>

namespace wm {

namespace {

std::map<std::string, std::string> default_bindings() {
    return {
        {"SUPER+Return", "spawn foot"},
        {"SUPER+Q", "close"},
        {"SUPER+E", "exit"},
        {"SUPER+1", "workspace 1"},
        {"SUPER+2", "workspace 2"},
        {"SUPER+3", "workspace 3"},
        {"SUPER+4", "workspace 4"},
        {"SUPER+5", "workspace 5"},
        {"SUPER+6", "workspace 6"},
        {"SUPER+7", "workspace 7"},
        {"SUPER+8", "workspace 8"},
        {"SUPER+9", "workspace 9"},
        {"SUPER+0", "workspace 10"},
        {"SUPER+SHIFT+1", "move_to_workspace 1"},
        {"SUPER+SHIFT+2", "move_to_workspace 2"},
        {"SUPER+SHIFT+3", "move_to_workspace 3"},
        {"SUPER+SHIFT+4", "move_to_workspace 4"},
        {"SUPER+SHIFT+5", "move_to_workspace 5"},
        {"SUPER+SHIFT+6", "move_to_workspace 6"},
        {"SUPER+SHIFT+7", "move_to_workspace 7"},
        {"SUPER+SHIFT+8", "move_to_workspace 8"},
        {"SUPER+SHIFT+9", "move_to_workspace 9"},
        {"SUPER+SHIFT+0", "move_to_workspace 10"},
        {"SUPER+H", "focus l"},
        {"SUPER+J", "focus d"},
        {"SUPER+K", "focus u"},
        {"SUPER+L", "focus r"},
        {"SUPER+SHIFT+H", "swap l"},
        {"SUPER+SHIFT+J", "swap d"},
        {"SUPER+SHIFT+K", "swap u"},
        {"SUPER+SHIFT+L", "swap r"},
        {"SUPER+ALT+H", "move -10 0"},
        {"SUPER+ALT+J", "move 0 10"},
        {"SUPER+ALT+K", "move 0 -10"},
        {"SUPER+ALT+L", "move 10 0"},
        {"SUPER+CTRL+H", "resize -10 0"},
        {"SUPER+CTRL+J", "resize 0 10"},
        {"SUPER+CTRL+K", "resize 0 -10"},
        {"SUPER+CTRL+L", "resize 10 0"},
        {"SUPER+S", "swap_split"},
        {"SUPER+B", "toggle_layout dwindle canvas"},
        {"SUPER+F", "maximize"},
        {"SUPER+V", "toggle_floating"},
        {"SUPER+Minus", "zoom out"},
        {"SUPER+Equal", "zoom in"},
        {"SUPER+CTRL+0", "zoom reset"},
    };
}

} // namespace

Config default_config() {
    Config cfg;
    cfg.bindings = default_bindings();
    return cfg;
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

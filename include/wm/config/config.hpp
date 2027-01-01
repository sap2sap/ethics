#pragma once

#include <filesystem>
#include <map>
#include <string>

namespace wm {

struct ConfigError {
    int line = 0;
    int column = 0;
    std::string key;
    std::string message;
};

struct LayoutConfig {
    std::string default_layout = "dwindle";
};

struct CameraConfig {
    double zoom_min = 0.25;
    double zoom_max = 2.00;
    double zoom_step = 0.20;
    std::string zoom_anchor = "cursor";
};

struct AnimationConfig {
    bool enabled = true;
    int duration_ms = 220;
};

struct RenderConfig {
    bool rounding = true;
    bool shadows = true;
    bool gradient_border = true;
    bool blur = false;
};

struct IpcConfig {
    bool enabled = true;
};

struct InputConfig {
    std::string xkb_layout = "us";
    std::string xkb_options = "";
    int repeat_rate = 25;
    int repeat_delay = 600;
    std::string follow_mouse = "normal";
    double sensitivity = 1.0;
};

struct Config {
    LayoutConfig layout;
    CameraConfig camera;
    AnimationConfig animation;
    RenderConfig render;
    IpcConfig ipc;
    InputConfig input;
    std::map<std::string, std::string> bindings;
};

Config default_config();

std::filesystem::path config_dir();
std::filesystem::path config_file_path(const std::string& cli_override = {});
std::filesystem::path animations_file_path(const std::string& cli_override = {});

inline constexpr char kDefaultConfigToml[] = R"toml([layout]
default = "dwindle"

[camera]
zoom_min = 0.25
zoom_max = 2.00
zoom_step = 0.20
zoom_anchor = "cursor"

[animation]
enabled = true
duration_ms = 220

[render]
rounding = true
shadows = true
gradient_border = true
blur = false

[input]
xkb_layout = "us"
xkb_options = ""
repeat_rate = 25
repeat_delay = 600
follow_mouse = "normal"
sensitivity = 1.0

[bindings]
"SUPER+Return" = "spawn foot"
"SUPER+Q" = "close"
"SUPER+E" = "exit"
"SUPER+1" = "workspace 1"
"SUPER+2" = "workspace 2"
"SUPER+3" = "workspace 3"
"SUPER+4" = "workspace 4"
"SUPER+5" = "workspace 5"
"SUPER+6" = "workspace 6"
"SUPER+7" = "workspace 7"
"SUPER+8" = "workspace 8"
"SUPER+9" = "workspace 9"
"SUPER+0" = "workspace 10"
"SUPER+SHIFT+1" = "move_to_workspace 1"
"SUPER+SHIFT+2" = "move_to_workspace 2"
"SUPER+SHIFT+3" = "move_to_workspace 3"
"SUPER+SHIFT+4" = "move_to_workspace 4"
"SUPER+SHIFT+5" = "move_to_workspace 5"
"SUPER+SHIFT+6" = "move_to_workspace 6"
"SUPER+SHIFT+7" = "move_to_workspace 7"
"SUPER+SHIFT+8" = "move_to_workspace 8"
"SUPER+SHIFT+9" = "move_to_workspace 9"
"SUPER+SHIFT+0" = "move_to_workspace 10"
"SUPER+H" = "focus l"
"SUPER+J" = "focus d"
"SUPER+K" = "focus u"
"SUPER+L" = "focus r"
"SUPER+SHIFT+H" = "swap l"
"SUPER+SHIFT+J" = "swap d"
"SUPER+SHIFT+K" = "swap u"
"SUPER+SHIFT+L" = "swap r"
"SUPER+ALT+H" = "move -10 0"
"SUPER+ALT+J" = "move 0 10"
"SUPER+ALT+K" = "move 0 -10"
"SUPER+ALT+L" = "move 10 0"
"SUPER+CTRL+H" = "resize -10 0"
"SUPER+CTRL+J" = "resize 0 10"
"SUPER+CTRL+K" = "resize 0 -10"
"SUPER+CTRL+L" = "resize 10 0"
"SUPER+S" = "swap_split"
"SUPER+B" = "toggle_layout dwindle canvas"
"SUPER+F" = "maximize"
"SUPER+V" = "toggle_floating"
"SUPER+Minus" = "zoom out"
"SUPER+Equal" = "zoom in"
"SUPER+CTRL+0" = "zoom reset"

[ipc]
enabled = true
)toml";

} // namespace wm

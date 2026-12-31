#pragma once

#include <filesystem>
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

struct Config {
    LayoutConfig layout;
    CameraConfig camera;
    AnimationConfig animation;
    RenderConfig render;
    IpcConfig ipc;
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

[ipc]
enabled = true
)toml";

} // namespace wm

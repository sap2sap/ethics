#pragma once

#include <string>

namespace wm {

struct LayoutConfig {
    std::string default_layout = "bsp";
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

inline constexpr char kDefaultConfigToml[] = R"toml([layout]
default = "bsp"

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

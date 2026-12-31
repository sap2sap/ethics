#pragma once

namespace wm {

enum class Feature {
    LayoutDwindle,
    LayoutCanvas,
    LayoutMonocle,
    Animations,
    Rounding,
    GradientBorder,
    Shadows,
    Blur,
    Ipc,
    Xwayland,
};

bool module_available(Feature feature);

} // namespace wm

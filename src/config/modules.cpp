#include "wm/config/modules.hpp"

namespace wm {

bool module_available(Feature feature) {
    switch (feature) {
    case Feature::LayoutDwindle:
#if MOD_LAYOUT_DWINDLE
        return true;
#else
        return false;
#endif
    case Feature::LayoutCanvas:
#if MOD_LAYOUT_CANVAS
        return true;
#else
        return false;
#endif
    case Feature::LayoutMonocle:
#if MOD_LAYOUT_MONOCLE
        return true;
#else
        return false;
#endif
    case Feature::Animations:
#if MOD_ANIMATIONS
        return true;
#else
        return false;
#endif
    case Feature::Rounding:
#if MOD_ROUNDING
        return true;
#else
        return false;
#endif
    case Feature::GradientBorder:
#if MOD_GRADIENT_BORDER
        return true;
#else
        return false;
#endif
    case Feature::Shadows:
#if MOD_SHADOWS
        return true;
#else
        return false;
#endif
    case Feature::Blur:
#if MOD_BLUR
        return true;
#else
        return false;
#endif
    case Feature::Ipc:
#if MOD_IPC
        return true;
#else
        return false;
#endif
    case Feature::Xwayland:
#if MOD_XWAYLAND
        return true;
#else
        return false;
#endif
    }
    return false;
}

} // namespace wm

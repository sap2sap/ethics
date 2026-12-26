#include "wm/util/ansi.hpp"

#include <cstdlib>
#include <unistd.h>

namespace wm {

bool ansi_color_enabled() {
    if (std::getenv("NO_COLOR") != nullptr) {
        return false;
    }
    return ::isatty(STDERR_FILENO) == 1;
}

std::string ansi_warn(std::string_view text) {
    if (!ansi_color_enabled()) {
        return std::string(text);
    }
    std::string out;
    out.reserve(text.size() + 9);
    out += "\x1b[33m";
    out.append(text.data(), text.size());
    out += "\x1b[0m";
    return out;
}

} // namespace wm

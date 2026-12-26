#include "wm/util/xdg_runtime.hpp"

#include <cstdlib>
#include <string>
#include <string_view>
#include <unistd.h>

namespace wm {

bool xdg_runtime_dir_standard() {
    const char* raw = std::getenv("XDG_RUNTIME_DIR");
    if (raw == nullptr) {
        return false;
    }
    const std::string_view dir(raw);
    if (dir.empty()) {
        return false;
    }
    const std::string expected = "/run/user/" + std::to_string(static_cast<unsigned long>(getuid()));
    return dir == expected;
}

} // namespace wm

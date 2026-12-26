#pragma once

#include <filesystem>

#include "wm/config/config.hpp"
#include "wm/config/load.hpp"

namespace wm {

struct ReloadResult {
    bool applied = false;
    ConfigResult loaded;
};

ReloadResult reload_config(const std::filesystem::path& path);

} // namespace wm

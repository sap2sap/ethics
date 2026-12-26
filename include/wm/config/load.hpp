#pragma once

#include <filesystem>
#include <string_view>
#include <vector>

#include "wm/config/config.hpp"

namespace wm {

struct ConfigResult {
    Config config;
    std::vector<ConfigError> errors;
    std::vector<ConfigError> warnings;
    bool used_defaults = false;
};

ConfigResult load_config(const std::filesystem::path& path);
ConfigResult parse_config(std::string_view text);

} // namespace wm

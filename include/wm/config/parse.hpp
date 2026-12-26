#pragma once

#include <string_view>
#include <vector>

#include <toml++/toml.hpp>

#include "wm/config/config.hpp"

namespace wm {

struct ParseResult {
    bool ok = false;
    toml::table table;
    std::vector<ConfigError> errors;
};

ParseResult parse_config_text(std::string_view text);

} // namespace wm

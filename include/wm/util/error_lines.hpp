#pragma once

#include "wm/config/config.hpp"

#include <string>
#include <vector>

namespace wm {

std::string format_error_lines(const std::vector<ConfigError>& errors);

} // namespace wm

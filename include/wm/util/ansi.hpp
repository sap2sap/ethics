#pragma once

#include <string>
#include <string_view>

namespace wm {

bool ansi_color_enabled();
std::string ansi_warn(std::string_view text);

} // namespace wm

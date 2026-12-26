#pragma once

#include <string>
#include <string_view>

namespace wm {

std::string parse_pretty_name(std::string_view os_release_contents);
std::string os_pretty_name();

} // namespace wm

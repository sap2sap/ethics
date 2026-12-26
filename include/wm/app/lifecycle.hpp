#pragma once

#include "wm/config/config.hpp"

#include <string>
#include <string_view>
#include <vector>

namespace wm {

void lifecycle_start();
void lifecycle_config_loaded(const std::string& config_path, const std::vector<ConfigError>& errors);
void lifecycle_head(const std::string& config_path, const std::vector<ConfigError>& errors);
void lifecycle_renderer_ready(std::string_view renderer, std::string_view gl_version);
void lifecycle_backend_ready();
void lifecycle_fatal(std::string_view reason);

} // namespace wm

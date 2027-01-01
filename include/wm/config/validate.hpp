#pragma once

#include <vector>

#include <toml++/toml.hpp>

#include "wm/config/config.hpp"

namespace wm {

void validate_layout(const toml::table& root, Config& out, std::vector<ConfigError>& errors);
void validate_camera(const toml::table& root, Config& out, std::vector<ConfigError>& errors);
void validate_animation(const toml::table& root, Config& out, std::vector<ConfigError>& errors);
void validate_render(const toml::table& root, Config& out, std::vector<ConfigError>& errors);
void validate_ipc(const toml::table& root, Config& out, std::vector<ConfigError>& errors);
void validate_input(const toml::table& root, Config& out, std::vector<ConfigError>& errors);
void validate_bindings(const toml::table& root, Config& out, std::vector<ConfigError>& errors);
void validate_modules(const toml::table& root, const Config& cfg,
                      std::vector<ConfigError>& errors);

void collect_unknown_keys(const toml::table& root, std::vector<ConfigError>& warnings);

} // namespace wm

#include "wm/app/lifecycle.hpp"

#include "wm/app/banner.hpp"

namespace wm {

void lifecycle_start() {
    print_banner_start();
}

void lifecycle_config_loaded(const std::string& config_path, const std::vector<ConfigError>& errors) {
    print_banner_errors(config_path, errors);
}

void lifecycle_head(const std::string& config_path, const std::vector<ConfigError>& errors) {
    print_banner_head(config_path, errors);
}

void lifecycle_renderer_ready(std::string_view renderer, std::string_view gl_version) {
    banner_set_gl(renderer, gl_version);
    print_banner_info();
}

void lifecycle_backend_ready() {
    print_banner_tail();
}

void lifecycle_fatal(std::string_view reason) {
    print_banner_fatal(reason);
}

} // namespace wm

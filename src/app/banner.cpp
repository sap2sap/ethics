#include "wm/app/banner.hpp"

#include "wm/util/ansi.hpp"
#include "wm/util/error_lines.hpp"

#include <cstdio>

namespace wm {

void print_banner_head(const std::string& config_path, const std::vector<ConfigError>& errors) {
    std::fputs("ethics starting...\n", stdout);
    std::fputs("--\n", stdout);
    if (!errors.empty()) {
        const std::string warn = ansi_warn("!! WARN !!");
        std::fputs(warn.c_str(), stdout);
        std::fputc('\n', stdout);
        const std::string lines = format_error_lines(errors);
        std::fprintf(stdout, "check the %s, it have an errors into lines: %s\n",
                     config_path.c_str(), lines.c_str());
    }
    std::fflush(stdout);
}

} // namespace wm

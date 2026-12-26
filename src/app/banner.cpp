#include "wm/app/banner.hpp"

#include "wm/util/ansi.hpp"
#include "wm/util/error_lines.hpp"

#include <cstdio>

namespace wm {

namespace {

BannerInfo& banner_state() {
    static BannerInfo info;
    return info;
}

} // namespace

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

void print_banner_info() {
    const BannerInfo& info = banner_state();
    std::fputs("---\n", stdout);
    std::fprintf(stdout, "issues : %s\n", info.issues_url.c_str());
    std::fprintf(stdout, "bug report : %s\n", info.bug_report_url.c_str());
    std::fprintf(stdout, "repo : %s\n", info.repo_url.c_str());
    std::fprintf(stdout, "gpu : %s\n", info.gpu.c_str());
    std::fprintf(stdout, "gles + opengl : %s\n", info.gl_version.c_str());
    std::fprintf(stdout, "wc : %s\n", info.version.c_str());
    std::fprintf(stdout, "os : %s\n", info.os.c_str());
    std::fprintf(stdout, "pid : %ld\n", info.pid);
    std::fputs("--\n", stdout);
    std::fflush(stdout);
}

} // namespace wm

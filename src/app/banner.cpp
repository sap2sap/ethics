#include "wm/app/banner.hpp"

#include "wm/util/ansi.hpp"
#include "wm/util/error_lines.hpp"
#include "wm/util/log.hpp"
#include "wm/util/xdg_runtime.hpp"

#include <cstdio>

namespace wm {

namespace {

BannerInfo& banner_state() {
    static BannerInfo info;
    return info;
}

} // namespace

void banner_set_gl(std::string_view renderer, std::string_view version) {
    BannerInfo& info = banner_state();
    info.gpu = renderer.empty() ? std::string("unknown") : std::string(renderer);
    info.gl_version = version.empty() ? std::string("unknown") : std::string(version);
}

void print_banner_start() {
    std::fputs("ethics starting...\n", stdout);
    std::fflush(stdout);
}

void print_banner_errors(const std::string& config_path, const std::vector<ConfigError>& errors) {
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

void print_banner_head(const std::string& config_path, const std::vector<ConfigError>& errors) {
    print_banner_start();
    print_banner_errors(config_path, errors);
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

void print_banner_tail() {
    if (!xdg_runtime_dir_standard()) {
        std::fputs("xdg_runtime_dir looks non-standart, proceeding anyways..\n", stdout);
    }
    std::fputs("debug stuff ::\n", stdout);
    for (const std::string& line : log::ring_snapshot()) {
        std::fputs(line.c_str(), stdout);
        std::fputc('\n', stdout);
    }
    std::fputs("No fatal errors, here we go ;P\n", stdout);
    std::fflush(stdout);
}

void print_banner_fatal(std::string_view reason) {
    std::fwrite(reason.data(), 1, reason.size(), stdout);
    if (reason.empty() || reason.back() != '\n') {
        std::fputc('\n', stdout);
    }
    std::fflush(stdout);
}

} // namespace wm

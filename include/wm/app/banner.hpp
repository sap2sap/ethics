#pragma once

#include "version.hpp"
#include "wm/config/config.hpp"
#include "wm/util/os_release.hpp"

#include <string>
#include <string_view>
#include <unistd.h>
#include <vector>

namespace wm {

struct BannerInfo {
    std::string gpu = "unknown";
    std::string gl_version = "unknown";
    std::string version = kVersion;
    std::string os = os_pretty_name();
    long pid = static_cast<long>(::getpid());
    std::string issues_url = kIssuesUrl;
    std::string bug_report_url = kBugReportUrl;
    std::string repo_url = kRepoUrl;
};

void banner_set_gl(std::string_view renderer, std::string_view version);
void print_banner_start();
void print_banner_errors(const std::string& config_path, const std::vector<ConfigError>& errors);
void print_banner_head(const std::string& config_path, const std::vector<ConfigError>& errors);
void print_banner_info();
void print_banner_tail();
void print_banner_fatal(std::string_view reason);

} // namespace wm

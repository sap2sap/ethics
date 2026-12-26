#pragma once

#include "version.hpp"
#include "wm/util/os_release.hpp"

#include <string>
#include <unistd.h>

namespace wm {

struct BannerInfo {
    std::string gpu;
    std::string gl_version;
    std::string version = kVersion;
    std::string os = os_pretty_name();
    long pid = static_cast<long>(::getpid());
    std::string issues_url = kIssuesUrl;
    std::string bug_report_url = kBugReportUrl;
    std::string repo_url = kRepoUrl;
};

} // namespace wm

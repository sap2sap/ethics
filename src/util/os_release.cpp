#include "wm/util/os_release.hpp"

#include <fstream>
#include <sstream>

namespace wm {

namespace {

bool is_space(char c) {
    return c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '\v' || c == '\f';
}

std::string_view trim(std::string_view text) {
    std::size_t begin = 0;
    std::size_t end = text.size();
    while (begin < end && is_space(text[begin])) {
        ++begin;
    }
    while (end > begin && is_space(text[end - 1])) {
        --end;
    }
    return text.substr(begin, end - begin);
}

std::string_view unquote(std::string_view value) {
    if (value.size() >= 2) {
        const char first = value.front();
        if ((first == '"' || first == '\'') && value.back() == first) {
            value = value.substr(1, value.size() - 2);
        }
    }
    return value;
}

constexpr const char* kUnknown = "unknown";

} // namespace

std::string parse_pretty_name(std::string_view os_release_contents) {
    std::size_t pos = 0;
    while (pos <= os_release_contents.size()) {
        std::size_t line_end = os_release_contents.find('\n', pos);
        if (line_end == std::string_view::npos) {
            line_end = os_release_contents.size();
        }
        const std::string_view line = trim(os_release_contents.substr(pos, line_end - pos));
        pos = line_end + 1;

        if (line.empty() || line.front() == '#') {
            continue;
        }
        const std::size_t eq = line.find('=');
        if (eq == std::string_view::npos) {
            continue;
        }
        if (trim(line.substr(0, eq)) != "PRETTY_NAME") {
            continue;
        }
        const std::string_view value = unquote(trim(line.substr(eq + 1)));
        if (!value.empty()) {
            return std::string(value);
        }
    }
    return kUnknown;
}

std::string os_pretty_name() {
    std::ifstream in("/etc/os-release", std::ios::in | std::ios::binary);
    if (!in) {
        return kUnknown;
    }
    std::ostringstream buffer;
    buffer << in.rdbuf();
    if (in.bad()) {
        return kUnknown;
    }
    return parse_pretty_name(buffer.str());
}

} // namespace wm

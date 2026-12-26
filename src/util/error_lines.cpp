#include "wm/util/error_lines.hpp"

#include <unordered_set>

namespace wm {

std::string format_error_lines(const std::vector<ConfigError>& errors) {
    std::unordered_set<int> seen;
    std::string out;
    for (const ConfigError& error : errors) {
        if (!seen.insert(error.line).second) {
            continue;
        }
        if (!out.empty()) {
            out += "; ";
        }
        out += std::to_string(error.line);
    }
    return out;
}

} // namespace wm

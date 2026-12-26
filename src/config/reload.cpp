#include "wm/config/reload.hpp"

#include "wm/config/active.hpp"
#include "wm/util/log.hpp"

#include <exception>
#include <memory>
#include <string>
#include <unordered_set>
#include <utility>
#include <vector>

namespace wm {

namespace {

std::string format_rejection(const std::vector<ConfigError>& errors) {
    std::vector<std::string> parts;
    std::unordered_set<std::string> seen;
    bool has_lines = false;

    for (const ConfigError& error : errors) {
        std::string token;
        if (error.line > 0) {
            token = std::to_string(error.line);
            has_lines = true;
        } else {
            token = !error.message.empty() ? error.message : error.key;
            if (token.empty()) {
                token = "unknown error";
            }
        }
        if (seen.insert(token).second) {
            parts.push_back(std::move(token));
        }
    }

    std::string joined;
    for (std::size_t i = 0; i < parts.size(); ++i) {
        if (i > 0) {
            joined += "; ";
        }
        joined += parts[i];
    }

    if (has_lines) {
        return "config reload rejected at lines: " + joined;
    }
    return "config reload rejected: " + joined;
}

} // namespace

ReloadResult reload_config(const std::filesystem::path& path) {
    ReloadResult result;
    try {
        result.loaded = load_config(path);

        if (!result.loaded.errors.empty()) {
            const std::string message = format_rejection(result.loaded.errors);
            LOG_W("config", "%s", message.c_str());
            result.applied = false;
            return result;
        }

        auto next = std::make_shared<const Config>(result.loaded.config);
        config_swap(std::move(next));

        const std::string path_text = path.string();
        LOG_I("config", "config reloaded from %s", path_text.c_str());
        for (const ConfigError& warning : result.loaded.warnings) {
            LOG_W("config", "unknown key at line %d: %s (%s)", warning.line,
                  warning.key.c_str(), warning.message.c_str());
        }
        result.applied = true;
    } catch (const std::exception& err) {
        LOG_W("config", "config reload rejected: %s", err.what());
        result.applied = false;
    } catch (...) {
        LOG_W("config", "config reload rejected: unknown error");
        result.applied = false;
    }
    return result;
}

} // namespace wm

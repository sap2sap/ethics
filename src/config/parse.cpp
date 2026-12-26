#include "wm/config/parse.hpp"

#include <exception>
#include <string>

namespace wm {

ParseResult parse_config_text(std::string_view text) {
    ParseResult result;

    try {
        result.table = toml::parse(text);
        result.ok = true;
    } catch (const toml::parse_error& err) {
        ConfigError error;
        const toml::source_position pos = err.source().begin;
        error.line = static_cast<int>(pos.line);
        error.column = static_cast<int>(pos.column);
        error.message = std::string(err.description());
        if (error.message.empty()) {
            error.message = "toml parse error";
        }
        result.errors.push_back(std::move(error));
        result.table.clear();
        result.ok = false;
    } catch (const std::exception& err) {
        ConfigError error;
        error.line = 1;
        error.column = 1;
        error.message = err.what();
        if (error.message.empty()) {
            error.message = "toml parse error";
        }
        result.errors.push_back(std::move(error));
        result.table.clear();
        result.ok = false;
    } catch (...) {
        ConfigError error;
        error.line = 1;
        error.column = 1;
        error.message = "unknown toml parse error";
        result.errors.push_back(std::move(error));
        result.table.clear();
        result.ok = false;
    }

    return result;
}

} // namespace wm

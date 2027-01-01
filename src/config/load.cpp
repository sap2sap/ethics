#include "wm/config/load.hpp"

#include "wm/config/file_read.hpp"
#include "wm/config/parse.hpp"
#include "wm/config/validate.hpp"

#include <exception>
#include <string>
#include <utility>

namespace wm {

ConfigResult parse_config(std::string_view text) {
    ConfigResult result;
    result.config = default_config();

    try {
        ParseResult parsed = parse_config_text(text);
        if (!parsed.ok) {
            result.errors = std::move(parsed.errors);
            result.config = default_config();
            result.used_defaults = true;
            return result;
        }

        Config candidate = default_config();
        validate_layout(parsed.table, candidate, result.errors);
        validate_camera(parsed.table, candidate, result.errors);
        validate_animation(parsed.table, candidate, result.errors);
        validate_render(parsed.table, candidate, result.errors);
        validate_input(parsed.table, candidate, result.errors);
        validate_bindings(parsed.table, candidate, result.errors);
        validate_ipc(parsed.table, candidate, result.errors);
        validate_modules(parsed.table, candidate, result.errors);
        collect_unknown_keys(parsed.table, result.warnings);

        if (!result.errors.empty()) {
            result.config = default_config();
            result.used_defaults = true;
        } else {
            result.config = candidate;
            result.used_defaults = false;
        }
    } catch (const std::exception& err) {
        ConfigError error;
        error.key = "file";
        error.message = err.what();
        if (error.message.empty()) {
            error.message = "failed to load config";
        }
        result.errors = {std::move(error)};
        result.warnings.clear();
        result.config = default_config();
        result.used_defaults = true;
    } catch (...) {
        ConfigError error;
        error.key = "file";
        error.message = "failed to load config";
        result.errors = {std::move(error)};
        result.warnings.clear();
        result.config = default_config();
        result.used_defaults = true;
    }

    return result;
}

ConfigResult load_config(const std::filesystem::path& path) {
    try {
        const FileReadResult read = read_file(path);
        if (!read.ok) {
            ConfigResult result;
            result.config = default_config();
            result.used_defaults = true;
            ConfigError error;
            error.line = 0;
            error.column = 0;
            error.key = "file";
            error.message = path.string() + ": " + read.error.message + " (errno " +
                            std::to_string(read.error.err_no) + ")";
            result.errors.push_back(std::move(error));
            return result;
        }
        return parse_config(read.contents);
    } catch (const std::exception& err) {
        ConfigResult result;
        result.config = default_config();
        result.used_defaults = true;
        ConfigError error;
        error.key = "file";
        error.message = path.string() + ": " + err.what();
        result.errors.push_back(std::move(error));
        return result;
    } catch (...) {
        ConfigResult result;
        result.config = default_config();
        result.used_defaults = true;
        ConfigError error;
        error.key = "file";
        error.message = path.string() + ": failed to load config";
        result.errors.push_back(std::move(error));
        return result;
    }
}

} // namespace wm

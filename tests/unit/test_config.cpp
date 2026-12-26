#include "wm/config/active.hpp"
#include "wm/config/config.hpp"
#include "wm/config/load.hpp"
#include "wm/config/modules.hpp"
#include "wm/config/reload.hpp"

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <optional>
#include <string>
#include <unistd.h>

namespace {

int g_failures = 0;

void check(bool condition, const char* expr, int line, const std::string& detail = {}) {
    if (condition) {
        return;
    }
    ++g_failures;
    std::cerr << "FAIL line " << line << ": " << expr;
    if (!detail.empty()) {
        std::cerr << " (" << detail << ")";
    }
    std::cerr << '\n';
}

#define CHECK(cond) check((cond), #cond, __LINE__)
#define CHECK_MSG(cond, msg) check((cond), #cond, __LINE__, (msg))

struct TempDir {
    std::filesystem::path path;

    TempDir() {
        const std::filesystem::path base = std::filesystem::temp_directory_path();
        const std::string name =
            "ethics-config-test-" + std::to_string(static_cast<long long>(::getpid()));
        path = base / name;
        std::error_code ec;
        std::filesystem::remove_all(path, ec);
        std::filesystem::create_directories(path, ec);
    }

    ~TempDir() {
        std::error_code ec;
        std::filesystem::remove_all(path, ec);
    }
};

bool write_text(const std::filesystem::path& path, const std::string& text) {
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    if (!out) {
        return false;
    }
    out << text;
    out.flush();
    return static_cast<bool>(out);
}

bool configs_equal(const wm::Config& a, const wm::Config& b) {
    return a.layout.default_layout == b.layout.default_layout &&
           a.camera.zoom_min == b.camera.zoom_min &&
           a.camera.zoom_max == b.camera.zoom_max &&
           a.camera.zoom_step == b.camera.zoom_step &&
           a.camera.zoom_anchor == b.camera.zoom_anchor &&
           a.animation.enabled == b.animation.enabled &&
           a.animation.duration_ms == b.animation.duration_ms &&
           a.render.rounding == b.render.rounding &&
           a.render.shadows == b.render.shadows &&
           a.render.gradient_border == b.render.gradient_border &&
           a.render.blur == b.render.blur && a.ipc.enabled == b.ipc.enabled;
}

const wm::ConfigError* find_error(const std::vector<wm::ConfigError>& list,
                                  const std::string& key) {
    for (const wm::ConfigError& error : list) {
        if (error.key == key) {
            return &error;
        }
    }
    return nullptr;
}

void test_valid_file(const std::filesystem::path& dir) {
    const std::filesystem::path path = dir / "valid.toml";
    const std::string text = R"toml([layout]
default = "canvas"

[camera]
zoom_min = 0.5
zoom_max = 3.0
zoom_step = 0.1
zoom_anchor = "center"

[animation]
enabled = true
duration_ms = 400

[render]
rounding = false
shadows = true
gradient_border = true
blur = false

[ipc]
enabled = false
)toml";
    CHECK_MSG(write_text(path, text), "failed to write valid.toml");

    const wm::ConfigResult result = wm::load_config(path);
    CHECK(result.errors.empty());
    CHECK(result.warnings.empty());
    CHECK(!result.used_defaults);
    CHECK(result.config.layout.default_layout == "canvas");
    CHECK(result.config.camera.zoom_min == 0.5);
    CHECK(result.config.camera.zoom_max == 3.0);
    CHECK(result.config.camera.zoom_step == 0.1);
    CHECK(result.config.camera.zoom_anchor == "center");
    CHECK(result.config.animation.enabled == true);
    CHECK(result.config.animation.duration_ms == 400);
    CHECK(result.config.render.rounding == false);
    CHECK(result.config.render.shadows == true);
    CHECK(result.config.render.gradient_border == true);
    CHECK(result.config.render.blur == false);
    CHECK(result.config.ipc.enabled == false);
}

void test_syntax_error(const std::filesystem::path& dir) {
    const std::filesystem::path path = dir / "syntax.toml";
    const std::string text = "[camera]\nzoom_min = = 0.5\n";
    CHECK_MSG(write_text(path, text), "failed to write syntax.toml");

    const wm::ConfigResult result = wm::load_config(path);
    CHECK(!result.errors.empty());
    CHECK(result.used_defaults);
    if (!result.errors.empty()) {
        const wm::ConfigError& error = result.errors.front();
        CHECK(error.line >= 1);
        CHECK(error.column >= 1);
        CHECK(!error.message.empty());
    }
}

void test_type_error(const std::filesystem::path& dir) {
    const std::filesystem::path path = dir / "type.toml";
    const std::string text = "[camera]\nzoom_min = \"fast\"\n";
    CHECK_MSG(write_text(path, text), "failed to write type.toml");

    const wm::ConfigResult result = wm::load_config(path);
    CHECK(result.used_defaults);
    const wm::ConfigError* error = find_error(result.errors, "camera.zoom_min");
    CHECK(error != nullptr);
    if (error != nullptr) {
        CHECK(error->line == 2);
        CHECK(!error->message.empty());
    }
}

void test_range_error(const std::filesystem::path& dir) {
    const std::filesystem::path path = dir / "range.toml";
    const std::string text = R"toml([camera]
zoom_min = 3.0
zoom_max = 1.0

[animation]
duration_ms = 6000
)toml";
    CHECK_MSG(write_text(path, text), "failed to write range.toml");

    const wm::ConfigResult result = wm::load_config(path);
    CHECK(result.used_defaults);
    const wm::ConfigError* zoom_error = find_error(result.errors, "camera.zoom_max");
    CHECK(zoom_error != nullptr);
    if (zoom_error != nullptr) {
        CHECK(zoom_error->line == 3);
    }
    const wm::ConfigError* duration_error = find_error(result.errors, "animation.duration_ms");
    CHECK(duration_error != nullptr);
    if (duration_error != nullptr) {
        CHECK(duration_error->line == 6);
    }
}

void test_disabled_module(const std::filesystem::path& dir) {
    const bool blur_available = wm::module_available(wm::Feature::Blur);
    const std::filesystem::path path = dir / "blur.toml";
    const std::string text = "[render]\nblur = true\n";
    CHECK_MSG(write_text(path, text), "failed to write blur.toml");

    const wm::ConfigResult result = wm::load_config(path);
    if (!blur_available) {
        CHECK(result.used_defaults);
        const wm::ConfigError* error = find_error(result.errors, "render.blur");
        CHECK(error != nullptr);
        if (error != nullptr) {
            CHECK(error->line == 2);
            CHECK(!error->message.empty());
        }
    } else {
        CHECK(result.errors.empty());
        CHECK(!result.used_defaults);
        CHECK(result.config.render.blur == true);
    }
}

void test_unknown_key(const std::filesystem::path& dir) {
    const std::filesystem::path path = dir / "unknown.toml";
    const std::string text = R"toml([layout]
default = "bsp"
mystery = 1
)toml";
    CHECK_MSG(write_text(path, text), "failed to write unknown.toml");

    const wm::ConfigResult result = wm::load_config(path);
    CHECK(result.errors.empty());
    CHECK(!result.used_defaults);
    CHECK(result.config.layout.default_layout == "bsp");
    const wm::ConfigError* warning = find_error(result.warnings, "layout.mystery");
    CHECK(warning != nullptr);
    if (warning != nullptr) {
        CHECK(warning->line == 3);
        CHECK(!warning->message.empty());
    }
}

void test_reload_keeps_old(const std::filesystem::path& dir) {
    const std::filesystem::path path = dir / "reload.toml";
    const std::string valid = R"toml([layout]
default = "monocle"

[camera]
zoom_min = 0.5

[animation]
duration_ms = 400

[render]
rounding = false

[ipc]
enabled = false
)toml";
    CHECK_MSG(write_text(path, valid), "failed to write reload.toml");

    const wm::ReloadResult first = wm::reload_config(path);
    CHECK(first.applied);
    CHECK(first.loaded.errors.empty());
    const std::shared_ptr<const wm::Config> active = wm::config_active();
    CHECK(active != nullptr);
    if (active != nullptr) {
        CHECK(active->layout.default_layout == "monocle");
        CHECK(active->camera.zoom_min == 0.5);
        CHECK(active->animation.duration_ms == 400);
        CHECK(active->render.rounding == false);
        CHECK(active->ipc.enabled == false);
    }

    const std::filesystem::path reload_path = path;
    const std::string broken = "[camera]\nzoom_min = \"oops\"\n";
    CHECK_MSG(write_text(reload_path, broken), "failed to overwrite reload.toml");
    const wm::ReloadResult second = wm::reload_config(reload_path);
    CHECK(!second.applied);
    CHECK(!second.loaded.errors.empty());
    CHECK(second.loaded.used_defaults);
    const std::shared_ptr<const wm::Config> after_broken = wm::config_active();
    CHECK(after_broken != nullptr);
    if (after_broken != nullptr) {
        CHECK(after_broken->layout.default_layout == "monocle");
        CHECK(after_broken->camera.zoom_min == 0.5);
        CHECK(after_broken->animation.duration_ms == 400);
        CHECK(after_broken->render.rounding == false);
        CHECK(after_broken->ipc.enabled == false);
    }

    std::error_code ec;
    std::filesystem::remove(reload_path, ec);
    CHECK(!ec);
    const wm::ReloadResult third = wm::reload_config(reload_path);
    CHECK(!third.applied);
    CHECK(!third.loaded.errors.empty());
    const std::shared_ptr<const wm::Config> after_missing = wm::config_active();
    CHECK(after_missing != nullptr);
    if (after_missing != nullptr) {
        CHECK(after_missing->layout.default_layout == "monocle");
        CHECK(after_missing->camera.zoom_min == 0.5);
        CHECK(after_missing->animation.duration_ms == 400);
        CHECK(after_missing->render.rounding == false);
        CHECK(after_missing->ipc.enabled == false);
    }
}

void test_embedded_defaults() {
    const wm::ConfigResult result = wm::parse_config(wm::kDefaultConfigToml);
    CHECK(result.errors.empty());
    CHECK(result.warnings.empty());
    CHECK(!result.used_defaults);
    CHECK(configs_equal(result.config, wm::default_config()));
}

void test_paths(const std::filesystem::path& dir) {
    const std::optional<std::string> old_xdg = []() -> std::optional<std::string> {
        const char* v = std::getenv("XDG_CONFIG_HOME");
        return v != nullptr ? std::optional<std::string>(v) : std::nullopt;
    }();
    const std::optional<std::string> old_home = []() -> std::optional<std::string> {
        const char* v = std::getenv("HOME");
        return v != nullptr ? std::optional<std::string>(v) : std::nullopt;
    }();

    const std::string xdg = (dir / "xdg").string();
    ::setenv("XDG_CONFIG_HOME", xdg.c_str(), 1);
    CHECK(wm::config_dir() == std::filesystem::path(xdg) / "ethics");
    CHECK(wm::config_file_path() == std::filesystem::path(xdg) / "ethics" / "ethics.toml");
    CHECK(wm::animations_file_path() ==
          std::filesystem::path(xdg) / "ethics" / "animations.toml");

    ::unsetenv("XDG_CONFIG_HOME");
    const std::string home = (dir / "home").string();
    ::setenv("HOME", home.c_str(), 1);
    CHECK(wm::config_dir() == std::filesystem::path(home) / ".config" / "ethics");
    CHECK(wm::config_file_path() ==
          std::filesystem::path(home) / ".config" / "ethics" / "ethics.toml");

    const std::filesystem::path override_path = dir / "custom" / "my.toml";
    CHECK(wm::config_file_path(override_path.string()) == override_path);
    CHECK(wm::animations_file_path(override_path.string()) ==
          override_path.parent_path() / "animations.toml");

    if (old_xdg.has_value()) {
        ::setenv("XDG_CONFIG_HOME", old_xdg->c_str(), 1);
    } else {
        ::unsetenv("XDG_CONFIG_HOME");
    }
    if (old_home.has_value()) {
        ::setenv("HOME", old_home->c_str(), 1);
    } else {
        ::unsetenv("HOME");
    }
}

} // namespace

int main() {
    TempDir temp;
    if (!std::filesystem::is_directory(temp.path)) {
        std::cerr << "FAIL: could not create temp dir " << temp.path << '\n';
        return 1;
    }

    test_valid_file(temp.path);
    test_syntax_error(temp.path);
    test_type_error(temp.path);
    test_range_error(temp.path);
    test_disabled_module(temp.path);
    test_unknown_key(temp.path);
    test_reload_keeps_old(temp.path);
    test_embedded_defaults();
    test_paths(temp.path);

    if (g_failures != 0) {
        std::cerr << g_failures << " check(s) failed\n";
        return 1;
    }
    std::cout << "all config tests passed\n";
    return 0;
}

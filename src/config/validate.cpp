#include "wm/config/validate.hpp"

#include <algorithm>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <string_view>

#include "wm/config/modules.hpp"

namespace wm {

namespace {

void push_error(const toml::node& node, std::string key, std::string message,
                std::vector<ConfigError>& errors) {
    ConfigError error;
    const toml::source_position pos = node.source().begin;
    error.line = static_cast<int>(pos.line);
    error.column = static_cast<int>(pos.column);
    error.key = std::move(key);
    error.message = std::move(message);
    errors.push_back(std::move(error));
}

const toml::table* section_table(const toml::table& root, std::string_view name,
                                 std::vector<ConfigError>& errors) {
    const toml::node* node = root.get(name);
    if (node == nullptr) {
        return nullptr;
    }
    if (!node->is_table()) {
        push_error(*node, std::string(name), "expected a table", errors);
        return nullptr;
    }
    return node->as_table();
}

std::optional<std::string> read_string(const toml::table& table, std::string_view section,
                                       std::string_view field,
                                       std::vector<ConfigError>& errors) {
    const toml::node* node = table.get(field);
    if (node == nullptr) {
        return std::nullopt;
    }
    const std::string key = std::string(section) + "." + std::string(field);
    if (!node->is_string()) {
        push_error(*node, key, "expected a string", errors);
        return std::nullopt;
    }
    std::optional<std::string> value = node->value<std::string>();
    if (!value.has_value()) {
        push_error(*node, key, "expected a string", errors);
    }
    return value;
}

std::optional<double> read_number(const toml::table& table, std::string_view section,
                                  std::string_view field, std::vector<ConfigError>& errors) {
    const toml::node* node = table.get(field);
    if (node == nullptr) {
        return std::nullopt;
    }
    const std::string key = std::string(section) + "." + std::string(field);
    if (!node->is_integer() && !node->is_floating_point()) {
        push_error(*node, key, "expected a number", errors);
        return std::nullopt;
    }
    std::optional<double> value = node->value<double>();
    if (!value.has_value()) {
        push_error(*node, key, "expected a number", errors);
    }
    return value;
}

std::optional<bool> read_bool(const toml::table& table, std::string_view section,
                              std::string_view field, std::vector<ConfigError>& errors) {
    const toml::node* node = table.get(field);
    if (node == nullptr) {
        return std::nullopt;
    }
    const std::string key = std::string(section) + "." + std::string(field);
    if (!node->is_boolean()) {
        push_error(*node, key, "expected a boolean", errors);
        return std::nullopt;
    }
    std::optional<bool> value = node->value<bool>();
    if (!value.has_value()) {
        push_error(*node, key, "expected a boolean", errors);
    }
    return value;
}

std::optional<int64_t> read_integer(const toml::table& table, std::string_view section,
                                    std::string_view field, std::vector<ConfigError>& errors) {
    const toml::node* node = table.get(field);
    if (node == nullptr) {
        return std::nullopt;
    }
    const std::string key = std::string(section) + "." + std::string(field);
    if (!node->is_integer()) {
        push_error(*node, key, "expected an integer", errors);
        return std::nullopt;
    }
    std::optional<int64_t> value = node->value<int64_t>();
    if (!value.has_value()) {
        push_error(*node, key, "expected an integer", errors);
    }
    return value;
}

} // namespace

void validate_layout(const toml::table& root, Config& out, std::vector<ConfigError>& errors) {
    const toml::table* layout = section_table(root, "layout", errors);
    if (layout == nullptr) {
        return;
    }

    const std::optional<std::string> value = read_string(*layout, "layout", "default", errors);
    if (!value.has_value()) {
        return;
    }
    if (*value != "dwindle" && *value != "canvas" && *value != "monocle") {
        const toml::node* node = layout->get("default");
        push_error(*node, "layout.default", "must be one of \"dwindle\", \"canvas\", \"monocle\"",
                    errors);
        return;
    }
    out.layout.default_layout = *value;
}

void validate_camera(const toml::table& root, Config& out, std::vector<ConfigError>& errors) {
    const toml::table* camera = section_table(root, "camera", errors);
    if (camera == nullptr) {
        return;
    }

    const std::optional<double> zoom_min = read_number(*camera, "camera", "zoom_min", errors);
    const std::optional<double> zoom_max = read_number(*camera, "camera", "zoom_max", errors);
    const std::optional<double> zoom_step = read_number(*camera, "camera", "zoom_step", errors);
    const std::optional<std::string> zoom_anchor =
        read_string(*camera, "camera", "zoom_anchor", errors);

    if (zoom_min.has_value() && !(zoom_min.value() > 0.0)) {
        push_error(*camera->get("zoom_min"), "camera.zoom_min", "must be greater than 0", errors);
    }
    if (zoom_max.has_value() && !(zoom_max.value() > 0.0)) {
        push_error(*camera->get("zoom_max"), "camera.zoom_max", "must be greater than 0", errors);
    }
    if (zoom_step.has_value() && !(zoom_step.value() > 0.0)) {
        push_error(*camera->get("zoom_step"), "camera.zoom_step", "must be greater than 0",
                    errors);
    }
    if (zoom_anchor.has_value() && zoom_anchor.value() != "cursor" &&
        zoom_anchor.value() != "center") {
        push_error(*camera->get("zoom_anchor"), "camera.zoom_anchor",
                    "must be one of \"cursor\", \"center\"", errors);
    }

    bool min_valid = zoom_min.has_value() && zoom_min.value() > 0.0;
    bool max_valid = zoom_max.has_value() && zoom_max.value() > 0.0;
    if (min_valid && max_valid && zoom_min.value() > zoom_max.value()) {
        push_error(*camera->get("zoom_max"), "camera.zoom_max",
                    "must be greater than or equal to zoom_min", errors);
        max_valid = false;
    }

    const CameraConfig defaults = Config{}.camera;
    if (min_valid) {
        out.camera.zoom_min = zoom_min.value();
    } else if (camera->get("zoom_min") != nullptr) {
        out.camera.zoom_min = defaults.zoom_min;
    }
    if (max_valid) {
        out.camera.zoom_max = zoom_max.value();
    } else if (camera->get("zoom_max") != nullptr) {
        out.camera.zoom_max = defaults.zoom_max;
    }
    if (zoom_step.has_value() && zoom_step.value() > 0.0) {
        out.camera.zoom_step = zoom_step.value();
    } else if (camera->get("zoom_step") != nullptr) {
        out.camera.zoom_step = defaults.zoom_step;
    }
    if (zoom_anchor.has_value() &&
        (zoom_anchor.value() == "cursor" || zoom_anchor.value() == "center")) {
        out.camera.zoom_anchor = zoom_anchor.value();
    } else if (camera->get("zoom_anchor") != nullptr) {
        out.camera.zoom_anchor = defaults.zoom_anchor;
    }
}

void validate_animation(const toml::table& root, Config& out, std::vector<ConfigError>& errors) {
    const toml::table* animation = section_table(root, "animation", errors);
    if (animation == nullptr) {
        return;
    }

    const AnimationConfig defaults = Config{}.animation;
    const std::optional<bool> enabled = read_bool(*animation, "animation", "enabled", errors);
    const std::optional<int64_t> duration =
        read_integer(*animation, "animation", "duration_ms", errors);

    bool duration_valid = false;
    if (duration.has_value()) {
        if (duration.value() < 0 || duration.value() > 5000) {
            push_error(*animation->get("duration_ms"), "animation.duration_ms",
                        "must be between 0 and 5000", errors);
        } else {
            duration_valid = true;
        }
    }

    if (enabled.has_value()) {
        out.animation.enabled = enabled.value();
    } else if (animation->get("enabled") != nullptr) {
        out.animation.enabled = defaults.enabled;
    }
    if (duration_valid) {
        out.animation.duration_ms = static_cast<int>(duration.value());
    } else if (animation->get("duration_ms") != nullptr) {
        out.animation.duration_ms = defaults.duration_ms;
    }
}

void validate_render(const toml::table& root, Config& out, std::vector<ConfigError>& errors) {
    const toml::table* render = section_table(root, "render", errors);
    if (render == nullptr) {
        return;
    }

    const RenderConfig defaults = Config{}.render;
    const std::optional<bool> rounding = read_bool(*render, "render", "rounding", errors);
    const std::optional<bool> shadows = read_bool(*render, "render", "shadows", errors);
    const std::optional<bool> gradient_border =
        read_bool(*render, "render", "gradient_border", errors);
    const std::optional<bool> blur = read_bool(*render, "render", "blur", errors);

    if (rounding.has_value()) {
        out.render.rounding = rounding.value();
    } else if (render->get("rounding") != nullptr) {
        out.render.rounding = defaults.rounding;
    }
    if (shadows.has_value()) {
        out.render.shadows = shadows.value();
    } else if (render->get("shadows") != nullptr) {
        out.render.shadows = defaults.shadows;
    }
    if (gradient_border.has_value()) {
        out.render.gradient_border = gradient_border.value();
    } else if (render->get("gradient_border") != nullptr) {
        out.render.gradient_border = defaults.gradient_border;
    }
    if (blur.has_value()) {
        out.render.blur = blur.value();
    } else if (render->get("blur") != nullptr) {
        out.render.blur = defaults.blur;
    }
}

void validate_ipc(const toml::table& root, Config& out, std::vector<ConfigError>& errors) {
    const toml::table* ipc = section_table(root, "ipc", errors);
    if (ipc == nullptr) {
        return;
    }

    const IpcConfig defaults = Config{}.ipc;
    const std::optional<bool> enabled = read_bool(*ipc, "ipc", "enabled", errors);
    if (enabled.has_value()) {
        out.ipc.enabled = enabled.value();
    } else if (ipc->get("enabled") != nullptr) {
        out.ipc.enabled = defaults.enabled;
    }
}

void validate_input(const toml::table& root, Config& out, std::vector<ConfigError>& errors) {
    const toml::table* input = section_table(root, "input", errors);
    if (input == nullptr) {
        return;
    }

    const InputConfig defaults = Config{}.input;
    const std::optional<std::string> xkb_layout =
        read_string(*input, "input", "xkb_layout", errors);
    const std::optional<std::string> xkb_options =
        read_string(*input, "input", "xkb_options", errors);
    const std::optional<int64_t> repeat_rate = read_integer(*input, "input", "repeat_rate", errors);
    const std::optional<int64_t> repeat_delay =
        read_integer(*input, "input", "repeat_delay", errors);
    const std::optional<std::string> follow_mouse =
        read_string(*input, "input", "follow_mouse", errors);
    const std::optional<double> sensitivity = read_number(*input, "input", "sensitivity", errors);

    bool repeat_rate_valid = false;
    if (repeat_rate.has_value()) {
        if (repeat_rate.value() < 0 || repeat_rate.value() > 100) {
            push_error(*input->get("repeat_rate"), "input.repeat_rate", "must be between 0 and 100",
                        errors);
        } else {
            repeat_rate_valid = true;
        }
    }
    bool repeat_delay_valid = false;
    if (repeat_delay.has_value()) {
        if (repeat_delay.value() < 100 || repeat_delay.value() > 2000) {
            push_error(*input->get("repeat_delay"), "input.repeat_delay",
                        "must be between 100 and 2000", errors);
        } else {
            repeat_delay_valid = true;
        }
    }
    bool follow_mouse_valid = false;
    if (follow_mouse.has_value()) {
        if (follow_mouse.value() != "normal" && follow_mouse.value() != "strict" &&
            follow_mouse.value() != "none") {
            push_error(*input->get("follow_mouse"), "input.follow_mouse",
                        "must be one of \"normal\", \"strict\", \"none\"", errors);
        } else {
            follow_mouse_valid = true;
        }
    }
    bool sensitivity_valid = false;
    if (sensitivity.has_value()) {
        if (!(sensitivity.value() >= 0.1 && sensitivity.value() <= 5.0)) {
            push_error(*input->get("sensitivity"), "input.sensitivity",
                        "must be between 0.1 and 5.0", errors);
        } else {
            sensitivity_valid = true;
        }
    }

    if (xkb_layout.has_value()) {
        out.input.xkb_layout = xkb_layout.value();
    } else if (input->get("xkb_layout") != nullptr) {
        out.input.xkb_layout = defaults.xkb_layout;
    }
    if (xkb_options.has_value()) {
        out.input.xkb_options = xkb_options.value();
    } else if (input->get("xkb_options") != nullptr) {
        out.input.xkb_options = defaults.xkb_options;
    }
    if (repeat_rate_valid) {
        out.input.repeat_rate = static_cast<int>(repeat_rate.value());
    } else if (input->get("repeat_rate") != nullptr) {
        out.input.repeat_rate = defaults.repeat_rate;
    }
    if (repeat_delay_valid) {
        out.input.repeat_delay = static_cast<int>(repeat_delay.value());
    } else if (input->get("repeat_delay") != nullptr) {
        out.input.repeat_delay = defaults.repeat_delay;
    }
    if (follow_mouse_valid) {
        out.input.follow_mouse = follow_mouse.value();
    } else if (input->get("follow_mouse") != nullptr) {
        out.input.follow_mouse = defaults.follow_mouse;
    }
    if (sensitivity_valid) {
        out.input.sensitivity = sensitivity.value();
    } else if (input->get("sensitivity") != nullptr) {
        out.input.sensitivity = defaults.sensitivity;
    }
}

void validate_bindings(const toml::table& root, Config& out, std::vector<ConfigError>& errors) {
    const toml::table* bindings = section_table(root, "bindings", errors);
    if (bindings == nullptr) {
        return;
    }

    std::map<std::string, std::string> parsed;
    for (const auto& [key, node] : *bindings) {
        const std::string name = std::string("bindings.") + std::string(key.str());
        if (!node.is_string()) {
            push_error(node, name, "expected a string", errors);
            continue;
        }
        const std::optional<std::string> value = node.value<std::string>();
        if (!value.has_value()) {
            push_error(node, name, "expected a string", errors);
            continue;
        }
        parsed.emplace(std::string(key.str()), value.value());
    }
    out.bindings = std::move(parsed);
}

namespace {

void check_feature(const toml::table& root, const char* section, const char* field, bool enabled,
                   Feature feature, const char* module_name, std::vector<ConfigError>& errors) {
    if (!enabled || module_available(feature)) {
        return;
    }
    ConfigError error;
    error.key = std::string(section) + "." + field;
    error.message = std::string("module ") + module_name + " is not compiled in";
    const toml::node* sec_node = root.get(section);
    if (sec_node != nullptr && sec_node->is_table()) {
        const toml::node* node = sec_node->as_table()->get(field);
        if (node != nullptr) {
            const toml::source_position pos = node->source().begin;
            error.line = static_cast<int>(pos.line);
            error.column = static_cast<int>(pos.column);
        }
    }
    errors.push_back(std::move(error));
}

} // namespace

void validate_modules(const toml::table& root, const Config& cfg,
                      std::vector<ConfigError>& errors) {
    const std::string& layout = cfg.layout.default_layout;
    if (layout == "dwindle") {
        check_feature(root, "layout", "default", true, Feature::LayoutDwindle, "MOD_LAYOUT_DWINDLE",
                      errors);
    } else if (layout == "canvas") {
        check_feature(root, "layout", "default", true, Feature::LayoutCanvas, "MOD_LAYOUT_CANVAS",
                      errors);
    } else if (layout == "monocle") {
        check_feature(root, "layout", "default", true, Feature::LayoutMonocle,
                      "MOD_LAYOUT_MONOCLE", errors);
    }
    check_feature(root, "animation", "enabled", cfg.animation.enabled, Feature::Animations,
                  "MOD_ANIMATIONS", errors);
    check_feature(root, "render", "rounding", cfg.render.rounding, Feature::Rounding, "MOD_ROUNDING",
                  errors);
    check_feature(root, "render", "gradient_border", cfg.render.gradient_border,
                  Feature::GradientBorder, "MOD_GRADIENT_BORDER", errors);
    check_feature(root, "render", "shadows", cfg.render.shadows, Feature::Shadows, "MOD_SHADOWS",
                  errors);
    check_feature(root, "render", "blur", cfg.render.blur, Feature::Blur, "MOD_BLUR", errors);
    check_feature(root, "ipc", "enabled", cfg.ipc.enabled, Feature::Ipc, "MOD_IPC", errors);
}

namespace {

bool is_known_section(std::string_view name) {
    return name == "layout" || name == "camera" || name == "animation" || name == "render" ||
           name == "input" || name == "bindings" || name == "ipc";
}

bool is_known_key(std::string_view section, std::string_view key) {
    if (section == "layout") {
        return key == "default";
    }
    if (section == "camera") {
        return key == "zoom_min" || key == "zoom_max" || key == "zoom_step" ||
               key == "zoom_anchor";
    }
    if (section == "animation") {
        return key == "enabled" || key == "duration_ms";
    }
    if (section == "render") {
        return key == "rounding" || key == "shadows" || key == "gradient_border" || key == "blur";
    }
    if (section == "input") {
        return key == "xkb_layout" || key == "xkb_options" || key == "repeat_rate" ||
               key == "repeat_delay" || key == "follow_mouse" || key == "sensitivity";
    }
    if (section == "bindings") {
        return true;
    }
    if (section == "ipc") {
        return key == "enabled";
    }
    return false;
}

void push_warning(const toml::node& node, std::string key, std::vector<ConfigError>& warnings) {
    ConfigError warning;
    const toml::source_position pos = node.source().begin;
    warning.line = pos.line > 0 ? static_cast<int>(pos.line) : 1;
    warning.column = pos.column > 0 ? static_cast<int>(pos.column) : 1;
    warning.key = std::move(key);
    warning.message = "unknown key";
    warnings.push_back(std::move(warning));
}

} // namespace

void collect_unknown_keys(const toml::table& root, std::vector<ConfigError>& warnings) {
    for (const auto& [key, node] : root) {
        const std::string_view name = key.str();
        if (!is_known_section(name)) {
            push_warning(node, std::string(name), warnings);
            continue;
        }
        if (!node.is_table()) {
            continue;
        }
        const toml::table* section = node.as_table();
        for (const auto& [field, field_node] : *section) {
            const std::string_view field_name = field.str();
            if (is_known_key(name, field_name)) {
                continue;
            }
            push_warning(field_node, std::string(name) + "." + std::string(field_name), warnings);
        }
    }
}

} // namespace wm

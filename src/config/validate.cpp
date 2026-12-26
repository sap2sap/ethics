#include "wm/config/validate.hpp"

#include <optional>
#include <string>
#include <string_view>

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
    if (*value != "bsp" && *value != "canvas" && *value != "monocle") {
        const toml::node* node = layout->get("default");
        push_error(*node, "layout.default", "must be one of \"bsp\", \"canvas\", \"monocle\"",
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

} // namespace wm

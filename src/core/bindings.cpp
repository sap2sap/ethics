#include "wm/core/bindings.hpp"

#include <xkbcommon/xkbcommon.h>

#include <string>
#include <string_view>
#include <vector>

namespace wm {

namespace {

Modifiers modifier_from_name(std::string_view name, bool& ok) {
    ok = true;
    if (name == "SHIFT") {
        return Modifiers::Shift;
    }
    if (name == "CTRL") {
        return Modifiers::Ctrl;
    }
    if (name == "ALT") {
        return Modifiers::Alt;
    }
    if (name == "SUPER") {
        return Modifiers::Super;
    }
    ok = false;
    return Modifiers::None;
}

std::vector<std::string_view> split_plus(std::string_view text) {
    std::vector<std::string_view> parts;
    std::size_t start = 0;
    while (true) {
        const std::size_t pos = text.find('+', start);
        if (pos == std::string_view::npos) {
            parts.push_back(text.substr(start));
            break;
        }
        parts.push_back(text.substr(start, pos - start));
        start = pos + 1;
    }
    return parts;
}

} // namespace

bool parse_binding_key(std::string_view text, BindingKey& out, std::string& error) {
    error.clear();
    BindingKey parsed;
    const std::string prefix = "binding key '" + std::string(text) + "': ";

    if (text.empty()) {
        error = prefix + "empty binding key";
        out = BindingKey{};
        return false;
    }

    const std::vector<std::string_view> parts = split_plus(text);
    for (std::string_view part : parts) {
        if (part.empty()) {
            error = prefix + "empty modifier or key component";
            out = BindingKey{};
            return false;
        }
    }
    if (parts.size() < 2) {
        error = prefix + "expected MOD+...+KEY";
        out = BindingKey{};
        return false;
    }

    for (std::size_t i = 0; i + 1 < parts.size(); ++i) {
        bool ok = false;
        const Modifiers mod = modifier_from_name(parts[i], ok);
        if (!ok) {
            error = prefix + "unknown modifier '" + std::string(parts[i]) + "'";
            out = BindingKey{};
            return false;
        }
        if (has_modifier(parsed.mods, mod)) {
            error = prefix + "duplicate modifier '" + std::string(parts[i]) + "'";
            out = BindingKey{};
            return false;
        }
        parsed.mods = parsed.mods | mod;
    }

    const std::string_view key_name = parts.back();
    const std::string key_name_str(key_name);
    const xkb_keysym_t keysym =
        xkb_keysym_from_name(key_name_str.c_str(), XKB_KEYSYM_CASE_INSENSITIVE);
    if (keysym == XKB_KEY_NoSymbol) {
        error = prefix + "unknown keysym '" + key_name_str + "'";
        out = BindingKey{};
        return false;
    }
    parsed.keysym = static_cast<uint32_t>(keysym);

    out = parsed;
    return true;
}

bool parse_binding(std::string_view key_text, std::string_view action_text, Binding& out,
                   std::string& error) {
    error.clear();
    Binding parsed;
    if (!parse_binding_key(key_text, parsed.key, error)) {
        out = Binding{};
        return false;
    }
    std::string action_error;
    if (!parse_action(action_text, parsed.action, action_error)) {
        error = "binding '" + std::string(key_text) + "': " + action_error;
        out = Binding{};
        return false;
    }
    out = std::move(parsed);
    return true;
}

} // namespace wm

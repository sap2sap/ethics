#pragma once

#include <cstdint>
#include <string>
#include <string_view>

#include "wm/core/action.hpp"

namespace wm {

enum class Modifiers : uint32_t {
    None = 0,
    Shift = 1u << 0,
    Ctrl = 1u << 1,
    Alt = 1u << 2,
    Super = 1u << 3,
};

constexpr Modifiers operator|(Modifiers a, Modifiers b) {
    return static_cast<Modifiers>(static_cast<uint32_t>(a) | static_cast<uint32_t>(b));
}

constexpr Modifiers operator&(Modifiers a, Modifiers b) {
    return static_cast<Modifiers>(static_cast<uint32_t>(a) & static_cast<uint32_t>(b));
}

constexpr bool has_modifier(Modifiers set, Modifiers bit) {
    return (set & bit) != Modifiers::None;
}

struct BindingKey {
    Modifiers mods = Modifiers::None;
    uint32_t keysym = 0;

    constexpr bool operator==(const BindingKey&) const = default;
};

struct Binding {
    BindingKey key;
    ParsedAction action;
};

bool parse_binding_key(std::string_view text, BindingKey& out, std::string& error);
bool parse_binding(std::string_view key_text, std::string_view action_text, Binding& out,
                   std::string& error);

} // namespace wm

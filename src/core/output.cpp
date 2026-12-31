#include "wm/core/output.hpp"

#include "wm/core/workspace.hpp"

namespace wm {

namespace {

WmOutputId find_workspace_owner(const OutputRegistry& registry, uint32_t number,
                                WmOutputId exclude) {
    for (const Output& entry : registry.entries) {
        if (entry.id != exclude && entry.active_workspace == number) {
            return entry.id;
        }
    }
    return 0;
}

uint32_t first_free_workspace(const OutputRegistry& registry) {
    for (uint32_t number = kWorkspaceMin; number <= kWorkspaceMax; ++number) {
        if (find_workspace_owner(registry, number, 0) == 0) {
            return number;
        }
    }
    return 0;
}

} // namespace

Output* output_registry_find(OutputRegistry& registry, WmOutputId id) {
    for (Output& entry : registry.entries) {
        if (entry.id == id) {
            return &entry;
        }
    }
    return nullptr;
}

const Output* output_registry_find(const OutputRegistry& registry, WmOutputId id) {
    for (const Output& entry : registry.entries) {
        if (entry.id == id) {
            return &entry;
        }
    }
    return nullptr;
}

Output* output_registry_upsert(OutputRegistry& registry, const WmOutputInfo& info) {
    if (Output* existing = output_registry_find(registry, info.id)) {
        existing->width = info.width;
        existing->height = info.height;
        existing->scale = info.scale;
        existing->transform = info.transform;
        existing->full_area.width = static_cast<double>(info.width);
        existing->full_area.height = static_cast<double>(info.height);
        return existing;
    }
    Output output;
    output.id = info.id;
    output.width = info.width;
    output.height = info.height;
    output.scale = info.scale;
    output.transform = info.transform;
    output.full_area = OutputRect{0.0, 0.0, static_cast<double>(info.width),
                                  static_cast<double>(info.height)};
    output.usable_area = output.full_area;
    output.active_workspace = first_free_workspace(registry);
    output.focused = output_focused(registry) == 0;
    registry.entries.push_back(output);
    return &registry.entries.back();
}

bool output_registry_remove(OutputRegistry& registry, WmOutputId id) {
    for (auto it = registry.entries.begin(); it != registry.entries.end(); ++it) {
        if (it->id == id) {
            const bool was_focused = it->focused;
            registry.entries.erase(it);
            if (was_focused && !registry.entries.empty()) {
                registry.entries.front().focused = true;
            }
            return true;
        }
    }
    return false;
}

bool output_assign_workspace(OutputRegistry& registry, WmOutputId output_id, uint32_t number) {
    if (!workspace_number_valid(number)) {
        return false;
    }
    Output* target = output_registry_find(registry, output_id);
    if (!target) {
        return false;
    }
    Output* owner = output_registry_find(registry, find_workspace_owner(registry, number, output_id));
    const uint32_t previous = target->active_workspace;
    target->active_workspace = number;
    if (owner) {
        owner->active_workspace = previous;
    }
    return true;
}

bool output_focus(OutputRegistry& registry, WmOutputId output_id) {
    Output* target = output_registry_find(registry, output_id);
    if (!target) {
        return false;
    }
    for (Output& entry : registry.entries) {
        entry.focused = (entry.id == output_id);
    }
    return true;
}

WmOutputId output_focused(const OutputRegistry& registry) {
    for (const Output& entry : registry.entries) {
        if (entry.focused) {
            return entry.id;
        }
    }
    return 0;
}

uint32_t output_active_workspace(const OutputRegistry& registry, WmOutputId output_id) {
    const Output* entry = output_registry_find(registry, output_id);
    return entry ? entry->active_workspace : 0;
}

WmOutputId workspace_output(const OutputRegistry& registry, uint32_t number) {
    if (!workspace_number_valid(number)) {
        return 0;
    }
    return find_workspace_owner(registry, number, 0);
}

} // namespace wm

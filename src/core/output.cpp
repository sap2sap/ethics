#include "wm/core/output.hpp"

namespace wm {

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
    registry.entries.push_back(output);
    return &registry.entries.back();
}

bool output_registry_remove(OutputRegistry& registry, WmOutputId id) {
    for (auto it = registry.entries.begin(); it != registry.entries.end(); ++it) {
        if (it->id == id) {
            registry.entries.erase(it);
            return true;
        }
    }
    return false;
}

} // namespace wm

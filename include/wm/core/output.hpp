#pragma once
#include <cstdint>
#include <vector>

#include "wm/platform/wlroots_bridge.h"

namespace wm {

struct OutputRect {
    double x = 0.0;
    double y = 0.0;
    double width = 0.0;
    double height = 0.0;
};

struct Output {
    WmOutputId id = 0;
    uint32_t width = 0;
    uint32_t height = 0;
    float scale = 1.0f;
    uint32_t transform = 0;
    OutputRect full_area;
    OutputRect usable_area;
    uint32_t active_workspace = 0; // 1..10, 0 = none
    bool focused = false;
};

struct OutputRegistry {
    std::vector<Output> entries;
};

Output* output_registry_find(OutputRegistry& registry, WmOutputId id);
const Output* output_registry_find(const OutputRegistry& registry, WmOutputId id);
Output* output_registry_upsert(OutputRegistry& registry, const WmOutputInfo& info);
bool output_registry_remove(OutputRegistry& registry, WmOutputId id);

bool output_assign_workspace(OutputRegistry& outputs, WmOutputId output_id, uint32_t number);
bool output_focus(OutputRegistry& outputs, WmOutputId output_id);
WmOutputId output_focused(const OutputRegistry& outputs);
uint32_t output_active_workspace(const OutputRegistry& outputs, WmOutputId output_id);
WmOutputId workspace_output(const OutputRegistry& outputs, uint32_t number);

} // namespace wm

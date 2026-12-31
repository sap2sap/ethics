#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

#include "wm/core/view.hpp"

namespace wm {

struct ViewSlot {
    View view;
    uint32_t generation = 0;
    bool alive = false;
};

struct ViewRegistry {
    std::vector<ViewSlot> slots;
};

ViewId view_registry_create(ViewRegistry& registry, uint64_t surface_id, uint64_t toplevel_id = 0);
View* view_registry_find(ViewRegistry& registry, ViewId id);
const View* view_registry_find(const ViewRegistry& registry, ViewId id);
View* view_registry_find_by_surface(ViewRegistry& registry, uint64_t surface_id);
const View* view_registry_find_by_surface(const ViewRegistry& registry, uint64_t surface_id);
View* view_registry_find_by_toplevel(ViewRegistry& registry, uint64_t toplevel_id);
const View* view_registry_find_by_toplevel(const ViewRegistry& registry, uint64_t toplevel_id);
bool view_registry_destroy(ViewRegistry& registry, ViewId id);
bool view_registry_destroy_by_surface(ViewRegistry& registry, uint64_t surface_id);
std::size_t view_registry_count(const ViewRegistry& registry);

} // namespace wm

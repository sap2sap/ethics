#include "wm/core/view_registry.hpp"

namespace wm {

namespace {

constexpr ViewId encode_id(uint32_t slot_index, uint32_t generation) {
    return ViewId{(static_cast<uint64_t>(generation) << 32) |
                  static_cast<uint64_t>(slot_index + 1u)};
}

bool decode_id(ViewId id, uint32_t& slot_index, uint32_t& generation) {
    if (!id.valid()) {
        return false;
    }
    const uint32_t low = static_cast<uint32_t>(id.value & 0xffffffffu);
    if (low == 0u) {
        return false;
    }
    slot_index = low - 1u;
    generation = static_cast<uint32_t>(id.value >> 32);
    return true;
}

ViewSlot* find_slot(ViewRegistry& registry, ViewId id) {
    uint32_t slot_index = 0;
    uint32_t generation = 0;
    if (!decode_id(id, slot_index, generation)) {
        return nullptr;
    }
    if (slot_index >= registry.slots.size()) {
        return nullptr;
    }
    ViewSlot& slot = registry.slots[slot_index];
    if (!slot.alive || slot.generation != generation || slot.view.id != id) {
        return nullptr;
    }
    return &slot;
}

const ViewSlot* find_slot(const ViewRegistry& registry, ViewId id) {
    return find_slot(const_cast<ViewRegistry&>(registry), id);
}

ViewSlot* find_slot_by_surface(ViewRegistry& registry, uint64_t surface_id) {
    if (surface_id == 0) {
        return nullptr;
    }
    for (ViewSlot& slot : registry.slots) {
        if (slot.alive && slot.view.surface_id == surface_id) {
            return &slot;
        }
    }
    return nullptr;
}

const ViewSlot* find_slot_by_surface(const ViewRegistry& registry, uint64_t surface_id) {
    return find_slot_by_surface(const_cast<ViewRegistry&>(registry), surface_id);
}

ViewSlot* find_slot_by_toplevel(ViewRegistry& registry, uint64_t toplevel_id) {
    if (toplevel_id == 0) {
        return nullptr;
    }
    for (ViewSlot& slot : registry.slots) {
        if (slot.alive && slot.view.toplevel_id == toplevel_id) {
            return &slot;
        }
    }
    return nullptr;
}

const ViewSlot* find_slot_by_toplevel(const ViewRegistry& registry, uint64_t toplevel_id) {
    return find_slot_by_toplevel(const_cast<ViewRegistry&>(registry), toplevel_id);
}

void release_slot(ViewSlot& slot) {
    slot.alive = false;
    slot.view = View{};
}

} // namespace

ViewId view_registry_create(ViewRegistry& registry, uint64_t surface_id, uint64_t toplevel_id) {
    if (surface_id == 0 || find_slot_by_surface(registry, surface_id) != nullptr) {
        return {};
    }
    ViewSlot* slot = nullptr;
    for (ViewSlot& candidate : registry.slots) {
        if (!candidate.alive) {
            slot = &candidate;
            break;
        }
    }
    if (slot == nullptr) {
        registry.slots.emplace_back();
        slot = &registry.slots.back();
    }
    uint32_t next_generation = slot->generation + 1u;
    if (next_generation == 0u) {
        next_generation = 1u;
    }
    slot->generation = next_generation;
    slot->alive = true;
    slot->view = View{};
    const uint32_t slot_index = static_cast<uint32_t>(slot - registry.slots.data());
    slot->view.id = encode_id(slot_index, next_generation);
    slot->view.surface_id = surface_id;
    slot->view.toplevel_id = toplevel_id;
    return slot->view.id;
}

View* view_registry_find(ViewRegistry& registry, ViewId id) {
    ViewSlot* slot = find_slot(registry, id);
    return slot != nullptr ? &slot->view : nullptr;
}

const View* view_registry_find(const ViewRegistry& registry, ViewId id) {
    const ViewSlot* slot = find_slot(registry, id);
    return slot != nullptr ? &slot->view : nullptr;
}

View* view_registry_find_by_surface(ViewRegistry& registry, uint64_t surface_id) {
    ViewSlot* slot = find_slot_by_surface(registry, surface_id);
    return slot != nullptr ? &slot->view : nullptr;
}

const View* view_registry_find_by_surface(const ViewRegistry& registry, uint64_t surface_id) {
    const ViewSlot* slot = find_slot_by_surface(registry, surface_id);
    return slot != nullptr ? &slot->view : nullptr;
}

View* view_registry_find_by_toplevel(ViewRegistry& registry, uint64_t toplevel_id) {
    ViewSlot* slot = find_slot_by_toplevel(registry, toplevel_id);
    return slot != nullptr ? &slot->view : nullptr;
}

const View* view_registry_find_by_toplevel(const ViewRegistry& registry, uint64_t toplevel_id) {
    const ViewSlot* slot = find_slot_by_toplevel(registry, toplevel_id);
    return slot != nullptr ? &slot->view : nullptr;
}

bool view_registry_destroy(ViewRegistry& registry, ViewId id) {
    ViewSlot* slot = find_slot(registry, id);
    if (slot == nullptr) {
        return false;
    }
    release_slot(*slot);
    return true;
}

bool view_registry_destroy_by_surface(ViewRegistry& registry, uint64_t surface_id) {
    ViewSlot* slot = find_slot_by_surface(registry, surface_id);
    if (slot == nullptr) {
        return false;
    }
    release_slot(*slot);
    return true;
}

std::size_t view_registry_count(const ViewRegistry& registry) {
    std::size_t count = 0;
    for (const ViewSlot& slot : registry.slots) {
        if (slot.alive) {
            ++count;
        }
    }
    return count;
}

} // namespace wm

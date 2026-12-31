#pragma once

#include <algorithm>
#include <cstddef>
#include <vector>

#include "wm/core/seat.hpp"
#include "wm/core/types.hpp"
#include "wm/core/view_registry.hpp"
#include "wm/core/workspace.hpp"

namespace wm {

namespace detail {

inline bool focus_contains(const std::vector<ViewId>& ids, ViewId id) {
    return std::find(ids.begin(), ids.end(), id) != ids.end();
}

inline bool focus_is_live(const ViewRegistry& registry, const Workspace& workspace, ViewId id) {
    return id.valid() && focus_contains(workspace.views, id) &&
           view_registry_find(registry, id) != nullptr;
}

inline void focus_prune_stack(Workspace& workspace, ViewRegistry& registry) {
    std::vector<ViewId> kept;
    kept.reserve(workspace.focus_stack.size());
    for (ViewId id : workspace.focus_stack) {
        if (focus_is_live(registry, workspace, id) && !focus_contains(kept, id)) {
            kept.push_back(id);
        }
    }
    workspace.focus_stack = std::move(kept);
}

inline void focus_promote(Workspace& workspace, ViewId id) {
    workspace.focus_stack.erase(
        std::remove(workspace.focus_stack.begin(), workspace.focus_stack.end(), id),
        workspace.focus_stack.end());
    workspace.focus_stack.insert(workspace.focus_stack.begin(), id);
}

} // namespace detail

inline bool focus_view(Workspace& workspace, ViewRegistry& registry, Seat& seat, ViewId id) {
    detail::focus_prune_stack(workspace, registry);
    if (!detail::focus_is_live(registry, workspace, id)) {
        return false;
    }
    seat.focus(id);
    detail::focus_promote(workspace, id);
    return true;
}

inline bool focus_next(Workspace& workspace, ViewRegistry& registry, Seat& seat) {
    detail::focus_prune_stack(workspace, registry);
    const std::size_t count = workspace.views.size();
    if (count == 0) {
        return false;
    }
    std::size_t start = count;
    for (std::size_t i = 0; i < count; ++i) {
        if (workspace.views[i] == seat.focused_view) {
            start = i;
            break;
        }
    }
    const std::size_t base = start < count ? start : count - 1u;
    for (std::size_t i = 0; i < count; ++i) {
        const std::size_t index = (base + 1u + i) % count;
        const ViewId candidate = workspace.views[index];
        if (!detail::focus_is_live(registry, workspace, candidate)) {
            continue;
        }
        seat.focus(candidate);
        detail::focus_promote(workspace, candidate);
        return true;
    }
    return false;
}

inline bool focus_prev(Workspace& workspace, ViewRegistry& registry, Seat& seat) {
    detail::focus_prune_stack(workspace, registry);
    const std::size_t count = workspace.views.size();
    if (count == 0) {
        return false;
    }
    std::size_t start = count;
    for (std::size_t i = 0; i < count; ++i) {
        if (workspace.views[i] == seat.focused_view) {
            start = i;
            break;
        }
    }
    const std::size_t base = start < count ? start : 0u;
    for (std::size_t i = 0; i < count; ++i) {
        const std::size_t index = (base + count - 1u - i) % count;
        const ViewId candidate = workspace.views[index];
        if (!detail::focus_is_live(registry, workspace, candidate)) {
            continue;
        }
        seat.focus(candidate);
        detail::focus_promote(workspace, candidate);
        return true;
    }
    return false;
}

inline bool focus_on_map(Workspace& workspace, ViewRegistry& registry, Seat& seat, ViewId id) {
    if (!id.valid() || view_registry_find(registry, id) == nullptr) {
        return false;
    }
    if (!detail::focus_contains(workspace.views, id)) {
        workspace.views.push_back(id);
    }
    return focus_view(workspace, registry, seat, id);
}

inline ViewId focus_remove(Workspace& workspace, ViewRegistry& registry, Seat& seat, ViewId id) {
    workspace.views.erase(
        std::remove(workspace.views.begin(), workspace.views.end(), id), workspace.views.end());
    workspace.focus_stack.erase(
        std::remove(workspace.focus_stack.begin(), workspace.focus_stack.end(), id),
        workspace.focus_stack.end());
    detail::focus_prune_stack(workspace, registry);
    if (seat.focused_view != id) {
        return ViewId{};
    }
    ViewId next{};
    for (ViewId candidate : workspace.focus_stack) {
        if (detail::focus_is_live(registry, workspace, candidate)) {
            next = candidate;
            break;
        }
    }
    if (!next.valid()) {
        seat.clear_focus();
        return ViewId{};
    }
    seat.focus(next);
    detail::focus_promote(workspace, next);
    return next;
}

} // namespace wm

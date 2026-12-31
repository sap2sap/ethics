#pragma once

#include <cstdint>

#include "wm/core/focus.hpp"
#include "wm/core/output.hpp"
#include "wm/core/seat.hpp"
#include "wm/core/types.hpp"
#include "wm/core/view_registry.hpp"
#include "wm/core/workspace.hpp"

namespace wm {

inline bool workspace_switch(OutputRegistry& outputs, WorkspacePool& pool, ViewRegistry& views,
                             Seat& seat, uint32_t number) {
    if (!workspace_number_valid(number)) {
        return false;
    }
    const WmOutputId focused = output_focused(outputs);
    if (focused == 0) {
        return false;
    }
    if (!output_assign_workspace(outputs, focused, number)) {
        return false;
    }
    Workspace* target = workspace_pool_get(pool, number);
    if (!target) {
        return false;
    }
    detail::focus_prune_stack(*target, views);
    for (ViewId candidate : target->focus_stack) {
        if (detail::focus_is_live(views, *target, candidate)) {
            seat.focus(candidate);
            return true;
        }
    }
    seat.clear_focus();
    return true;
}

inline bool workspace_move_view(WorkspacePool& pool, ViewRegistry& views, Seat& seat,
                                uint32_t from, uint32_t to, ViewId id) {
    if (!id.valid() || from == to) {
        return false;
    }
    Workspace* source = workspace_pool_get(pool, from);
    Workspace* target = workspace_pool_get(pool, to);
    if (!source || !target) {
        return false;
    }
    if (!detail::focus_contains(source->views, id) || detail::focus_contains(target->views, id) ||
        view_registry_find(views, id) == nullptr) {
        return false;
    }
    focus_remove(*source, views, seat, id);
    target->views.push_back(id);
    detail::focus_prune_stack(*target, views);
    if (target->focus_stack.empty()) {
        target->focus_stack.insert(target->focus_stack.begin(), id);
    } else {
        target->focus_stack.push_back(id);
    }
    return true;
}

} // namespace wm

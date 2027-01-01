#include "wm/core/view_ops.hpp"

#include "wm/core/focus.hpp"
#include "wm/core/zorder.hpp"

#include <algorithm>

namespace wm {

namespace {

Workspace* pick_workspace(WorkspacePool& pool, OutputRegistry& outputs) {
    const WmOutputId focused = output_focused(outputs);
    Workspace* ws = nullptr;
    if (focused != 0) {
        const uint32_t number = output_active_workspace(outputs, focused);
        ws = workspace_pool_get(pool, number);
    }
    if (ws == nullptr) {
        ws = workspace_pool_get(pool, kWorkspaceMin);
    }
    return ws;
}

} // namespace

ViewId view_map(WorkspacePool& pool, ViewRegistry& registry, Seat& seat,
                OutputRegistry& outputs, uint64_t surface_id, uint64_t toplevel_id,
                std::string_view title, std::string_view app_id, Vec2 preferred_size) {
    if (surface_id == 0 ||
        view_registry_find_by_surface(registry, surface_id) != nullptr) {
        return ViewId{};
    }
    Workspace* ws = pick_workspace(pool, outputs);
    if (ws == nullptr) {
        return ViewId{};
    }
    const ViewId id = view_registry_create(registry, surface_id, toplevel_id);
    if (!id.valid()) {
        return ViewId{};
    }
    View* view = view_registry_find(registry, id);
    if (view == nullptr) {
        view_registry_destroy(registry, id);
        return ViewId{};
    }
    view->title.assign(title.data(), title.size());
    view->app_id.assign(app_id.data(), app_id.size());
    view->mapped = true;
    if (preferred_size.x > 0.0 && preferred_size.y > 0.0) {
        view->preferred_size = preferred_size;
    } else {
        view->preferred_size = Vec2{800.0, 600.0};
    }
    view->target_box = Rect{0.0, 0.0, view->preferred_size.x, view->preferred_size.y};
    view->world_box = view->target_box;
    view->visual_box = view->target_box;
    focus_on_map(*ws, registry, seat, id);
    return id;
}

bool view_unmap(WorkspacePool& pool, ViewRegistry& registry, Seat& seat,
                uint64_t surface_id) {
    const View* found = view_registry_find_by_surface(registry, surface_id);
    if (found == nullptr) {
        return false;
    }
    const ViewId id = found->id;
    for (std::size_t i = 0; i < kWorkspaceCount; ++i) {
        Workspace& ws = pool.workspaces[i];
        if (std::find(ws.views.begin(), ws.views.end(), id) != ws.views.end()) {
            focus_remove(ws, registry, seat, id);
            break;
        }
    }
    if (view_registry_find(registry, id) != nullptr) {
        view_registry_destroy(registry, id);
    }
    return true;
}

bool view_raise(Workspace& workspace, const ViewRegistry& registry, ViewId id) {
    if (!id.valid()) {
        return false;
    }
    ZOrder zorder;
    for (ViewId candidate : workspace.views) {
        const View* view = view_registry_find(registry, candidate);
        if (view != nullptr) {
            zorder_add(zorder, candidate, view->floating);
        }
    }
    if (!zorder_raise(zorder, id)) {
        return false;
    }
    workspace.views = zorder_ids(zorder);
    return true;
}

bool view_click(Workspace& workspace, ViewRegistry& registry, Seat& seat, ViewId id) {
    if (!focus_view(workspace, registry, seat, id)) {
        return false;
    }
    return view_raise(workspace, registry, id);
}

} // namespace wm

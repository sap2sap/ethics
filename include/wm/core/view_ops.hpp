#pragma once
#include <cstdint>
#include <string_view>
#include "wm/core/output.hpp"
#include "wm/core/seat.hpp"
#include "wm/core/view.hpp"
#include "wm/core/view_registry.hpp"
#include "wm/core/workspace.hpp"
namespace wm {
ViewId view_map(WorkspacePool& pool, ViewRegistry& registry, Seat& seat,
                OutputRegistry& outputs, uint64_t surface_id, uint64_t toplevel_id,
                std::string_view title, std::string_view app_id, Vec2 preferred_size);
bool view_unmap(WorkspacePool& pool, ViewRegistry& registry, Seat& seat, uint64_t surface_id);
bool view_raise(Workspace& workspace, const ViewRegistry& registry, ViewId id);
bool view_click(Workspace& workspace, ViewRegistry& registry, Seat& seat, ViewId id);
}

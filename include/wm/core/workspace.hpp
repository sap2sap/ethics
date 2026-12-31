#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

#include "wm/core/types.hpp"

namespace wm {

constexpr uint32_t kWorkspaceMin = 1;
constexpr uint32_t kWorkspaceMax = 10;
constexpr std::size_t kWorkspaceCount = kWorkspaceMax - kWorkspaceMin + 1;

struct CameraState {
    Vec2 offset;
    double zoom = 1.0;

    constexpr bool operator==(const CameraState&) const = default;
};

struct LayoutState {
};

struct Workspace {
    uint32_t number = kWorkspaceMin;
    std::vector<ViewId> views;
    std::vector<ViewId> focus_stack;
    CameraState camera;
    LayoutState layout;
};

struct WorkspacePool {
    std::array<Workspace, kWorkspaceCount> workspaces;

    WorkspacePool() {
        for (std::size_t i = 0; i < kWorkspaceCount; ++i) {
            workspaces[i].number = kWorkspaceMin + static_cast<uint32_t>(i);
        }
    }
};

constexpr bool workspace_number_valid(uint32_t number) {
    return number >= kWorkspaceMin && number <= kWorkspaceMax;
}

inline Workspace* workspace_pool_get(WorkspacePool& pool, uint32_t number) {
    if (!workspace_number_valid(number)) {
        return nullptr;
    }
    return &pool.workspaces[number - kWorkspaceMin];
}

inline const Workspace* workspace_pool_get(const WorkspacePool& pool, uint32_t number) {
    if (!workspace_number_valid(number)) {
        return nullptr;
    }
    return &pool.workspaces[number - kWorkspaceMin];
}

} // namespace wm

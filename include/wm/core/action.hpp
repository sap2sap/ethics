#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

#include "wm/core/output.hpp"
#include "wm/core/seat.hpp"
#include "wm/core/view_registry.hpp"
#include "wm/core/workspace.hpp"
#include "wm/core/workspace_ops.hpp"

namespace wm {

enum class Action : uint8_t {
    None = 0,
    Spawn,
    Exit,
    Close,
    FocusNext,
    FocusPrev,
    FocusDir,
    SwapDir,
    Move,
    Resize,
    SwapSplit,
    Workspace,
    MoveToWorkspace,
    Layout,
    ToggleLayout,
    Maximize,
    ToggleFloating,
    Zoom,
    Pan,
};

enum class Direction : uint8_t { None = 0, Left, Right, Up, Down };
enum class ZoomDir : uint8_t { None = 0, In, Out, Reset };

struct ActionArgs {
    Direction dir = Direction::None;
    double dx = 0.0;
    double dy = 0.0;
    uint32_t workspace = 0;
    uint32_t workspace2 = 0;
    std::string kind;
    std::string kind2;
    ZoomDir zoom = ZoomDir::None;
    std::vector<std::string> argv;
};

struct ParsedAction {
    Action action = Action::None;
    ActionArgs args;
};

bool parse_action(std::string_view text, ParsedAction& out);
bool parse_action(std::string_view text, ParsedAction& out, std::string& error);

struct ActionContext {
    OutputRegistry* outputs = nullptr;
    WorkspacePool* workspaces = nullptr;
    ViewRegistry* views = nullptr;
    Seat* seat = nullptr;

    std::function<void()> request_exit;
    std::function<bool(const std::vector<std::string>&)> spawn;
    std::function<bool(ViewId)> close_view;
    std::function<bool(Direction)> focus_dir;
    std::function<bool(Direction)> swap_dir;
    std::function<bool(double, double)> move_view;
    std::function<bool(double, double)> resize_view;
    std::function<bool()> swap_split;
    std::function<bool(std::string_view)> set_layout;
    std::function<bool(std::string_view, std::string_view)> toggle_layout;
    std::function<bool(ZoomDir)> camera_zoom;
    std::function<bool(Direction)> camera_pan;
};

bool dispatch_action(Action action, const ActionArgs& args, ActionContext& ctx);

} // namespace wm

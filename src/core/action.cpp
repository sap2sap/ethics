#include "wm/core/action.hpp"

#include <cerrno>
#include <cmath>
#include <cstdlib>
#include <string>
#include <string_view>
#include <vector>

#include "wm/core/focus.hpp"
#include "wm/core/view.hpp"

namespace wm {

namespace {

bool is_space(char c) {
    return c == ' ' || c == '\t';
}

std::vector<std::string_view> split_tokens(std::string_view text) {
    std::vector<std::string_view> tokens;
    std::size_t i = 0;
    while (i < text.size()) {
        while (i < text.size() && is_space(text[i])) {
            ++i;
        }
        if (i >= text.size()) {
            break;
        }
        const std::size_t start = i;
        while (i < text.size() && !is_space(text[i])) {
            ++i;
        }
        tokens.push_back(text.substr(start, i - start));
    }
    return tokens;
}

bool parse_direction(std::string_view token, Direction& out) {
    if (token == "l") {
        out = Direction::Left;
    } else if (token == "r") {
        out = Direction::Right;
    } else if (token == "u") {
        out = Direction::Up;
    } else if (token == "d") {
        out = Direction::Down;
    } else {
        return false;
    }
    return true;
}

bool parse_pan_direction(std::string_view token, Direction& out) {
    if (token == "LEFT") {
        out = Direction::Left;
    } else if (token == "RIGHT") {
        out = Direction::Right;
    } else if (token == "UP") {
        out = Direction::Up;
    } else if (token == "DOWN") {
        out = Direction::Down;
    } else {
        return false;
    }
    return true;
}

bool parse_number(std::string_view token, double& out) {
    if (token.empty()) {
        return false;
    }
    std::string buf(token);
    char* end = nullptr;
    errno = 0;
    const double value = std::strtod(buf.c_str(), &end);
    if (end != buf.c_str() + buf.size()) {
        return false;
    }
    if (!std::isfinite(value)) {
        return false;
    }
    out = value;
    return true;
}

bool parse_workspace_arg(std::string_view token, uint32_t& out) {
    if (token.empty()) {
        return false;
    }
    for (char c : token) {
        if (c < '0' || c > '9') {
            return false;
        }
    }
    errno = 0;
    std::string buf(token);
    char* end = nullptr;
    const unsigned long value = std::strtoul(buf.c_str(), &end, 10);
    if (errno != 0 || end != buf.c_str() + buf.size()) {
        return false;
    }
    if (value > kWorkspaceMax) {
        return false;
    }
    const uint32_t number = static_cast<uint32_t>(value);
    if (!workspace_number_valid(number)) {
        return false;
    }
    out = number;
    return true;
}

bool parse_action_into(std::string_view text, ParsedAction& out, std::string& error) {
    const std::vector<std::string_view> tokens = split_tokens(text);
    if (tokens.empty()) {
        error = "empty action string";
        return false;
    }
    const std::string_view name = tokens[0];
    const std::size_t argc = tokens.size() - 1;
    ParsedAction parsed;

    const auto wrong_argc = [&](std::size_t expected) {
        error = "action '" + std::string(name) + "' expects " + std::to_string(expected) +
                (expected == 1 ? " argument, got " : " arguments, got ") + std::to_string(argc);
        return false;
    };
    const auto bad_arg = [&](std::size_t index, const char* what) {
        error = "invalid " + std::string(what) + " '" + std::string(tokens[index]) +
                "' for action '" + std::string(name) + "'";
        return false;
    };

    if (name == "spawn") {
        parsed.action = Action::Spawn;
        for (std::size_t t = 1; t < tokens.size(); ++t) {
            parsed.args.argv.emplace_back(tokens[t]);
        }
        if (parsed.args.argv.empty()) {
            error = "action 'spawn' requires a command";
            return false;
        }
    } else if (name == "exit") {
        if (tokens.size() != 1) {
            return wrong_argc(0);
        }
        parsed.action = Action::Exit;
    } else if (name == "close") {
        if (tokens.size() != 1) {
            return wrong_argc(0);
        }
        parsed.action = Action::Close;
    } else if (name == "focus") {
        if (tokens.size() != 2) {
            return wrong_argc(1);
        }
        if (tokens[1] == "next") {
            parsed.action = Action::FocusNext;
        } else if (tokens[1] == "prev") {
            parsed.action = Action::FocusPrev;
        } else {
            Direction dir = Direction::None;
            if (!parse_direction(tokens[1], dir)) {
                return bad_arg(1, "focus target");
            }
            parsed.action = Action::FocusDir;
            parsed.args.dir = dir;
        }
    } else if (name == "swap") {
        if (tokens.size() != 2) {
            return wrong_argc(1);
        }
        Direction dir = Direction::None;
        if (!parse_direction(tokens[1], dir)) {
            return bad_arg(1, "direction");
        }
        parsed.action = Action::SwapDir;
        parsed.args.dir = dir;
    } else if (name == "move" || name == "resize") {
        if (tokens.size() != 3) {
            return wrong_argc(2);
        }
        double dx = 0.0;
        double dy = 0.0;
        if (!parse_number(tokens[1], dx)) {
            return bad_arg(1, "number");
        }
        if (!parse_number(tokens[2], dy)) {
            return bad_arg(2, "number");
        }
        parsed.action = name == "move" ? Action::Move : Action::Resize;
        parsed.args.dx = dx;
        parsed.args.dy = dy;
    } else if (name == "swap_split") {
        if (tokens.size() != 1) {
            return wrong_argc(0);
        }
        parsed.action = Action::SwapSplit;
    } else if (name == "workspace" || name == "move_to_workspace") {
        if (tokens.size() != 2) {
            return wrong_argc(1);
        }
        uint32_t number = 0;
        if (!parse_workspace_arg(tokens[1], number)) {
            error = "invalid workspace number '" + std::string(tokens[1]) +
                    "' for action '" + std::string(name) + "' (expected 1.." +
                    std::to_string(kWorkspaceMax) + ")";
            return false;
        }
        parsed.action = name == "workspace" ? Action::Workspace : Action::MoveToWorkspace;
        parsed.args.workspace = number;
    } else if (name == "layout") {
        if (tokens.size() != 2) {
            return wrong_argc(1);
        }
        parsed.action = Action::Layout;
        parsed.args.kind = std::string(tokens[1]);
    } else if (name == "toggle_layout") {
        if (tokens.size() != 3) {
            return wrong_argc(2);
        }
        parsed.action = Action::ToggleLayout;
        parsed.args.kind = std::string(tokens[1]);
        parsed.args.kind2 = std::string(tokens[2]);
    } else if (name == "maximize") {
        if (tokens.size() != 1) {
            return wrong_argc(0);
        }
        parsed.action = Action::Maximize;
    } else if (name == "toggle_floating") {
        if (tokens.size() != 1) {
            return wrong_argc(0);
        }
        parsed.action = Action::ToggleFloating;
    } else if (name == "zoom") {
        if (tokens.size() != 2) {
            return wrong_argc(1);
        }
        if (tokens[1] == "in") {
            parsed.action = Action::Zoom;
            parsed.args.zoom = ZoomDir::In;
        } else if (tokens[1] == "out") {
            parsed.action = Action::Zoom;
            parsed.args.zoom = ZoomDir::Out;
        } else if (tokens[1] == "reset") {
            parsed.action = Action::Zoom;
            parsed.args.zoom = ZoomDir::Reset;
        } else {
            return bad_arg(1, "zoom direction (expected in|out|reset)");
        }
    } else if (name == "pan") {
        if (tokens.size() != 2) {
            return wrong_argc(1);
        }
        Direction dir = Direction::None;
        if (!parse_pan_direction(tokens[1], dir)) {
            return bad_arg(1, "pan direction (expected LEFT|RIGHT|UP|DOWN)");
        }
        parsed.action = Action::Pan;
        parsed.args.dir = dir;
    } else {
        error = "unknown action '" + std::string(name) + "'";
        return false;
    }

    out = std::move(parsed);
    return true;
}

bool focused_workspace(ActionContext& ctx, Workspace*& ws) {
    if (!ctx.outputs || !ctx.workspaces || !ctx.views || !ctx.seat) {
        return false;
    }
    const WmOutputId focused = output_focused(*ctx.outputs);
    if (focused == 0) {
        return false;
    }
    const uint32_t number = output_active_workspace(*ctx.outputs, focused);
    Workspace* current = workspace_pool_get(*ctx.workspaces, number);
    if (!current) {
        return false;
    }
    ws = current;
    return true;
}

bool has_core(const ActionContext& ctx) {
    return ctx.workspaces && ctx.views && ctx.seat;
}

} // namespace

bool parse_action(std::string_view text, ParsedAction& out) {
    std::string error;
    return parse_action(text, out, error);
}

bool parse_action(std::string_view text, ParsedAction& out, std::string& error) {
    ParsedAction parsed;
    error.clear();
    if (!parse_action_into(text, parsed, error)) {
        out = ParsedAction{};
        return false;
    }
    out = std::move(parsed);
    return true;
}

bool dispatch_action(Action action, const ActionArgs& args, ActionContext& ctx) {
    switch (action) {
    case Action::None:
        return false;
    case Action::Exit:
        if (!ctx.request_exit) {
            return false;
        }
        ctx.request_exit();
        return true;
    case Action::Spawn:
        if (!ctx.spawn || args.argv.empty()) {
            return false;
        }
        return ctx.spawn(args.argv);
    case Action::Workspace:
        if (!has_core(ctx) || !ctx.outputs) {
            return false;
        }
        return workspace_switch(*ctx.outputs, *ctx.workspaces, *ctx.views, *ctx.seat,
                                args.workspace);
    case Action::MoveToWorkspace: {
        if (!has_core(ctx) || !ctx.outputs) {
            return false;
        }
        Workspace* current = nullptr;
        if (!focused_workspace(ctx, current)) {
            return false;
        }
        const ViewId focused = ctx.seat->focused_view;
        if (!focused.valid() || view_registry_find(*ctx.views, focused) == nullptr) {
            return false;
        }
        return workspace_move_view(*ctx.workspaces, *ctx.views, *ctx.seat, current->number,
                                   args.workspace, focused);
    }
    case Action::FocusNext:
    case Action::FocusPrev: {
        Workspace* ws = nullptr;
        if (!focused_workspace(ctx, ws)) {
            return false;
        }
        if (action == Action::FocusNext) {
            return focus_next(*ws, *ctx.views, *ctx.seat);
        }
        return focus_prev(*ws, *ctx.views, *ctx.seat);
    }
    case Action::ToggleFloating: {
        if (!has_core(ctx)) {
            return false;
        }
        const ViewId focused = ctx.seat->focused_view;
        if (!focused.valid()) {
            return false;
        }
        View* view = view_registry_find(*ctx.views, focused);
        if (!view) {
            return false;
        }
        view->floating = !view->floating;
        return true;
    }
    case Action::Maximize: {
        if (!has_core(ctx)) {
            return false;
        }
        const ViewId focused = ctx.seat->focused_view;
        if (!focused.valid()) {
            return false;
        }
        View* view = view_registry_find(*ctx.views, focused);
        if (!view) {
            return false;
        }
        if (!view->maximized) {
            view->saved_target_box = view->target_box;
            view->maximized = true;
        } else {
            view->target_box = view->saved_target_box;
            view->maximized = false;
        }
        return true;
    }
    case Action::Close:
        if (!has_core(ctx) || !ctx.close_view) {
            return false;
        }
        if (!ctx.seat->focused_view.valid()) {
            return false;
        }
        return ctx.close_view(ctx.seat->focused_view);
    case Action::FocusDir:
        if (args.dir == Direction::None || !ctx.focus_dir) {
            return false;
        }
        return ctx.focus_dir(args.dir);
    case Action::SwapDir:
        if (args.dir == Direction::None || !ctx.swap_dir) {
            return false;
        }
        return ctx.swap_dir(args.dir);
    case Action::Move:
        if (!ctx.move_view) {
            return false;
        }
        return ctx.move_view(args.dx, args.dy);
    case Action::Resize:
        if (!ctx.resize_view) {
            return false;
        }
        return ctx.resize_view(args.dx, args.dy);
    case Action::SwapSplit:
        if (!ctx.swap_split) {
            return false;
        }
        return ctx.swap_split();
    case Action::Layout:
        if (args.kind.empty() || !ctx.set_layout) {
            return false;
        }
        return ctx.set_layout(args.kind);
    case Action::ToggleLayout:
        if (args.kind.empty() || args.kind2.empty() || !ctx.toggle_layout) {
            return false;
        }
        return ctx.toggle_layout(args.kind, args.kind2);
    case Action::Zoom:
        if (args.zoom == ZoomDir::None || !ctx.camera_zoom) {
            return false;
        }
        return ctx.camera_zoom(args.zoom);
    case Action::Pan:
        if (args.dir == Direction::None || !ctx.camera_pan) {
            return false;
        }
        return ctx.camera_pan(args.dir);
    }
    return false;
}

} // namespace wm

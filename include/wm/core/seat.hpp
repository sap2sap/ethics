#pragma once

#include <cstdint>

#include "wm/core/types.hpp"

namespace wm {

enum class GrabKind : uint8_t {
    None = 0,
    Move,
    Resize,
    Pan,
};

struct PointerFocus {
    ViewId view;
    uint64_t surface_id = 0;
    Vec2 local;

    constexpr bool valid() const { return view.valid() || surface_id != 0; }
    constexpr bool operator==(const PointerFocus&) const = default;
};

struct GrabState {
    GrabKind kind = GrabKind::None;
    ViewId target;
    Vec2 start_pointer_screen;
    Vec2 start_pointer_world;
    Rect start_box;
    double start_ratio = 0.5;

    constexpr bool active() const { return kind != GrabKind::None; }
    constexpr bool operator==(const GrabState&) const = default;
};

struct Seat {
    ViewId focused_view;
    PointerFocus pointer_focus;
    GrabState grab;

    constexpr bool has_focus() const { return focused_view.valid(); }
    constexpr bool grab_active() const { return grab.active(); }

    void focus(ViewId id) { focused_view = id; }
    void clear_focus() { focused_view = ViewId{}; }

    void set_pointer_focus(ViewId view, uint64_t surface_id, Vec2 local = {}) {
        pointer_focus = PointerFocus{view, surface_id, local};
    }
    void clear_pointer_focus() { pointer_focus = PointerFocus{}; }

    void start_move(ViewId target, Vec2 pointer_screen, Vec2 pointer_world, Rect start_box) {
        grab = GrabState{GrabKind::Move, target, pointer_screen, pointer_world, start_box, 0.5};
    }
    void start_resize(ViewId target, Vec2 pointer_screen, Vec2 pointer_world, Rect start_box,
                      double start_ratio = 0.5) {
        grab = GrabState{GrabKind::Resize, target, pointer_screen, pointer_world, start_box,
                         start_ratio};
    }
    void start_pan(Vec2 pointer_screen, Vec2 pointer_world) {
        grab = GrabState{GrabKind::Pan, ViewId{}, pointer_screen, pointer_world, Rect{}, 0.5};
    }
    void stop_grab() { grab = GrabState{}; }
};

} // namespace wm

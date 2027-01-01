#include "wm/app/server.hpp"

#include "wm/camera/camera_commands.hpp"
#include "wm/config/active.hpp"
#include "wm/core/focus.hpp"
#include "wm/core/hit_test.hpp"
#include "wm/core/output.hpp"
#include "wm/core/pointer.hpp"
#include "wm/core/view.hpp"
#include "wm/core/view_ops.hpp"
#include "wm/core/view_registry.hpp"
#include "wm/core/workspace.hpp"
#include "wm/core/zorder.hpp"
#include "wm/platform/wlroots_bridge.h"
#include "wm/render/output_target.hpp"
#include "wm/render/render_scene.hpp"
#include "wm/render/renderer.hpp"
#include "wm/util/log.hpp"

#include <cmath>
#include <cstdio>
#include <new>
#include <unordered_map>
#include <utility>

namespace {

struct ServerState {
    WlrBridge* bridge = nullptr;
    bool stop_requested = false;
    wm::OutputRegistry outputs;
    wm::WorkspacePool workspaces;
    wm::ViewRegistry views;
    wm::Seat seat;
    wm::ActionContext action_ctx;
    wm::render::Renderer renderer;
    std::unordered_map<WmOutputId, wm::render::OutputTarget> output_targets;
    bool pointer_tracked = false;
    WmOutputId pointer_output = 0;
    wm::Vec2 pointer_layout;
};

struct RendererInitTask {
    wm::render::Renderer* renderer = nullptr;
    bool ok = false;
};

ServerState* g_server = nullptr;

bool camera_focused_workspace(ServerState* state, uint32_t& workspace) {
    if (state == nullptr) {
        return false;
    }
    const WmOutputId focused = wm::output_focused(state->outputs);
    if (focused == 0) {
        return false;
    }
    const uint32_t number = wm::output_active_workspace(state->outputs, focused);
    if (!wm::workspace_number_valid(number) ||
        wm::workspace_pool_get(state->workspaces, number) == nullptr) {
        return false;
    }
    workspace = number;
    return true;
}

wm::Vec2 camera_zoom_anchor(ServerState* state, WmOutputId focused, const wm::CameraConfig& cfg) {
    wm::Vec2 center{};
    if (const wm::Output* output = wm::output_registry_find(state->outputs, focused)) {
        center = wm::Vec2{static_cast<double>(output->width) * 0.5,
                          static_cast<double>(output->height) * 0.5};
    }
    if (cfg.zoom_anchor == "center") {
        return center;
    }
    if (state->pointer_tracked && state->pointer_output == focused && focused != 0) {
        if (const wm::Output* output =
                wm::output_registry_find(state->outputs, focused)) {
            return wm::Vec2{state->pointer_layout.x - output->full_area.x,
                            state->pointer_layout.y - output->full_area.y};
        }
    }
    return center;
}

const wm::Output* pointer_output_at(ServerState* state, double x, double y,
                                    WmOutputId preferred) {
    const wm::Output* found = nullptr;
    for (const wm::Output& output : state->outputs.entries) {
        if (x < output.full_area.x ||
            x >= output.full_area.x + output.full_area.width ||
            y < output.full_area.y ||
            y >= output.full_area.y + output.full_area.height) {
            continue;
        }
        if (output.id == preferred) {
            return &output;
        }
        if (found == nullptr) {
            found = &output;
        }
    }
    return found;
}

void track_pointer(ServerState* state, double x, double y) {
    if (state == nullptr) {
        return;
    }
    const WmOutputId focused = wm::output_focused(state->outputs);
    const wm::Output* owner = pointer_output_at(state, x, y, focused);
    if (owner == nullptr) {
        state->pointer_tracked = false;
        state->pointer_output = 0;
        return;
    }
    state->pointer_tracked = true;
    state->pointer_output = owner->id;
    state->pointer_layout = wm::Vec2{x, y};
}

bool camera_apply_zoom(ServerState* state, wm::ZoomDir dir) {
    uint32_t number = 0;
    if (!camera_focused_workspace(state, number)) {
        return false;
    }
    const std::shared_ptr<const wm::Config> cfg = wm::config_active();
    if (!cfg) {
        return false;
    }
    const WmOutputId focused = wm::output_focused(state->outputs);
    const wm::Vec2 anchor = camera_zoom_anchor(state, focused, cfg->camera);
    wm::CameraState& cam = wm::workspace_camera(state->workspaces, number);
    cam = wm::camera_command_zoom(cam, cfg->camera, dir, anchor);
    return true;
}

bool camera_apply_pan(ServerState* state, wm::Direction dir) {
    uint32_t number = 0;
    if (!camera_focused_workspace(state, number)) {
        return false;
    }
    if (!wm::config_active()) {
        return false;
    }
    wm::CameraState& cam = wm::workspace_camera(state->workspaces, number);
    cam = wm::camera_command_pan(cam, dir);
    return true;
}

void renderer_init_task(void* userdata) {
    RendererInitTask* task = static_cast<RendererInitTask*>(userdata);
    if (task == nullptr || task->renderer == nullptr) {
        return;
    }
    try {
        task->ok = wm::render::renderer_init(*task->renderer);
    } catch (...) {
        task->ok = false;
    }
}

void renderer_shutdown_task(void* userdata) {
    ServerState* state = static_cast<ServerState*>(userdata);
    if (state == nullptr) {
        return;
    }
    try {
        wm::render::renderer_shutdown(state->renderer);
    } catch (...) {
    }
}

void server_pre_destroy(void* userdata) {
    ServerState* state = static_cast<ServerState*>(userdata);
    try {
        if (state != nullptr) {
            if (state->bridge != nullptr &&
                !wlr_bridge_run_in_gl(state->bridge, renderer_shutdown_task,
                                      state)) {
                LOG_W("server", "pre-destroy: failed to run renderer shutdown in GL context");
            }
            state->bridge = nullptr;
        }
        LOG_I("server", "pre-destroy hook: releasing c++ resources before bridge teardown");
    } catch (...) {
        if (state != nullptr) {
            state->bridge = nullptr;
        }
    }
}

void configure_view(ServerState* state, const wm::View& view, bool activated) {
    if (state == nullptr || state->bridge == nullptr) {
        return;
    }
    const double w = view.target_box.w > 0.0
                         ? view.target_box.w
                         : (view.preferred_size.x > 0.0 ? view.preferred_size.x : 800.0);
    const double h = view.target_box.h > 0.0
                         ? view.target_box.h
                         : (view.preferred_size.y > 0.0 ? view.preferred_size.y : 600.0);
    const uint64_t toplevel_id =
        view.toplevel_id != 0 ? view.toplevel_id : view.surface_id;
    if (toplevel_id == 0) {
        return;
    }
    if (!wlr_bridge_toplevel_configure(state->bridge, toplevel_id,
                                       static_cast<uint32_t>(w),
                                       static_cast<uint32_t>(h), activated,
                                       !view.floating)) {
        LOG_T("server", "configure failed toplevel=%llu",
              static_cast<unsigned long long>(toplevel_id));
        return;
    }
    LOG_D("server",
          "toplevel_configure id=%llu width=%u height=%u activated=%d tiled=%d",
          static_cast<unsigned long long>(toplevel_id),
          static_cast<unsigned int>(w), static_cast<unsigned int>(h),
          activated ? 1 : 0, view.floating ? 0 : 1);
}

void sync_activation(ServerState* state, wm::ViewId previous_focused) {
    if (state == nullptr || state->bridge == nullptr) {
        return;
    }
    if (previous_focused.valid()) {
        if (const wm::View* previous =
                wm::view_registry_find(state->views, previous_focused)) {
            configure_view(state, *previous, false);
        }
    }
    const wm::ViewId current = state->seat.focused_view;
    if (current.valid()) {
        if (const wm::View* focused =
                wm::view_registry_find(state->views, current)) {
            configure_view(state, *focused, true);
        }
    }
}

wm::HitTestResult pointer_hit_test(ServerState* state, wm::Vec2 position,
                                   wm::Workspace** out_workspace) {
    wm::HitTestResult hit{};
    if (out_workspace != nullptr) {
        *out_workspace = nullptr;
    }
    if (state == nullptr) {
        return hit;
    }
    const wm::Output* output = pointer_output_at(
        state, position.x, position.y, wm::output_focused(state->outputs));
    if (output == nullptr) {
        return hit;
    }
    wm::Workspace* workspace =
        wm::workspace_pool_get(state->workspaces, output->active_workspace);
    if (workspace == nullptr) {
        return hit;
    }
    const wm::Vec2 screen{position.x - output->full_area.x,
                          position.y - output->full_area.y};
    wm::ZOrder zorder;
    for (wm::ViewId id : workspace->views) {
        if (const wm::View* view = wm::view_registry_find(state->views, id)) {
            wm::zorder_add(zorder, id, view->floating);
        }
    }
    hit = wm::hit_test(state->views, zorder, workspace->camera, screen);
    if (out_workspace != nullptr) {
        *out_workspace = workspace;
    }
    return hit;
}

void dispatch_pointer_button(ServerState* state, const WmPointerButtonEvent* event) {
    if (state == nullptr || event == nullptr) {
        return;
    }
    wm::Workspace* hit_workspace = nullptr;
    const wm::HitTestResult hit =
        pointer_hit_test(state, wm::Vec2{event->x, event->y}, &hit_workspace);
    if (event->pressed && hit.hit && hit_workspace != nullptr) {
        const std::shared_ptr<const wm::Config> cfg = wm::config_active();
        const wm::FollowMouse follow =
            cfg ? wm::parse_follow_mouse(cfg->input.follow_mouse) : wm::FollowMouse::Normal;
        if (wm::pointer_focus_on_click(follow)) {
            const wm::ViewId previous = state->seat.focused_view;
            if (wm::view_click(*hit_workspace, state->views, state->seat, hit.view_id) &&
                state->seat.focused_view != previous) {
                sync_activation(state, previous);
            }
        }
    }
    if (state->bridge == nullptr) {
        return;
    }
    const uint64_t surface_id = state->seat.pointer_focus.valid()
                                    ? state->seat.pointer_focus.surface_id
                                    : hit.surface_id;
    if (surface_id != 0) {
        wlr_bridge_seat_pointer_button(state->bridge, surface_id, event->time_msec,
                                       event->button, event->pressed);
    }
}

void dispatch_pointer_motion(ServerState* state, const WmPointerMotionEvent* event) {
    if (state == nullptr || event == nullptr) {
        return;
    }
    const std::shared_ptr<const wm::Config> cfg = wm::config_active();
    const wm::FollowMouse follow =
        cfg ? wm::parse_follow_mouse(cfg->input.follow_mouse) : wm::FollowMouse::Normal;
    const double sensitivity = cfg ? cfg->input.sensitivity : 1.0;

    const wm::Vec2 raw{event->x, event->y};
    const wm::Vec2 delta{event->dx, event->dy};
    wm::Vec2 position = raw;
    if (delta.x != 0.0 || delta.y != 0.0) {
        const wm::Vec2 adjusted = wm::pointer_apply_sensitivity(raw, delta, sensitivity);
        if (adjusted != raw && state->bridge != nullptr &&
            wlr_bridge_cursor_warp(state->bridge, adjusted.x, adjusted.y)) {
            position = adjusted;
        }
    }
    track_pointer(state, position.x, position.y);

    if (state->bridge == nullptr) {
        return;
    }

    wm::Workspace* hit_workspace = nullptr;
    const wm::HitTestResult hit = pointer_hit_test(state, position, &hit_workspace);

    const wm::PointerTransition transition =
        wm::pointer_update_hover(state->seat.pointer_focus, hit);
    switch (transition.kind) {
    case wm::PointerTransitionKind::Enter:
        if (wlr_bridge_seat_pointer_enter(state->bridge, transition.focus.surface_id,
                                          transition.focus.local.x,
                                          transition.focus.local.y)) {
            state->seat.set_pointer_focus(transition.focus.view,
                                          transition.focus.surface_id,
                                          transition.focus.local);
        }
        break;
    case wm::PointerTransitionKind::Motion:
        if (wlr_bridge_seat_pointer_motion(state->bridge,
                                           transition.focus.surface_id, event->time_msec,
                                           transition.focus.local.x,
                                           transition.focus.local.y)) {
            state->seat.set_pointer_focus(transition.focus.view,
                                          transition.focus.surface_id,
                                          transition.focus.local);
        } else {
            state->seat.clear_pointer_focus();
        }
        break;
    case wm::PointerTransitionKind::Leave:
        wlr_bridge_seat_pointer_leave(state->bridge);
        state->seat.clear_pointer_focus();
        break;
    case wm::PointerTransitionKind::None:
        break;
    }

    if (hit.hit && hit_workspace != nullptr && wm::pointer_focus_on_hover(follow)) {
        const wm::ViewId previous = state->seat.focused_view;
        if (wm::focus_view(*hit_workspace, state->views, state->seat, hit.view_id) &&
            state->seat.focused_view != previous) {
            sync_activation(state, previous);
        }
    }
}

void raw_output_size(uint32_t effective_width, uint32_t effective_height,
                     float scale, uint32_t transform, uint32_t& raw_width,
                     uint32_t& raw_height) {
    const double s = scale > 0.0f && std::isfinite(scale) ? scale : 1.0;
    long tw = std::lround(static_cast<double>(effective_width) * s);
    long th = std::lround(static_cast<double>(effective_height) * s);
    if (tw < 1) {
        tw = 1;
    }
    if (th < 1) {
        th = 1;
    }
    if ((transform & 1u) != 0) {
        std::swap(tw, th);
    }
    raw_width = static_cast<uint32_t>(tw);
    raw_height = static_cast<uint32_t>(th);
}

void handle_output_frame(ServerState* state, WmOutputId id,
                         const WmOutputEvent* event) {
    if (state == nullptr || state->bridge == nullptr) {
        return;
    }
    LOG_T("event", "output_frame id=%llu name=%s",
          static_cast<unsigned long long>(id),
          event != nullptr ? event->name : "<null>");

    if (event != nullptr) {
        if (wm::Output* tracked = wm::output_registry_find(state->outputs, id)) {
            tracked->full_area.x = static_cast<double>(event->x);
            tracked->full_area.y = static_cast<double>(event->y);
        }
    }

    WmOutputInfo info{};
    const bool have_info =
        wlr_bridge_output_get_info(state->bridge, id, &info) &&
        info.width != 0 && info.height != 0;
    if (have_info) {
        const WmOutputId output = info.id != 0 ? info.id : id;
        auto it = state->output_targets.find(id);
        if (it == state->output_targets.end()) {
            it = state->output_targets.emplace(id, wm::render::OutputTarget{})
                     .first;
        }
        wm::render::OutputTarget& target = it->second;
        if (!wm::render::output_target_matches(
                target, output, info.width, info.height, info.scale,
                info.transform)) {
            wm::render::output_target_invalidate(target);
            if (!wm::render::output_target_ensure(
                    target, output, info.width, info.height, info.scale,
                    info.transform)) {
                LOG_T("render",
                      "output target updated id=%llu %ux%u scale=%.2f transform=%u",
                      static_cast<unsigned long long>(output),
                      static_cast<unsigned int>(info.width),
                      static_cast<unsigned int>(info.height), info.scale,
                      static_cast<unsigned int>(info.transform));
            }
        }
    } else {
        LOG_T("event", "output_frame info unavailable id=%llu",
              static_cast<unsigned long long>(id));
        auto it = state->output_targets.find(id);
        if (it != state->output_targets.end()) {
            wm::render::output_target_invalidate(it->second);
        }
    }

    const WmOutputId registry_id = info.id != 0 ? info.id : id;
    if (const wm::Output* output =
            wm::output_registry_find(state->outputs, registry_id)) {
        wm::render::RenderScene scene;
        const uint32_t effective_width = have_info ? info.width : output->width;
        const uint32_t effective_height = have_info ? info.height : output->height;
        scene.scale = have_info ? info.scale : output->scale;
        if (!(scene.scale > 0.0f)) {
            scene.scale = 1.0f;
        }
        scene.transform = have_info ? info.transform : output->transform;
        raw_output_size(effective_width, effective_height, scene.scale,
                        scene.transform, scene.width, scene.height);
        if (const wm::Workspace* ws =
                wm::workspace_pool_get(state->workspaces, output->active_workspace)) {
            scene.camera = ws->camera;
            int z = 0;
            for (wm::ViewId view_id : ws->views) {
                const wm::View* view =
                    wm::view_registry_find(state->views, view_id);
                if (view == nullptr || !view->mapped) {
                    continue;
                }
                wm::render::RenderWindow window;
                window.surface_id = view->surface_id;
                window.world_box = view->world_box;
                window.z = z++;
                window.opacity = 1.0f;
                scene.windows.push_back(window);
            }
        }
        wm::render::renderer_set_scene(state->renderer, id, scene);
    } else {
        wm::render::renderer_clear_scene(state->renderer, id);
    }

    if (!wlr_bridge_render_frame(state->bridge, id,
                                 wm::render::renderer_draw_callback,
                                 &state->renderer)) {
        LOG_T("render", "output frame draw failed id=%llu",
              static_cast<unsigned long long>(id));
    }
    if (!wlr_bridge_output_schedule_frame(state->bridge, id)) {
        LOG_T("event", "output_frame schedule failed id=%llu",
              static_cast<unsigned long long>(id));
    }
}

void dispatch_output_event(const char* name, uint64_t id, const void* payload) {
    const auto* event = static_cast<const WmOutputEvent*>(payload);
    if (event == nullptr) {
        LOG_D("event", "%s id=%llu payload=null", name,
              static_cast<unsigned long long>(id));
        return;
    }
    LOG_D("event", "%s id=%llu name=%s %dx%d+%d+%d scale=%d transform=%u", name,
          static_cast<unsigned long long>(event->id), event->name,
          static_cast<int>(event->width), static_cast<int>(event->height),
          event->x, event->y, event->scale, event->transform);
}

void dispatch_surface_event(const char* name, uint64_t id, const void* payload) {
    const auto* event = static_cast<const WmSurfaceEvent*>(payload);
    if (event == nullptr) {
        LOG_D("event", "%s id=%llu payload=null", name,
              static_cast<unsigned long long>(id));
        return;
    }
    LOG_D("event", "%s id=%llu surface=%llu parent=%llu", name,
          static_cast<unsigned long long>(id),
          static_cast<unsigned long long>(event->surface_id),
          static_cast<unsigned long long>(event->parent_id));
}

void server_event_cb(void* userdata, uint32_t type, uint64_t id, const void* payload) {
    ServerState* state = static_cast<ServerState*>(userdata);
    try {
    switch (static_cast<WmEventType>(type)) {
    case WM_EVENT_NONE:
        LOG_D("event", "none id=%llu", static_cast<unsigned long long>(id));
        break;
    case WM_EVENT_OUTPUT_ADDED: {
        const auto* event = static_cast<const WmOutputEvent*>(payload);
        dispatch_output_event("output_added", id, payload);
        if (state == nullptr) {
            break;
        }
        WmOutputInfo info{};
        if (!wlr_bridge_output_get_info(state->bridge, id, &info)) {
            if (event == nullptr) {
                break;
            }
            info.id = event->id != 0 ? event->id : id;
            std::snprintf(info.name, sizeof(info.name), "%s", event->name);
            info.width = event->width;
            info.height = event->height;
            info.scale = event->scale > 0 ? static_cast<float>(event->scale) : 1.0f;
            info.transform = event->transform;
        }
        wm::output_registry_upsert(state->outputs, info);
        if (wm::Output* registered =
                wm::output_registry_find(state->outputs, info.id != 0 ? info.id : id)) {
            if (event != nullptr) {
                registered->full_area.x = static_cast<double>(event->x);
                registered->full_area.y = static_cast<double>(event->y);
            }
        }
        if (!wlr_bridge_output_schedule_frame(state->bridge, id)) {
            LOG_T("event", "output_added schedule failed id=%llu",
                  static_cast<unsigned long long>(id));
        }
        break;
    }
    case WM_EVENT_OUTPUT_REMOVED:
        dispatch_output_event("output_removed", id, payload);
        if (state != nullptr) {
            wm::output_registry_remove(state->outputs, id);
            if (state->pointer_output == id) {
                state->pointer_tracked = false;
                state->pointer_output = 0;
            }
            auto it = state->output_targets.find(id);
            if (it != state->output_targets.end()) {
                wm::render::output_target_invalidate(it->second);
                state->output_targets.erase(it);
            }
            wm::render::renderer_clear_scene(state->renderer, id);
        }
        break;
    case WM_EVENT_OUTPUT_FRAME: {
        const auto* event = static_cast<const WmOutputEvent*>(payload);
        handle_output_frame(state, id, event);
        break;
    }
    case WM_EVENT_SURFACE_MAP: {
        dispatch_surface_event("surface_map", id, payload);
        const auto* event = static_cast<const WmSurfaceEvent*>(payload);
        if (state == nullptr || state->bridge == nullptr || event == nullptr ||
            event->surface_id == 0 ||
            wm::view_registry_find_by_surface(state->views, event->surface_id) != nullptr) {
            break;
        }
        WmToplevelInfo info{};
        if (!wlr_bridge_toplevel_get_info(state->bridge, event->surface_id, &info)) {
            LOG_D("event", "surface_map ignored non-toplevel surface=%llu",
                  static_cast<unsigned long long>(event->surface_id));
            break;
        }
        const wm::ViewId previous = state->seat.focused_view;
        const wm::ViewId mapped = wm::view_map(
            state->workspaces, state->views, state->seat, state->outputs,
            event->surface_id, event->surface_id, info.title, info.app_id,
            wm::Vec2{info.width > 0 ? static_cast<double>(info.width) : 0.0,
                     info.height > 0 ? static_cast<double>(info.height) : 0.0});
        if (mapped.valid()) {
            sync_activation(state, previous);
            LOG_D("event", "view_map surface=%llu view=%llu title=%s app_id=%s %ux%u",
                  static_cast<unsigned long long>(event->surface_id),
                  static_cast<unsigned long long>(mapped.value), info.title,
                  info.app_id, static_cast<unsigned int>(info.width),
                  static_cast<unsigned int>(info.height));
        } else {
            LOG_D("event", "view_map rejected surface=%llu",
                  static_cast<unsigned long long>(event->surface_id));
        }
        break;
    }
    case WM_EVENT_SURFACE_UNMAP: {
        dispatch_surface_event("surface_unmap", id, payload);
        const auto* event = static_cast<const WmSurfaceEvent*>(payload);
        if (state == nullptr || event == nullptr ||
            wm::view_registry_find_by_surface(state->views, event->surface_id) == nullptr) {
            break;
        }
        const wm::ViewId previous = state->seat.focused_view;
        const bool removed = wm::view_unmap(state->workspaces, state->views,
                                            state->seat, event->surface_id);
        if (removed) {
            if (state->seat.focused_view != previous) {
                sync_activation(state, previous);
            }
            LOG_D("event", "view_unmap surface=%llu",
                  static_cast<unsigned long long>(event->surface_id));
        }
        break;
    }
    case WM_EVENT_SURFACE_DESTROY: {
        dispatch_surface_event("surface_destroy", id, payload);
        const auto* event = static_cast<const WmSurfaceEvent*>(payload);
        if (state == nullptr || event == nullptr ||
            wm::view_registry_find_by_surface(state->views, event->surface_id) == nullptr) {
            break;
        }
        const wm::ViewId previous = state->seat.focused_view;
        const bool removed = wm::view_unmap(state->workspaces, state->views,
                                            state->seat, event->surface_id);
        if (removed) {
            if (state->seat.focused_view != previous) {
                sync_activation(state, previous);
            }
            LOG_D("event", "view_destroy surface=%llu",
                  static_cast<unsigned long long>(event->surface_id));
        }
        break;
    }
    case WM_EVENT_SURFACE_COMMIT:
        dispatch_surface_event("surface_commit", id, payload);
        break;
    case WM_EVENT_KEY: {
        const auto* event = static_cast<const WmKeyEvent*>(payload);
        if (event == nullptr) {
            LOG_D("event", "key id=%llu payload=null", static_cast<unsigned long long>(id));
            break;
        }
        LOG_D("event", "key time=%u keycode=%u keysym=%u modifiers=%u pressed=%d",
              event->time_msec, event->keycode, event->keysym, event->modifiers,
              event->pressed ? 1 : 0);
        break;
    }
    case WM_EVENT_KEY_MODIFIERS: {
        const auto* event = static_cast<const WmModifiersEvent*>(payload);
        if (event == nullptr) {
            LOG_D("event", "key_modifiers id=%llu payload=null",
                  static_cast<unsigned long long>(id));
            break;
        }
        LOG_D("event", "key_modifiers time=%u modifiers=%u",
              event->time_msec, event->modifiers);
        break;
    }
    case WM_EVENT_POINTER_MOTION: {
        const auto* event = static_cast<const WmPointerMotionEvent*>(payload);
        if (event == nullptr) {
            LOG_D("event", "pointer_motion id=%llu payload=null",
                  static_cast<unsigned long long>(id));
            break;
        }
        dispatch_pointer_motion(state, event);
        LOG_D("event", "pointer_motion time=%u x=%.2f y=%.2f dx=%.2f dy=%.2f",
              event->time_msec, event->x, event->y, event->dx, event->dy);
        break;
    }
    case WM_EVENT_POINTER_BUTTON: {
        const auto* event = static_cast<const WmPointerButtonEvent*>(payload);
        if (event == nullptr) {
            LOG_D("event", "pointer_button id=%llu payload=null",
                  static_cast<unsigned long long>(id));
            break;
        }
        dispatch_pointer_button(state, event);
        LOG_D("event", "pointer_button time=%u button=%u pressed=%d x=%.2f y=%.2f",
              event->time_msec, event->button, event->pressed ? 1 : 0,
              event->x, event->y);
        break;
    }
    case WM_EVENT_POINTER_AXIS: {
        const auto* event = static_cast<const WmPointerAxisEvent*>(payload);
        if (event == nullptr) {
            LOG_D("event", "pointer_axis id=%llu payload=null",
                  static_cast<unsigned long long>(id));
            break;
        }
        LOG_D("event", "pointer_axis time=%u axis=%u value=%.2f x=%.2f y=%.2f",
              event->time_msec, event->axis, event->value, event->x, event->y);
        break;
    }
    case WM_EVENT_TOPLEVEL_MOVE: {
        const auto* event = static_cast<const WmToplevelMoveEvent*>(payload);
        if (event == nullptr) {
            LOG_D("event", "toplevel_move id=%llu payload=null",
                  static_cast<unsigned long long>(id));
            break;
        }
        LOG_D("event", "toplevel_move id=%llu toplevel=%llu serial=%u",
              static_cast<unsigned long long>(id),
              static_cast<unsigned long long>(event->toplevel_id), event->serial);
        break;
    }
    case WM_EVENT_TOPLEVEL_RESIZE: {
        const auto* event = static_cast<const WmToplevelResizeEvent*>(payload);
        if (event == nullptr) {
            LOG_D("event", "toplevel_resize id=%llu payload=null",
                  static_cast<unsigned long long>(id));
            break;
        }
        LOG_D("event", "toplevel_resize id=%llu toplevel=%llu serial=%u edges=%u",
              static_cast<unsigned long long>(id),
              static_cast<unsigned long long>(event->toplevel_id), event->serial,
              event->edges);
        break;
    }
    case WM_EVENT_TOPLEVEL_MAXIMIZE: {
        const auto* event = static_cast<const WmToplevelStateEvent*>(payload);
        if (event == nullptr) {
            LOG_D("event", "toplevel_maximize id=%llu payload=null",
                  static_cast<unsigned long long>(id));
            break;
        }
        LOG_D("event", "toplevel_maximize id=%llu toplevel=%llu",
              static_cast<unsigned long long>(id),
              static_cast<unsigned long long>(event->toplevel_id));
        break;
    }
    case WM_EVENT_TOPLEVEL_FULLSCREEN: {
        const auto* event = static_cast<const WmToplevelStateEvent*>(payload);
        if (event == nullptr) {
            LOG_D("event", "toplevel_fullscreen id=%llu payload=null",
                  static_cast<unsigned long long>(id));
            break;
        }
        LOG_D("event", "toplevel_fullscreen id=%llu toplevel=%llu",
              static_cast<unsigned long long>(id),
              static_cast<unsigned long long>(event->toplevel_id));
        break;
    }
    case WM_EVENT_TOPLEVEL_MINIMIZE: {
        const auto* event = static_cast<const WmToplevelStateEvent*>(payload);
        if (event == nullptr) {
            LOG_D("event", "toplevel_minimize id=%llu payload=null",
                  static_cast<unsigned long long>(id));
            break;
        }
        LOG_D("event", "toplevel_minimize id=%llu toplevel=%llu",
              static_cast<unsigned long long>(id),
              static_cast<unsigned long long>(event->toplevel_id));
        break;
    }
    case WM_EVENT_TOPLEVEL_SET_TITLE: {
        const auto* event = static_cast<const WmToplevelTitleEvent*>(payload);
        if (event == nullptr) {
            LOG_D("event", "toplevel_set_title id=%llu payload=null",
                  static_cast<unsigned long long>(id));
            break;
        }
        LOG_D("event", "toplevel_set_title id=%llu toplevel=%llu title=%s",
              static_cast<unsigned long long>(id),
              static_cast<unsigned long long>(event->toplevel_id), event->title);
        break;
    }
    case WM_EVENT_TOPLEVEL_SET_APP_ID: {
        const auto* event = static_cast<const WmToplevelAppIdEvent*>(payload);
        if (event == nullptr) {
            LOG_D("event", "toplevel_set_app_id id=%llu payload=null",
                  static_cast<unsigned long long>(id));
            break;
        }
        LOG_D("event", "toplevel_set_app_id id=%llu toplevel=%llu app_id=%s",
              static_cast<unsigned long long>(id),
              static_cast<unsigned long long>(event->toplevel_id), event->app_id);
        break;
    }
    case WM_EVENT_XDG_POPUP_NEW: {
        const auto* event = static_cast<const WmXdgPopupEvent*>(payload);
        if (event == nullptr) {
            LOG_D("event", "xdg_popup_new id=%llu payload=null",
                  static_cast<unsigned long long>(id));
            break;
        }
        LOG_D("event", "xdg_popup_new id=%llu surface=%llu parent=%llu",
              static_cast<unsigned long long>(id),
              static_cast<unsigned long long>(event->surface_id),
              static_cast<unsigned long long>(event->parent_id));
        break;
    }
    default:
        LOG_D("event", "unknown type=%u id=%llu", type,
              static_cast<unsigned long long>(id));
        break;
    }
    } catch (...) {
    }
}

} // namespace

namespace wm {

bool server_start(const ServerOptions& options) {
    if (g_server != nullptr) {
        LOG_E("server", "server already active");
        return false;
    }

    ServerState* state = new (std::nothrow) ServerState();
    if (state == nullptr) {
        LOG_E("server", "failed to allocate server state");
        return false;
    }

    WlrBridge* bridge = wlr_bridge_create(server_event_cb, state);
    if (bridge == nullptr) {
        LOG_E("server", "failed to create wlroots bridge");
        delete state;
        return false;
    }
    state->bridge = bridge;
    wlr_bridge_set_pre_destroy_hook(bridge, server_pre_destroy, state);

    if (!options.socket_name.empty()) {
        if (!wlr_bridge_set_socket_name(bridge, options.socket_name.c_str())) {
            LOG_E("server", "failed to set socket name '%s'",
                  options.socket_name.c_str());
            wlr_bridge_destroy(bridge);
            delete state;
            return false;
        }
    }

    state->action_ctx.outputs = &state->outputs;
    state->action_ctx.workspaces = &state->workspaces;
    state->action_ctx.views = &state->views;
    state->action_ctx.seat = &state->seat;
    state->action_ctx.request_exit = []() { server_stop(); };
    state->action_ctx.camera_zoom = [state](wm::ZoomDir dir) {
        return camera_apply_zoom(state, dir);
    };
    state->action_ctx.camera_pan = [state](wm::Direction dir) {
        return camera_apply_pan(state, dir);
    };

    g_server = state;
    if (!wlr_bridge_start(bridge)) {
        LOG_E("server", "failed to start bridge");
        g_server = nullptr;
        wlr_bridge_destroy(bridge);
        delete state;
        return false;
    }

    RendererInitTask init_task;
    init_task.renderer = &state->renderer;
    if (!wlr_bridge_run_in_gl(bridge, renderer_init_task, &init_task) ||
        !init_task.ok) {
        LOG_E("server", "failed to initialize renderer");
        g_server = nullptr;
        wlr_bridge_destroy(bridge);
        state->bridge = nullptr;
        delete state;
        return false;
    }

    LOG_I("server", "server started (config=%s socket=%s)",
          options.config_path.empty() ? "<default>" : options.config_path.c_str(),
          options.socket_name.empty() ? "<auto>" : options.socket_name.c_str());
    return true;
}

int server_run() {
    if (g_server == nullptr || g_server->bridge == nullptr) {
        LOG_E("server", "server_run called without an active server");
        return 1;
    }
    if (g_server->stop_requested) {
        return 0;
    }
    const int rc = wlr_bridge_run(g_server->bridge);
    if (rc != 0) {
        LOG_E("server", "bridge run loop returned %d", rc);
    }
    return rc;
}

void server_stop() {
    if (g_server == nullptr || g_server->bridge == nullptr) {
        return;
    }
    g_server->stop_requested = true;
    wlr_bridge_terminate(g_server->bridge);
}

void server_shutdown() {
    if (g_server == nullptr) {
        return;
    }
    ServerState* state = g_server;
    g_server = nullptr;
    if (state->bridge != nullptr) {
        wlr_bridge_destroy(state->bridge);
        state->bridge = nullptr;
    }
    delete state;
    LOG_I("server", "server shut down");
}

bool server_active() {
    return g_server != nullptr && g_server->bridge != nullptr;
}

bool server_dispatch_action(const ParsedAction& action) {
    if (!server_active() || action.action == Action::None) {
        return false;
    }
    const ViewId previous = g_server->seat.focused_view;
    const bool ok = dispatch_action(action.action, action.args, g_server->action_ctx);
    if (ok && g_server->seat.focused_view != previous) {
        sync_activation(g_server, previous);
    }
    return ok;
}

bool server_dispatch_action_text(std::string_view text) {
    ParsedAction action;
    if (!parse_action(text, action)) {
        return false;
    }
    return server_dispatch_action(action);
}

} // namespace wm

#define _GNU_SOURCE

#include <errno.h>
#include <linux/input-event-codes.h>
#include <signal.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include <wayland-server-core.h>
#include <wayland-server-protocol.h>
#include <xkbcommon/xkbcommon.h>

#include "xdg-shell-server-protocol.h"

#define HOST_SEAT_VERSION 5
#define HOST_COMPOSITOR_VERSION 4
#define HOST_XDG_WM_BASE_VERSION 2
#define HOST_DEFAULT_TIMEOUT_SEC 30

struct Host;

static const struct xdg_toplevel_interface xdg_toplevel_impl;
static const struct xdg_popup_interface xdg_popup_impl;

struct FrameCallback {
    struct wl_list link;
    struct HostSurface* surface;
    struct wl_resource* resource;
};

struct HostSurface {
    int refs;
    struct Host* host;
    struct wl_resource* resource;
    struct wl_resource* xdg_surface;
    struct wl_resource* xdg_toplevel;
    struct wl_list frame_callbacks;
    struct wl_resource* pending_buffer;
    bool pending_attach;
    bool configure_sent;
    bool configure_acked;
    bool mapped;
    bool burst_sent;
};

struct HostClient {
    struct Host* host;
    struct wl_listener destroy;
};

struct Host {
    struct wl_display* display;
    struct wl_event_loop* loop;
    struct wl_event_source* timeout_source;
    struct wl_event_source* sigterm_source;
    struct wl_event_source* sigint_source;
    struct wl_listener client_created;
    struct xkb_context* xkb_context;
    struct xkb_keymap* xkb_keymap;
    char* keymap_string;
    size_t keymap_size;
    struct wl_resource* pointer;
    struct wl_resource* keyboard;
    int client_count;
    bool had_client;
};

static uint32_t host_monotonic_msec(void) {
    struct timespec ts;
    if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0) {
        return 0;
    }
    return (uint32_t)((uint64_t)ts.tv_sec * 1000u +
                      (uint64_t)ts.tv_nsec / 1000000u);
}

static void host_surface_unref(struct HostSurface* surface) {
    if (surface == NULL) {
        return;
    }
    if (surface->refs > 1) {
        surface->refs--;
        return;
    }
    free(surface);
}

static void host_frame_callback_destroy(struct wl_resource* resource) {
    struct FrameCallback* cb = wl_resource_get_user_data(resource);
    if (cb == NULL) {
        return;
    }
    wl_list_remove(&cb->link);
    free(cb);
}

static void host_frame_callback_done(struct FrameCallback* cb, uint32_t time) {
    wl_callback_send_done(cb->resource, time);
    wl_resource_destroy(cb->resource);
}

static void host_surface_handle_commit(struct HostSurface* surface);

static void host_surface_resource_destroy(struct wl_resource* resource) {
    struct HostSurface* surface = wl_resource_get_user_data(resource);
    if (surface == NULL) {
        return;
    }
    struct FrameCallback* cb;
    struct FrameCallback* tmp;
    wl_list_for_each_safe(cb, tmp, &surface->frame_callbacks, link) {
        wl_resource_destroy(cb->resource);
    }
    surface->resource = NULL;
    host_surface_unref(surface);
}

static void host_surface_destroy(struct wl_client* client,
                                 struct wl_resource* resource) {
    (void)client;
    wl_resource_destroy(resource);
}

static void host_surface_attach(struct wl_client* client,
                                struct wl_resource* resource,
                                struct wl_resource* buffer,
                                int32_t x, int32_t y) {
    (void)client;
    (void)x;
    (void)y;
    struct HostSurface* surface = wl_resource_get_user_data(resource);
    if (surface == NULL) {
        return;
    }
    surface->pending_attach = true;
    surface->pending_buffer = buffer;
}

static void host_surface_damage(struct wl_client* client,
                                struct wl_resource* resource,
                                int32_t x, int32_t y,
                                int32_t width, int32_t height) {
    (void)client;
    (void)resource;
    (void)x;
    (void)y;
    (void)width;
    (void)height;
}

static void host_surface_frame(struct wl_client* client,
                               struct wl_resource* resource,
                               uint32_t callback) {
    struct HostSurface* surface = wl_resource_get_user_data(resource);
    if (surface == NULL) {
        return;
    }
    struct wl_resource* cb_resource = wl_resource_create(
        client, &wl_callback_interface, 1, callback);
    if (cb_resource == NULL) {
        wl_client_post_no_memory(client);
        return;
    }
    struct FrameCallback* cb = calloc(1, sizeof(*cb));
    if (cb == NULL) {
        wl_resource_destroy(cb_resource);
        wl_client_post_no_memory(client);
        return;
    }
    cb->surface = surface;
    cb->resource = cb_resource;
    wl_list_insert(surface->frame_callbacks.prev, &cb->link);
    wl_resource_set_implementation(cb_resource, NULL, cb,
                                   host_frame_callback_destroy);
}

static void host_surface_set_opaque_region(struct wl_client* client,
                                           struct wl_resource* resource,
                                           struct wl_resource* region) {
    (void)client;
    (void)resource;
    (void)region;
}

static void host_surface_set_input_region(struct wl_client* client,
                                          struct wl_resource* resource,
                                          struct wl_resource* region) {
    (void)client;
    (void)resource;
    (void)region;
}

static void host_surface_commit(struct wl_client* client,
                                struct wl_resource* resource) {
    (void)client;
    struct HostSurface* surface = wl_resource_get_user_data(resource);
    if (surface == NULL) {
        return;
    }
    host_surface_handle_commit(surface);
}

static void host_surface_set_buffer_transform(struct wl_client* client,
                                              struct wl_resource* resource,
                                              int32_t transform) {
    (void)client;
    (void)resource;
    (void)transform;
}

static void host_surface_set_buffer_scale(struct wl_client* client,
                                          struct wl_resource* resource,
                                          int32_t scale) {
    (void)client;
    (void)resource;
    (void)scale;
}

static void host_surface_damage_buffer(struct wl_client* client,
                                       struct wl_resource* resource,
                                       int32_t x, int32_t y,
                                       int32_t width, int32_t height) {
    (void)client;
    (void)resource;
    (void)x;
    (void)y;
    (void)width;
    (void)height;
}

static void host_surface_offset(struct wl_client* client,
                                struct wl_resource* resource,
                                int32_t x, int32_t y) {
    (void)client;
    (void)resource;
    (void)x;
    (void)y;
}

static void host_surface_get_release(struct wl_client* client,
                                     struct wl_resource* resource,
                                     uint32_t callback) {
    (void)resource;
    struct wl_resource* cb = wl_resource_create(
        client, &wl_callback_interface, 1, callback);
    if (cb == NULL) {
        wl_client_post_no_memory(client);
        return;
    }
    wl_callback_send_done(cb, 0);
    wl_resource_destroy(cb);
}

static const struct wl_surface_interface surface_impl = {
    .destroy = host_surface_destroy,
    .attach = host_surface_attach,
    .damage = host_surface_damage,
    .frame = host_surface_frame,
    .set_opaque_region = host_surface_set_opaque_region,
    .set_input_region = host_surface_set_input_region,
    .commit = host_surface_commit,
    .set_buffer_transform = host_surface_set_buffer_transform,
    .set_buffer_scale = host_surface_set_buffer_scale,
    .damage_buffer = host_surface_damage_buffer,
    .offset = host_surface_offset,
    .get_release = host_surface_get_release,
};

static void host_region_destroy(struct wl_client* client,
                                struct wl_resource* resource) {
    (void)client;
    wl_resource_destroy(resource);
}

static void host_region_add(struct wl_client* client,
                            struct wl_resource* resource,
                            int32_t x, int32_t y,
                            int32_t width, int32_t height) {
    (void)client;
    (void)resource;
    (void)x;
    (void)y;
    (void)width;
    (void)height;
}

static void host_region_subtract(struct wl_client* client,
                                 struct wl_resource* resource,
                                 int32_t x, int32_t y,
                                 int32_t width, int32_t height) {
    (void)client;
    (void)resource;
    (void)x;
    (void)y;
    (void)width;
    (void)height;
}

static const struct wl_region_interface region_impl = {
    .destroy = host_region_destroy,
    .add = host_region_add,
    .subtract = host_region_subtract,
};

static void host_compositor_create_surface(struct wl_client* client,
                                           struct wl_resource* resource,
                                           uint32_t id) {
    struct Host* host = wl_resource_get_user_data(resource);
    if (host == NULL) {
        return;
    }
    struct HostSurface* surface = calloc(1, sizeof(*surface));
    if (surface == NULL) {
        wl_client_post_no_memory(client);
        return;
    }
    surface->refs = 1;
    surface->host = host;
    wl_list_init(&surface->frame_callbacks);
    struct wl_resource* surface_resource = wl_resource_create(
        client, &wl_surface_interface, wl_resource_get_version(resource), id);
    if (surface_resource == NULL) {
        free(surface);
        wl_client_post_no_memory(client);
        return;
    }
    surface->resource = surface_resource;
    wl_resource_set_implementation(surface_resource, &surface_impl, surface,
                                   host_surface_resource_destroy);
}

static void host_compositor_create_region(struct wl_client* client,
                                          struct wl_resource* resource,
                                          uint32_t id) {
    struct wl_resource* region = wl_resource_create(
        client, &wl_region_interface, 1, id);
    if (region == NULL) {
        wl_client_post_no_memory(client);
        return;
    }
    wl_resource_set_implementation(region, &region_impl, NULL, NULL);
    (void)resource;
}

static void host_compositor_release(struct wl_client* client,
                                    struct wl_resource* resource) {
    (void)client;
    wl_resource_destroy(resource);
}

static const struct wl_compositor_interface compositor_impl = {
    .create_surface = host_compositor_create_surface,
    .create_region = host_compositor_create_region,
    .release = host_compositor_release,
};

static void host_compositor_bind(struct wl_client* client, void* data,
                                 uint32_t version, uint32_t id) {
    uint32_t bind_version = version < HOST_COMPOSITOR_VERSION
                                ? version
                                : HOST_COMPOSITOR_VERSION;
    struct wl_resource* resource = wl_resource_create(
        client, &wl_compositor_interface, (int)bind_version, id);
    if (resource == NULL) {
        wl_client_post_no_memory(client);
        return;
    }
    wl_resource_set_implementation(resource, &compositor_impl, data, NULL);
}

static void host_pointer_set_cursor(struct wl_client* client,
                                    struct wl_resource* resource,
                                    uint32_t serial,
                                    struct wl_resource* surface,
                                    int32_t hotspot_x, int32_t hotspot_y) {
    (void)client;
    (void)resource;
    (void)serial;
    (void)surface;
    (void)hotspot_x;
    (void)hotspot_y;
}

static void host_pointer_release(struct wl_client* client,
                                 struct wl_resource* resource) {
    (void)client;
    wl_resource_destroy(resource);
}

static const struct wl_pointer_interface pointer_impl = {
    .set_cursor = host_pointer_set_cursor,
    .release = host_pointer_release,
};

static void host_pointer_resource_destroy(struct wl_resource* resource) {
    struct Host* host = wl_resource_get_user_data(resource);
    if (host != NULL && host->pointer == resource) {
        host->pointer = NULL;
    }
}

static void host_keyboard_release(struct wl_client* client,
                                  struct wl_resource* resource) {
    (void)client;
    wl_resource_destroy(resource);
}

static const struct wl_keyboard_interface keyboard_impl = {
    .release = host_keyboard_release,
};

static void host_keyboard_resource_destroy(struct wl_resource* resource) {
    struct Host* host = wl_resource_get_user_data(resource);
    if (host != NULL && host->keyboard == resource) {
        host->keyboard = NULL;
    }
}

static void host_touch_release(struct wl_client* client,
                               struct wl_resource* resource) {
    (void)client;
    wl_resource_destroy(resource);
}

static const struct wl_touch_interface touch_impl = {
    .release = host_touch_release,
};

static void host_send_keymap(struct Host* host,
                             struct wl_resource* keyboard) {
    if (host->keymap_string == NULL || host->keymap_size == 0) {
        return;
    }
    int fd = memfd_create("ethics-fake-host-keymap", MFD_CLOEXEC);
    if (fd < 0) {
        fprintf(stderr, "fake_host_wayland: memfd_create failed: %s\n",
                strerror(errno));
        return;
    }
    if (ftruncate(fd, (off_t)host->keymap_size) != 0) {
        fprintf(stderr, "fake_host_wayland: ftruncate failed: %s\n",
                strerror(errno));
        close(fd);
        return;
    }
    size_t written = 0;
    while (written < host->keymap_size) {
        ssize_t n = write(fd, host->keymap_string + written,
                          host->keymap_size - written);
        if (n < 0) {
            if (errno == EINTR) {
                continue;
            }
            fprintf(stderr, "fake_host_wayland: write keymap failed: %s\n",
                    strerror(errno));
            break;
        }
        if (n == 0) {
            break;
        }
        written += (size_t)n;
    }
    if (written == host->keymap_size) {
        wl_keyboard_send_keymap(keyboard, WL_KEYBOARD_KEYMAP_FORMAT_XKB_V1, fd,
                                (uint32_t)host->keymap_size);
    }
    close(fd);
}

static void host_send_pointer_burst(struct Host* host,
                                    struct HostSurface* surface,
                                    uint32_t time) {
    struct wl_resource* pointer = host->pointer;
    if (pointer == NULL || surface->resource == NULL) {
        return;
    }
    uint32_t version = wl_resource_get_version(pointer);
    uint32_t serial = wl_display_next_serial(host->display);
    wl_pointer_send_enter(pointer, serial, surface->resource,
                          wl_fixed_from_double(100.0),
                          wl_fixed_from_double(100.0));
    if (version >= WL_POINTER_FRAME_SINCE_VERSION) {
        wl_pointer_send_frame(pointer);
    }
    wl_pointer_send_motion(pointer, time + 1u, wl_fixed_from_double(120.0),
                           wl_fixed_from_double(110.0));
    if (version >= WL_POINTER_FRAME_SINCE_VERSION) {
        wl_pointer_send_frame(pointer);
    }
    wl_pointer_send_motion(pointer, time + 2u, wl_fixed_from_double(150.0),
                           wl_fixed_from_double(130.0));
    if (version >= WL_POINTER_FRAME_SINCE_VERSION) {
        wl_pointer_send_frame(pointer);
    }
    serial = wl_display_next_serial(host->display);
    wl_pointer_send_button(pointer, serial, time + 3u, BTN_LEFT,
                           WL_POINTER_BUTTON_STATE_PRESSED);
    if (version >= WL_POINTER_FRAME_SINCE_VERSION) {
        wl_pointer_send_frame(pointer);
    }
    serial = wl_display_next_serial(host->display);
    wl_pointer_send_button(pointer, serial, time + 4u, BTN_LEFT,
                           WL_POINTER_BUTTON_STATE_RELEASED);
    if (version >= WL_POINTER_FRAME_SINCE_VERSION) {
        wl_pointer_send_frame(pointer);
    }
    if (version >= WL_POINTER_AXIS_SOURCE_SINCE_VERSION) {
        wl_pointer_send_axis_source(pointer, WL_POINTER_AXIS_SOURCE_WHEEL);
    }
    wl_pointer_send_axis(pointer, time + 5u, WL_POINTER_AXIS_VERTICAL_SCROLL,
                         wl_fixed_from_double(15.0));
    if (version >= WL_POINTER_FRAME_SINCE_VERSION) {
        wl_pointer_send_frame(pointer);
    }
}

static void host_send_keyboard_burst(struct Host* host,
                                     struct HostSurface* surface,
                                     uint32_t time) {
    struct wl_resource* keyboard = host->keyboard;
    if (keyboard == NULL || surface->resource == NULL) {
        return;
    }
    struct wl_array keys;
    wl_array_init(&keys);
    uint32_t serial = wl_display_next_serial(host->display);
    wl_keyboard_send_enter(keyboard, serial, surface->resource, &keys);
    wl_array_release(&keys);
    serial = wl_display_next_serial(host->display);
    wl_keyboard_send_key(keyboard, serial, time + 10u, 30u,
                         WL_KEYBOARD_KEY_STATE_PRESSED);
    serial = wl_display_next_serial(host->display);
    wl_keyboard_send_key(keyboard, serial, time + 11u, 30u,
                         WL_KEYBOARD_KEY_STATE_RELEASED);
    serial = wl_display_next_serial(host->display);
    wl_keyboard_send_modifiers(keyboard, serial, 1u, 0u, 0u, 0u);
    serial = wl_display_next_serial(host->display);
    wl_keyboard_send_modifiers(keyboard, serial, 0u, 0u, 0u, 0u);
}

static void host_send_input_burst(struct Host* host,
                                  struct HostSurface* surface) {
    if (surface->burst_sent) {
        return;
    }
    surface->burst_sent = true;
    uint32_t time = host_monotonic_msec();
    host_send_pointer_burst(host, surface, time);
    host_send_keyboard_burst(host, surface, time);
    printf("events-sent\n");
    fflush(stdout);
}

static void host_surface_handle_commit(struct HostSurface* surface) {
    struct Host* host = surface->host;
    bool has_buffer = surface->pending_attach && surface->pending_buffer != NULL;
    struct wl_resource* committed_buffer = surface->pending_buffer;
    bool had_attach = surface->pending_attach;
    surface->pending_attach = false;
    surface->pending_buffer = NULL;

    if (surface->xdg_toplevel != NULL && surface->xdg_surface != NULL &&
        !surface->configure_sent) {
        struct wl_array states;
        wl_array_init(&states);
        xdg_toplevel_send_configure(surface->xdg_toplevel, 0, 0, &states);
        wl_array_release(&states);
        uint32_t serial = wl_display_next_serial(host->display);
        xdg_surface_send_configure(surface->xdg_surface, serial);
        surface->configure_sent = true;
    }

    if (had_attach) {
        if (has_buffer && surface->xdg_toplevel != NULL &&
            surface->configure_acked) {
            surface->mapped = true;
            if (!surface->burst_sent) {
                host_send_input_burst(host, surface);
            }
        } else if (!has_buffer) {
            surface->mapped = false;
        }
    }

    if (committed_buffer != NULL) {
        wl_buffer_send_release(committed_buffer);
    }

    uint32_t time = host_monotonic_msec();
    struct FrameCallback* cb;
    struct FrameCallback* tmp;
    wl_list_for_each_safe(cb, tmp, &surface->frame_callbacks, link) {
        host_frame_callback_done(cb, time);
    }
}

static void host_xdg_wm_base_destroy(struct wl_client* client,
                                     struct wl_resource* resource) {
    (void)client;
    wl_resource_destroy(resource);
}

static void host_positioner_destroy(struct wl_client* client,
                                    struct wl_resource* resource) {
    (void)client;
    wl_resource_destroy(resource);
}

static void host_positioner_set_size(struct wl_client* client,
                                     struct wl_resource* resource,
                                     int32_t width, int32_t height) {
    (void)client;
    (void)resource;
    (void)width;
    (void)height;
}

static void host_positioner_set_anchor_rect(struct wl_client* client,
                                            struct wl_resource* resource,
                                            int32_t x, int32_t y,
                                            int32_t width, int32_t height) {
    (void)client;
    (void)resource;
    (void)x;
    (void)y;
    (void)width;
    (void)height;
}

static void host_positioner_set_anchor(struct wl_client* client,
                                       struct wl_resource* resource,
                                       uint32_t anchor) {
    (void)client;
    (void)resource;
    (void)anchor;
}

static void host_positioner_set_gravity(struct wl_client* client,
                                        struct wl_resource* resource,
                                        uint32_t gravity) {
    (void)client;
    (void)resource;
    (void)gravity;
}

static void host_positioner_set_constraint_adjustment(
    struct wl_client* client, struct wl_resource* resource,
    uint32_t constraint_adjustment) {
    (void)client;
    (void)resource;
    (void)constraint_adjustment;
}

static void host_positioner_set_offset(struct wl_client* client,
                                       struct wl_resource* resource,
                                       int32_t x, int32_t y) {
    (void)client;
    (void)resource;
    (void)x;
    (void)y;
}

static void host_positioner_set_reactive(struct wl_client* client,
                                         struct wl_resource* resource) {
    (void)client;
    (void)resource;
}

static void host_positioner_set_parent_size(struct wl_client* client,
                                            struct wl_resource* resource,
                                            int32_t parent_width,
                                            int32_t parent_height) {
    (void)client;
    (void)resource;
    (void)parent_width;
    (void)parent_height;
}

static void host_positioner_set_parent_configure(struct wl_client* client,
                                                 struct wl_resource* resource,
                                                 uint32_t serial) {
    (void)client;
    (void)resource;
    (void)serial;
}

static const struct xdg_positioner_interface positioner_impl = {
    .destroy = host_positioner_destroy,
    .set_size = host_positioner_set_size,
    .set_anchor_rect = host_positioner_set_anchor_rect,
    .set_anchor = host_positioner_set_anchor,
    .set_gravity = host_positioner_set_gravity,
    .set_constraint_adjustment = host_positioner_set_constraint_adjustment,
    .set_offset = host_positioner_set_offset,
    .set_reactive = host_positioner_set_reactive,
    .set_parent_size = host_positioner_set_parent_size,
    .set_parent_configure = host_positioner_set_parent_configure,
};

static void host_xdg_wm_base_create_positioner(struct wl_client* client,
                                               struct wl_resource* resource,
                                               uint32_t id) {
    struct wl_resource* positioner = wl_resource_create(
        client, &xdg_positioner_interface,
        wl_resource_get_version(resource), id);
    if (positioner == NULL) {
        wl_client_post_no_memory(client);
        return;
    }
    wl_resource_set_implementation(positioner, &positioner_impl, NULL, NULL);
}

static void host_xdg_surface_resource_destroy(struct wl_resource* resource) {
    struct HostSurface* surface = wl_resource_get_user_data(resource);
    if (surface == NULL) {
        return;
    }
    if (surface->xdg_surface == resource) {
        surface->xdg_surface = NULL;
    }
    host_surface_unref(surface);
}

static void host_xdg_surface_destroy(struct wl_client* client,
                                     struct wl_resource* resource) {
    (void)client;
    wl_resource_destroy(resource);
}

static void host_xdg_toplevel_resource_destroy(struct wl_resource* resource) {
    struct HostSurface* surface = wl_resource_get_user_data(resource);
    if (surface == NULL) {
        return;
    }
    if (surface->xdg_toplevel == resource) {
        surface->xdg_toplevel = NULL;
        surface->mapped = false;
    }
    host_surface_unref(surface);
}

static void host_xdg_surface_get_toplevel(struct wl_client* client,
                                          struct wl_resource* resource,
                                          uint32_t id) {
    struct HostSurface* surface = wl_resource_get_user_data(resource);
    if (surface == NULL) {
        return;
    }
    struct wl_resource* toplevel = wl_resource_create(
        client, &xdg_toplevel_interface, wl_resource_get_version(resource), id);
    if (toplevel == NULL) {
        wl_client_post_no_memory(client);
        return;
    }
    surface->refs++;
    surface->xdg_toplevel = toplevel;
    wl_resource_set_implementation(toplevel, &xdg_toplevel_impl, surface,
                                   host_xdg_toplevel_resource_destroy);
}

static void host_xdg_surface_get_popup(struct wl_client* client,
                                       struct wl_resource* resource,
                                       uint32_t id,
                                       struct wl_resource* parent,
                                       struct wl_resource* positioner) {
    (void)resource;
    (void)parent;
    (void)positioner;
    struct wl_resource* popup = wl_resource_create(
        client, &xdg_popup_interface, 1, id);
    if (popup == NULL) {
        wl_client_post_no_memory(client);
        return;
    }
    wl_resource_set_implementation(popup, &xdg_popup_impl, NULL, NULL);
}

static void host_xdg_surface_set_window_geometry(struct wl_client* client,
                                                 struct wl_resource* resource,
                                                 int32_t x, int32_t y,
                                                 int32_t width,
                                                 int32_t height) {
    (void)client;
    (void)resource;
    (void)x;
    (void)y;
    (void)width;
    (void)height;
}

static void host_xdg_surface_ack_configure(struct wl_client* client,
                                           struct wl_resource* resource,
                                           uint32_t serial) {
    (void)client;
    (void)serial;
    struct HostSurface* surface = wl_resource_get_user_data(resource);
    if (surface == NULL) {
        return;
    }
    surface->configure_acked = true;
}

static const struct xdg_surface_interface xdg_surface_impl = {
    .destroy = host_xdg_surface_destroy,
    .get_toplevel = host_xdg_surface_get_toplevel,
    .get_popup = host_xdg_surface_get_popup,
    .set_window_geometry = host_xdg_surface_set_window_geometry,
    .ack_configure = host_xdg_surface_ack_configure,
};

static void host_xdg_wm_base_get_xdg_surface(struct wl_client* client,
                                             struct wl_resource* resource,
                                             uint32_t id,
                                             struct wl_resource* surface_res) {
    struct HostSurface* surface = wl_resource_get_user_data(surface_res);
    if (surface == NULL) {
        return;
    }
    struct wl_resource* xdg_surface = wl_resource_create(
        client, &xdg_surface_interface, wl_resource_get_version(resource), id);
    if (xdg_surface == NULL) {
        wl_client_post_no_memory(client);
        return;
    }
    surface->refs++;
    surface->xdg_surface = xdg_surface;
    wl_resource_set_implementation(xdg_surface, &xdg_surface_impl, surface,
                                   host_xdg_surface_resource_destroy);
}

static void host_xdg_wm_base_pong(struct wl_client* client,
                                  struct wl_resource* resource,
                                  uint32_t serial) {
    (void)client;
    (void)resource;
    (void)serial;
}

static const struct xdg_wm_base_interface xdg_wm_base_impl = {
    .destroy = host_xdg_wm_base_destroy,
    .create_positioner = host_xdg_wm_base_create_positioner,
    .get_xdg_surface = host_xdg_wm_base_get_xdg_surface,
    .pong = host_xdg_wm_base_pong,
};

static void host_xdg_toplevel_destroy(struct wl_client* client,
                                      struct wl_resource* resource) {
    (void)client;
    wl_resource_destroy(resource);
}

static void host_xdg_toplevel_set_parent(struct wl_client* client,
                                         struct wl_resource* resource,
                                         struct wl_resource* parent) {
    (void)client;
    (void)resource;
    (void)parent;
}

static void host_xdg_toplevel_set_title(struct wl_client* client,
                                        struct wl_resource* resource,
                                        const char* title) {
    (void)client;
    (void)resource;
    (void)title;
}

static void host_xdg_toplevel_set_app_id(struct wl_client* client,
                                         struct wl_resource* resource,
                                         const char* app_id) {
    (void)client;
    (void)resource;
    (void)app_id;
}

static void host_xdg_toplevel_show_window_menu(struct wl_client* client,
                                               struct wl_resource* resource,
                                               struct wl_resource* seat,
                                               uint32_t serial,
                                               int32_t x, int32_t y) {
    (void)client;
    (void)resource;
    (void)seat;
    (void)serial;
    (void)x;
    (void)y;
}

static void host_xdg_toplevel_move(struct wl_client* client,
                                   struct wl_resource* resource,
                                   struct wl_resource* seat,
                                   uint32_t serial) {
    (void)client;
    (void)resource;
    (void)seat;
    (void)serial;
}

static void host_xdg_toplevel_resize(struct wl_client* client,
                                     struct wl_resource* resource,
                                     struct wl_resource* seat,
                                     uint32_t serial, uint32_t edges) {
    (void)client;
    (void)resource;
    (void)seat;
    (void)serial;
    (void)edges;
}

static void host_xdg_toplevel_set_max_size(struct wl_client* client,
                                           struct wl_resource* resource,
                                           int32_t width, int32_t height) {
    (void)client;
    (void)resource;
    (void)width;
    (void)height;
}

static void host_xdg_toplevel_set_min_size(struct wl_client* client,
                                           struct wl_resource* resource,
                                           int32_t width, int32_t height) {
    (void)client;
    (void)resource;
    (void)width;
    (void)height;
}

static void host_xdg_toplevel_set_maximized(struct wl_client* client,
                                            struct wl_resource* resource) {
    (void)client;
    (void)resource;
}

static void host_xdg_toplevel_unset_maximized(struct wl_client* client,
                                              struct wl_resource* resource) {
    (void)client;
    (void)resource;
}

static void host_xdg_toplevel_set_fullscreen(struct wl_client* client,
                                             struct wl_resource* resource,
                                             struct wl_resource* output) {
    (void)client;
    (void)resource;
    (void)output;
}

static void host_xdg_toplevel_unset_fullscreen(struct wl_client* client,
                                               struct wl_resource* resource) {
    (void)client;
    (void)resource;
}

static void host_xdg_toplevel_set_minimized(struct wl_client* client,
                                            struct wl_resource* resource) {
    (void)client;
    (void)resource;
}

static const struct xdg_toplevel_interface xdg_toplevel_impl = {
    .destroy = host_xdg_toplevel_destroy,
    .set_parent = host_xdg_toplevel_set_parent,
    .set_title = host_xdg_toplevel_set_title,
    .set_app_id = host_xdg_toplevel_set_app_id,
    .show_window_menu = host_xdg_toplevel_show_window_menu,
    .move = host_xdg_toplevel_move,
    .resize = host_xdg_toplevel_resize,
    .set_max_size = host_xdg_toplevel_set_max_size,
    .set_min_size = host_xdg_toplevel_set_min_size,
    .set_maximized = host_xdg_toplevel_set_maximized,
    .unset_maximized = host_xdg_toplevel_unset_maximized,
    .set_fullscreen = host_xdg_toplevel_set_fullscreen,
    .unset_fullscreen = host_xdg_toplevel_unset_fullscreen,
    .set_minimized = host_xdg_toplevel_set_minimized,
};

static void host_xdg_popup_destroy(struct wl_client* client,
                                   struct wl_resource* resource) {
    (void)client;
    wl_resource_destroy(resource);
}

static void host_xdg_popup_grab(struct wl_client* client,
                                struct wl_resource* resource,
                                struct wl_resource* seat,
                                uint32_t serial) {
    (void)client;
    (void)resource;
    (void)seat;
    (void)serial;
}

static void host_xdg_popup_reposition(struct wl_client* client,
                                      struct wl_resource* resource,
                                      struct wl_resource* positioner,
                                      uint32_t token) {
    (void)client;
    (void)resource;
    (void)positioner;
    (void)token;
}

static const struct xdg_popup_interface xdg_popup_impl = {
    .destroy = host_xdg_popup_destroy,
    .grab = host_xdg_popup_grab,
    .reposition = host_xdg_popup_reposition,
};

static void host_xdg_wm_base_bind(struct wl_client* client, void* data,
                                  uint32_t version, uint32_t id) {
    uint32_t bind_version = version < HOST_XDG_WM_BASE_VERSION
                                ? version
                                : HOST_XDG_WM_BASE_VERSION;
    struct wl_resource* resource = wl_resource_create(
        client, &xdg_wm_base_interface, (int)bind_version, id);
    if (resource == NULL) {
        wl_client_post_no_memory(client);
        return;
    }
    wl_resource_set_implementation(resource, &xdg_wm_base_impl, data, NULL);
}

static void host_seat_get_pointer(struct wl_client* client,
                                  struct wl_resource* resource,
                                  uint32_t id) {
    struct Host* host = wl_resource_get_user_data(resource);
    if (host == NULL) {
        return;
    }
    int version = wl_resource_get_version(resource);
    if (version > HOST_SEAT_VERSION) {
        version = HOST_SEAT_VERSION;
    }
    struct wl_resource* pointer = wl_resource_create(
        client, &wl_pointer_interface, version, id);
    if (pointer == NULL) {
        wl_client_post_no_memory(client);
        return;
    }
    host->pointer = pointer;
    wl_resource_set_implementation(pointer, &pointer_impl, host,
                                   host_pointer_resource_destroy);
}

static void host_seat_get_keyboard(struct wl_client* client,
                                   struct wl_resource* resource,
                                   uint32_t id) {
    struct Host* host = wl_resource_get_user_data(resource);
    if (host == NULL) {
        return;
    }
    int version = wl_resource_get_version(resource);
    if (version > HOST_SEAT_VERSION) {
        version = HOST_SEAT_VERSION;
    }
    struct wl_resource* keyboard = wl_resource_create(
        client, &wl_keyboard_interface, version, id);
    if (keyboard == NULL) {
        wl_client_post_no_memory(client);
        return;
    }
    host->keyboard = keyboard;
    wl_resource_set_implementation(keyboard, &keyboard_impl, host,
                                   host_keyboard_resource_destroy);
    host_send_keymap(host, keyboard);
    if (version >= WL_KEYBOARD_REPEAT_INFO_SINCE_VERSION) {
        wl_keyboard_send_repeat_info(keyboard, 25, 600);
    }
}

static void host_seat_get_touch(struct wl_client* client,
                                struct wl_resource* resource,
                                uint32_t id) {
    int version = wl_resource_get_version(resource);
    struct wl_resource* touch = wl_resource_create(
        client, &wl_touch_interface, version, id);
    if (touch == NULL) {
        wl_client_post_no_memory(client);
        return;
    }
    wl_resource_set_implementation(touch, &touch_impl, NULL, NULL);
}

static void host_seat_release(struct wl_client* client,
                              struct wl_resource* resource) {
    (void)client;
    wl_resource_destroy(resource);
}

static const struct wl_seat_interface seat_impl = {
    .get_pointer = host_seat_get_pointer,
    .get_keyboard = host_seat_get_keyboard,
    .get_touch = host_seat_get_touch,
    .release = host_seat_release,
};

static void host_seat_bind(struct wl_client* client, void* data,
                           uint32_t version, uint32_t id) {
    uint32_t bind_version = version < HOST_SEAT_VERSION
                                ? version
                                : HOST_SEAT_VERSION;
    struct wl_resource* resource = wl_resource_create(
        client, &wl_seat_interface, (int)bind_version, id);
    if (resource == NULL) {
        wl_client_post_no_memory(client);
        return;
    }
    wl_resource_set_implementation(resource, &seat_impl, data, NULL);
    wl_seat_send_capabilities(resource, WL_SEAT_CAPABILITY_KEYBOARD |
                                            WL_SEAT_CAPABILITY_POINTER);
    if (bind_version >= WL_SEAT_NAME_SINCE_VERSION) {
        wl_seat_send_name(resource, "seat0");
    }
}

#define HOST_DMABUF_VERSION 4
#define HOST_DRM_FORMAT_ARGB8888 0x34325241u
#define HOST_DRM_FORMAT_XRGB8888 0x34325258u

struct HostFormatEntry {
    uint32_t format;
    uint32_t padding;
    uint64_t modifier;
};

struct HostFeedbackImpl {
    void (*destroy)(struct wl_client* client, struct wl_resource* resource);
};

struct HostBufferParamsImpl {
    void (*destroy)(struct wl_client* client, struct wl_resource* resource);
    void (*add)(struct wl_client* client, struct wl_resource* resource,
                int32_t fd, uint32_t plane_idx, uint32_t offset,
                uint32_t stride, uint32_t modifier_hi, uint32_t modifier_lo);
    void (*create)(struct wl_client* client, struct wl_resource* resource,
                   int32_t width, int32_t height, uint32_t format,
                   uint32_t flags);
    void (*create_immed)(struct wl_client* client, struct wl_resource* resource,
                         uint32_t buffer_id, int32_t width, int32_t height,
                         uint32_t format, uint32_t flags);
};

struct HostDmabufImpl {
    void (*destroy)(struct wl_client* client, struct wl_resource* resource);
    void (*create_params)(struct wl_client* client, struct wl_resource* resource,
                          uint32_t params_id);
    void (*get_default_feedback)(struct wl_client* client,
                                 struct wl_resource* resource, uint32_t id);
    void (*get_surface_feedback)(struct wl_client* client,
                                 struct wl_resource* resource, uint32_t id,
                                 struct wl_resource* surface);
};

static const struct wl_interface host_buffer_params_interface;
static const struct wl_interface host_dmabuf_feedback_interface;

static const struct wl_interface* host_dmabuf_types[] = {
    NULL, NULL, NULL, NULL, NULL, NULL,
    &host_buffer_params_interface,
    &host_dmabuf_feedback_interface,
    &host_dmabuf_feedback_interface,
    &wl_surface_interface,
    &wl_buffer_interface,
    NULL, NULL, NULL, NULL,
    &wl_buffer_interface,
};

static const struct wl_message host_dmabuf_requests[] = {
    {"destroy", "", host_dmabuf_types + 0},
    {"create_params", "n", host_dmabuf_types + 6},
    {"get_default_feedback", "4n", host_dmabuf_types + 7},
    {"get_surface_feedback", "4no", host_dmabuf_types + 8},
};

static const struct wl_message host_dmabuf_events[] = {
    {"format", "u", host_dmabuf_types + 0},
    {"modifier", "3uuu", host_dmabuf_types + 0},
};

static const struct wl_interface host_dmabuf_interface = {
    "zwp_linux_dmabuf_v1", 5,
    4, host_dmabuf_requests,
    2, host_dmabuf_events,
};

static const struct wl_message host_buffer_params_requests[] = {
    {"destroy", "", host_dmabuf_types + 0},
    {"add", "huuuuu", host_dmabuf_types + 0},
    {"create", "iiuu", host_dmabuf_types + 0},
    {"create_immed", "2niiuu", host_dmabuf_types + 10},
};

static const struct wl_message host_buffer_params_events[] = {
    {"created", "n", host_dmabuf_types + 15},
    {"failed", "", host_dmabuf_types + 0},
};

static const struct wl_interface host_buffer_params_interface = {
    "zwp_linux_buffer_params_v1", 5,
    4, host_buffer_params_requests,
    2, host_buffer_params_events,
};

static const struct wl_message host_dmabuf_feedback_requests[] = {
    {"destroy", "", host_dmabuf_types + 0},
};

static const struct wl_message host_dmabuf_feedback_events[] = {
    {"done", "", host_dmabuf_types + 0},
    {"format_table", "hu", host_dmabuf_types + 0},
    {"main_device", "a", host_dmabuf_types + 0},
    {"tranche_done", "", host_dmabuf_types + 0},
    {"tranche_target_device", "a", host_dmabuf_types + 0},
    {"tranche_formats", "a", host_dmabuf_types + 0},
    {"tranche_flags", "u", host_dmabuf_types + 0},
};

static const struct wl_interface host_dmabuf_feedback_interface = {
    "zwp_linux_dmabuf_feedback_v1", 5,
    1, host_dmabuf_feedback_requests,
    7, host_dmabuf_feedback_events,
};

static dev_t host_drm_device(void) {
    struct stat st;
    if (stat("/dev/dri/renderD128", &st) == 0) {
        return st.st_rdev;
    }
    if (stat("/dev/dri/card0", &st) == 0) {
        return st.st_rdev;
    }
    return 0;
}

static int host_write_all(int fd, const void* data, size_t size) {
    const uint8_t* bytes = data;
    size_t written = 0;
    while (written < size) {
        ssize_t n = write(fd, bytes + written, size - written);
        if (n < 0) {
            if (errno == EINTR) {
                continue;
            }
            return 0;
        }
        if (n == 0) {
            return 0;
        }
        written += (size_t)n;
    }
    return 1;
}

static void host_send_feedback(struct wl_resource* resource) {
    struct HostFormatEntry entries[2] = {
        { .format = HOST_DRM_FORMAT_ARGB8888, .padding = 0, .modifier = 0 },
        { .format = HOST_DRM_FORMAT_XRGB8888, .padding = 0, .modifier = 0 },
    };
    uint32_t table_size = (uint32_t)sizeof(entries);
    int table_fd = memfd_create("ethics-dmabuf-table", MFD_CLOEXEC);
    if (table_fd >= 0) {
        if (ftruncate(table_fd, (off_t)table_size) != 0 ||
            !host_write_all(table_fd, entries, table_size)) {
            close(table_fd);
            table_fd = -1;
        }
    }
    dev_t device = host_drm_device();
    struct wl_array device_array;
    wl_array_init(&device_array);
    void* device_slot = wl_array_add(&device_array, sizeof(device));
    if (device_slot != NULL) {
        memcpy(device_slot, &device, sizeof(device));
    }
    struct wl_array index_array;
    wl_array_init(&index_array);
    uint16_t indices[2] = {0, 1};
    void* index_slot = wl_array_add(&index_array, sizeof(indices));
    if (index_slot != NULL) {
        memcpy(index_slot, indices, sizeof(indices));
    }
    wl_resource_post_event(resource, 2, &device_array);
    if (table_fd >= 0) {
        wl_resource_post_event(resource, 1, table_fd, table_size);
    }
    wl_resource_post_event(resource, 4, &device_array);
    wl_resource_post_event(resource, 5, &index_array);
    wl_resource_post_event(resource, 6, (uint32_t)0);
    wl_resource_post_event(resource, 3);
    wl_resource_post_event(resource, 0);
    if (table_fd >= 0) {
        close(table_fd);
    }
    wl_array_release(&device_array);
    wl_array_release(&index_array);
}

static void host_feedback_destroy(struct wl_client* client,
                                  struct wl_resource* resource) {
    (void)client;
    wl_resource_destroy(resource);
}

static const struct HostFeedbackImpl host_feedback_impl = {
    .destroy = host_feedback_destroy,
};

static void host_wl_buffer_destroy(struct wl_client* client,
                                   struct wl_resource* resource) {
    (void)client;
    wl_resource_destroy(resource);
}

static const struct wl_buffer_interface host_wl_buffer_impl = {
    .destroy = host_wl_buffer_destroy,
};

static void host_feedback_create(struct wl_client* client,
                                 struct wl_resource* resource, uint32_t id) {
    struct wl_resource* feedback = wl_resource_create(
        client, &host_dmabuf_feedback_interface,
        wl_resource_get_version(resource), id);
    if (feedback == NULL) {
        wl_client_post_no_memory(client);
        return;
    }
    wl_resource_set_implementation(feedback, &host_feedback_impl, NULL, NULL);
    host_send_feedback(feedback);
}

static void host_dmabuf_destroy(struct wl_client* client,
                                struct wl_resource* resource) {
    (void)client;
    wl_resource_destroy(resource);
}

static void host_buffer_params_destroy(struct wl_client* client,
                                       struct wl_resource* resource) {
    (void)client;
    wl_resource_destroy(resource);
}

static void host_buffer_params_add(struct wl_client* client,
                                   struct wl_resource* resource,
                                   int32_t fd, uint32_t plane_idx,
                                   uint32_t offset, uint32_t stride,
                                   uint32_t modifier_hi, uint32_t modifier_lo) {
    (void)client;
    (void)resource;
    (void)plane_idx;
    (void)offset;
    (void)stride;
    (void)modifier_hi;
    (void)modifier_lo;
    if (fd >= 0) {
        close(fd);
    }
}

static void host_buffer_params_create(struct wl_client* client,
                                      struct wl_resource* resource,
                                      int32_t width, int32_t height,
                                      uint32_t format, uint32_t flags) {
    (void)width;
    (void)height;
    (void)format;
    (void)flags;
    struct wl_resource* buffer = wl_resource_create(
        client, &wl_buffer_interface, 1, 0);
    if (buffer == NULL) {
        wl_client_post_no_memory(client);
        return;
    }
    wl_resource_set_implementation(buffer, &host_wl_buffer_impl, NULL, NULL);
    wl_resource_post_event(resource, 0, buffer);
}

static void host_buffer_params_create_immed(struct wl_client* client,
                                            struct wl_resource* resource,
                                            uint32_t buffer_id,
                                            int32_t width, int32_t height,
                                            uint32_t format, uint32_t flags) {
    (void)resource;
    (void)width;
    (void)height;
    (void)format;
    (void)flags;
    struct wl_resource* buffer = wl_resource_create(
        client, &wl_buffer_interface, 1, buffer_id);
    if (buffer == NULL) {
        wl_client_post_no_memory(client);
        return;
    }
    wl_resource_set_implementation(buffer, &host_wl_buffer_impl, NULL, NULL);
}

static const struct HostBufferParamsImpl host_buffer_params_impl = {
    .destroy = host_buffer_params_destroy,
    .add = host_buffer_params_add,
    .create = host_buffer_params_create,
    .create_immed = host_buffer_params_create_immed,
};

static void host_dmabuf_create_params(struct wl_client* client,
                                      struct wl_resource* resource,
                                      uint32_t params_id) {
    struct wl_resource* params = wl_resource_create(
        client, &host_buffer_params_interface,
        wl_resource_get_version(resource), params_id);
    if (params == NULL) {
        wl_client_post_no_memory(client);
        return;
    }
    wl_resource_set_implementation(params, &host_buffer_params_impl, NULL,
                                   NULL);
}

static void host_dmabuf_get_default_feedback(struct wl_client* client,
                                             struct wl_resource* resource,
                                             uint32_t id) {
    host_feedback_create(client, resource, id);
}

static void host_dmabuf_get_surface_feedback(struct wl_client* client,
                                             struct wl_resource* resource,
                                             uint32_t id,
                                             struct wl_resource* surface) {
    (void)surface;
    host_feedback_create(client, resource, id);
}

static const struct HostDmabufImpl host_dmabuf_impl = {
    .destroy = host_dmabuf_destroy,
    .create_params = host_dmabuf_create_params,
    .get_default_feedback = host_dmabuf_get_default_feedback,
    .get_surface_feedback = host_dmabuf_get_surface_feedback,
};

static void host_dmabuf_bind(struct wl_client* client, void* data,
                             uint32_t version, uint32_t id) {
    (void)data;
    uint32_t bind_version = version < HOST_DMABUF_VERSION
                                ? version
                                : HOST_DMABUF_VERSION;
    struct wl_resource* resource = wl_resource_create(
        client, &host_dmabuf_interface, (int)bind_version, id);
    if (resource == NULL) {
        wl_client_post_no_memory(client);
        return;
    }
    wl_resource_set_implementation(resource, &host_dmabuf_impl, NULL, NULL);
}

static void host_handle_client_destroy(struct wl_listener* listener,
                                       void* data) {
    (void)data;
    struct HostClient* client = wl_container_of(listener, client, destroy);
    struct Host* host = client->host;
    free(client);
    if (host == NULL) {
        return;
    }
    host->client_count--;
    if (host->had_client && host->client_count <= 0) {
        wl_display_terminate(host->display);
    }
}

static void host_handle_client_created(struct wl_listener* listener,
                                       void* data) {
    struct Host* host = wl_container_of(listener, host, client_created);
    struct wl_client* client = data;
    struct HostClient* entry = calloc(1, sizeof(*entry));
    if (entry == NULL) {
        wl_display_terminate(host->display);
        return;
    }
    entry->host = host;
    entry->destroy.notify = host_handle_client_destroy;
    wl_client_add_destroy_listener(client, &entry->destroy);
    host->client_count++;
    host->had_client = true;
}

static int host_timeout_callback(void* data) {
    struct Host* host = data;
    wl_display_terminate(host->display);
    return 0;
}

static int host_signal_callback(int signal_number, void* data) {
    (void)signal_number;
    struct Host* host = data;
    wl_display_terminate(host->display);
    return 0;
}

static int host_init_keymap(struct Host* host) {
    host->xkb_context = xkb_context_new(XKB_CONTEXT_NO_FLAGS);
    if (host->xkb_context == NULL) {
        fprintf(stderr, "fake_host_wayland: failed to create xkb context\n");
        return 0;
    }
    struct xkb_rule_names names = {
        .rules = "evdev",
        .model = "pc105",
        .layout = "us",
        .variant = NULL,
        .options = NULL,
    };
    host->xkb_keymap = xkb_keymap_new_from_names(
        host->xkb_context, &names, XKB_KEYMAP_COMPILE_NO_FLAGS);
    if (host->xkb_keymap == NULL) {
        fprintf(stderr, "fake_host_wayland: failed to compile xkb keymap\n");
        return 0;
    }
    host->keymap_string = xkb_keymap_get_as_string(
        host->xkb_keymap, XKB_KEYMAP_FORMAT_TEXT_V1);
    if (host->keymap_string == NULL) {
        fprintf(stderr, "fake_host_wayland: failed to get xkb keymap\n");
        return 0;
    }
    host->keymap_size = strlen(host->keymap_string) + 1;
    return 1;
}

static void host_cleanup(struct Host* host) {
    if (host->timeout_source != NULL) {
        wl_event_source_remove(host->timeout_source);
        host->timeout_source = NULL;
    }
    if (host->sigterm_source != NULL) {
        wl_event_source_remove(host->sigterm_source);
        host->sigterm_source = NULL;
    }
    if (host->sigint_source != NULL) {
        wl_event_source_remove(host->sigint_source);
        host->sigint_source = NULL;
    }
    if (host->display != NULL) {
        wl_display_destroy_clients(host->display);
        wl_display_destroy(host->display);
        host->display = NULL;
    }
    if (host->keymap_string != NULL) {
        free(host->keymap_string);
        host->keymap_string = NULL;
    }
    if (host->xkb_keymap != NULL) {
        xkb_keymap_unref(host->xkb_keymap);
        host->xkb_keymap = NULL;
    }
    if (host->xkb_context != NULL) {
        xkb_context_unref(host->xkb_context);
        host->xkb_context = NULL;
    }
}

static int host_parse_timeout(const char* text, int* out_seconds) {
    if (text == NULL || text[0] == '\0') {
        return 0;
    }
    errno = 0;
    char* end = NULL;
    long value = strtol(text, &end, 10);
    if (errno != 0 || end == text || *end != '\0' || value <= 0 ||
        value > 3600) {
        return 0;
    }
    *out_seconds = (int)value;
    return 1;
}

int main(int argc, char** argv) {
    const char* socket_name = NULL;
    int timeout_seconds = HOST_DEFAULT_TIMEOUT_SEC;

    for (int i = 1; i < argc; ++i) {
        if (strcmp(argv[i], "--socket") == 0) {
            if (i + 1 >= argc) {
                fprintf(stderr,
                        "fake_host_wayland: --socket requires a name\n");
                return 2;
            }
            socket_name = argv[++i];
        } else if (strcmp(argv[i], "--timeout") == 0) {
            if (i + 1 >= argc ||
                !host_parse_timeout(argv[++i], &timeout_seconds)) {
                fprintf(stderr,
                        "fake_host_wayland: invalid --timeout value\n");
                return 2;
            }
        } else {
            fprintf(stderr, "fake_host_wayland: unknown argument '%s'\n",
                    argv[i]);
            return 2;
        }
    }
    if (socket_name == NULL || socket_name[0] == '\0') {
        fprintf(stderr,
                "usage: fake_host_wayland --socket NAME [--timeout SEC]\n");
        return 2;
    }

    signal(SIGPIPE, SIG_IGN);
    struct Host host;
    memset(&host, 0, sizeof(host));
    host.display = wl_display_create();
    if (host.display == NULL) {
        fprintf(stderr, "fake_host_wayland: failed to create display\n");
        return 1;
    }
    host.loop = wl_display_get_event_loop(host.display);
    if (host.loop == NULL) {
        fprintf(stderr, "fake_host_wayland: failed to get event loop\n");
        host_cleanup(&host);
        return 1;
    }
    if (!host_init_keymap(&host)) {
        host_cleanup(&host);
        return 1;
    }
    if (wl_display_init_shm(host.display) != 0) {
        fprintf(stderr, "fake_host_wayland: failed to init wl_shm\n");
        host_cleanup(&host);
        return 1;
    }
    if (wl_global_create(host.display, &wl_compositor_interface,
                         HOST_COMPOSITOR_VERSION, &host,
                         host_compositor_bind) == NULL) {
        fprintf(stderr,
                "fake_host_wayland: failed to create wl_compositor global\n");
        host_cleanup(&host);
        return 1;
    }
    if (wl_global_create(host.display, &xdg_wm_base_interface,
                         HOST_XDG_WM_BASE_VERSION, &host,
                         host_xdg_wm_base_bind) == NULL) {
        fprintf(stderr,
                "fake_host_wayland: failed to create xdg_wm_base global\n");
        host_cleanup(&host);
        return 1;
    }
    if (wl_global_create(host.display, &wl_seat_interface, HOST_SEAT_VERSION,
                         &host, host_seat_bind) == NULL) {
        fprintf(stderr, "fake_host_wayland: failed to create wl_seat global\n");
        host_cleanup(&host);
        return 1;
    }
    if (wl_global_create(host.display, &host_dmabuf_interface,
                         HOST_DMABUF_VERSION, &host,
                         host_dmabuf_bind) == NULL) {
        fprintf(stderr,
                "fake_host_wayland: failed to create dmabuf global\n");
        host_cleanup(&host);
        return 1;
    }
    host.client_created.notify = host_handle_client_created;
    wl_display_add_client_created_listener(host.display,
                                           &host.client_created);
    host.timeout_source = wl_event_loop_add_timer(
        host.loop, host_timeout_callback, &host);
    if (host.timeout_source == NULL ||
        wl_event_source_timer_update(host.timeout_source,
                                     timeout_seconds * 1000) != 0) {
        fprintf(stderr, "fake_host_wayland: failed to create timeout timer\n");
        host_cleanup(&host);
        return 1;
    }
    host.sigterm_source =
        wl_event_loop_add_signal(host.loop, SIGTERM, host_signal_callback,
                                 &host);
    host.sigint_source =
        wl_event_loop_add_signal(host.loop, SIGINT, host_signal_callback,
                                 &host);
    if (host.sigterm_source == NULL || host.sigint_source == NULL) {
        fprintf(stderr, "fake_host_wayland: failed to create signal sources\n");
        host_cleanup(&host);
        return 1;
    }
    if (wl_display_add_socket(host.display, socket_name) != 0) {
        fprintf(stderr,
                "fake_host_wayland: failed to create socket '%s': %s\n",
                socket_name, strerror(errno));
        host_cleanup(&host);
        return 1;
    }
    printf("ready\n");
    fflush(stdout);
    wl_display_run(host.display);
    host_cleanup(&host);
    return 0;
}

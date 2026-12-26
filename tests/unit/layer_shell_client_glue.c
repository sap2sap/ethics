#include "wlr-layer-shell-unstable-v1-client-protocol.h"

#include <stdint.h>
#include <stdlib.h>
#include <wayland-client.h>

typedef void (*EthicsLayerConfigureFn)(void* user, uint32_t serial,
                                       uint32_t width, uint32_t height);
typedef void (*EthicsLayerClosedFn)(void* user);

struct EthicsLayerListener {
    void* user;
    EthicsLayerConfigureFn on_configure;
    EthicsLayerClosedFn on_closed;
};

static void glue_configure(void* data, struct zwlr_layer_surface_v1* surface,
                           uint32_t serial, uint32_t width, uint32_t height) {
    struct EthicsLayerListener* listener = data;
    (void)surface;
    if (listener != NULL && listener->on_configure != NULL) {
        listener->on_configure(listener->user, serial, width, height);
    }
}

static void glue_closed(void* data, struct zwlr_layer_surface_v1* surface) {
    struct EthicsLayerListener* listener = data;
    (void)surface;
    if (listener != NULL && listener->on_closed != NULL) {
        listener->on_closed(listener->user);
    }
}

static const struct zwlr_layer_surface_v1_listener glue_listener = {
    glue_configure,
    glue_closed,
};

const struct wl_interface* ethics_layer_shell_interface(void) {
    return &zwlr_layer_shell_v1_interface;
}

void ethics_layer_shell_destroy(struct zwlr_layer_shell_v1* shell) {
    if (shell != NULL) {
        zwlr_layer_shell_v1_destroy(shell);
    }
}

struct zwlr_layer_surface_v1* ethics_layer_shell_get_surface(
    struct zwlr_layer_shell_v1* shell, struct wl_surface* surface,
    struct wl_output* output, uint32_t layer, const char* ns) {
    return zwlr_layer_shell_v1_get_layer_surface(shell, surface, output, layer, ns);
}

void ethics_layer_surface_set_listener(
    struct zwlr_layer_surface_v1* surface, void* user,
    EthicsLayerConfigureFn on_configure, EthicsLayerClosedFn on_closed) {
    struct EthicsLayerListener* listener = malloc(sizeof(*listener));
    if (listener == NULL) {
        return;
    }
    listener->user = user;
    listener->on_configure = on_configure;
    listener->on_closed = on_closed;
    if (zwlr_layer_surface_v1_add_listener(surface, &glue_listener, listener) < 0) {
        free(listener);
    }
}

void ethics_layer_surface_set_size(struct zwlr_layer_surface_v1* surface,
                                   uint32_t width, uint32_t height) {
    zwlr_layer_surface_v1_set_size(surface, width, height);
}

void ethics_layer_surface_set_anchor(struct zwlr_layer_surface_v1* surface,
                                     uint32_t anchor) {
    zwlr_layer_surface_v1_set_anchor(surface, anchor);
}

void ethics_layer_surface_ack_configure(struct zwlr_layer_surface_v1* surface,
                                        uint32_t serial) {
    zwlr_layer_surface_v1_ack_configure(surface, serial);
}

void ethics_layer_surface_destroy(struct zwlr_layer_surface_v1* surface) {
    if (surface == NULL) {
        return;
    }
    void* listener = wl_proxy_get_user_data((struct wl_proxy*)surface);
    zwlr_layer_surface_v1_destroy(surface);
    free(listener);
}

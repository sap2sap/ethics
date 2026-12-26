#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <wayland-client.h>

#include "xdg-output-client-protocol.h"

#define MAX_OUTPUTS 32

struct OutputEntry {
    uint32_t global_name;
    uint32_t version;
    struct wl_output* output;
    struct zxdg_output_v1* xdg_output;
    int32_t logical_width;
    int32_t logical_height;
    int done;
    int mode_width;
    int mode_height;
};

struct ProbeState {
    struct wl_display* display;
    struct wl_registry* registry;
    struct zxdg_output_manager_v1* manager;
    struct OutputEntry outputs[MAX_OUTPUTS];
    int output_count;
    int xdg_output_count;
    int done_count;
};

static void output_geometry(void* data, struct wl_output* output, int32_t x, int32_t y,
                            int32_t physical_width, int32_t physical_height, int32_t subpixel,
                            const char* make, const char* model, int32_t transform) {
    (void)data;
    (void)output;
    (void)x;
    (void)y;
    (void)physical_width;
    (void)physical_height;
    (void)subpixel;
    (void)make;
    (void)model;
    (void)transform;
}

static void output_mode(void* data, struct wl_output* output, uint32_t flags, int32_t width,
                        int32_t height, int32_t refresh) {
    struct OutputEntry* entry = data;
    (void)output;
    (void)flags;
    (void)refresh;
    if (entry != NULL) {
        entry->mode_width = width;
        entry->mode_height = height;
    }
}

static void output_done(void* data, struct wl_output* output) {
    (void)data;
    (void)output;
}

static void output_scale(void* data, struct wl_output* output, int32_t factor) {
    (void)data;
    (void)output;
    (void)factor;
}

static void output_name(void* data, struct wl_output* output, const char* name) {
    (void)data;
    (void)output;
    (void)name;
}

static void output_description(void* data, struct wl_output* output, const char* description) {
    (void)data;
    (void)output;
    (void)description;
}

static const struct wl_output_listener output_listener = {
    .geometry = output_geometry,
    .mode = output_mode,
    .done = output_done,
    .scale = output_scale,
    .name = output_name,
    .description = output_description,
};

static void xdg_output_logical_position(void* data, struct zxdg_output_v1* xdg_output, int32_t x,
                                        int32_t y) {
    (void)data;
    (void)xdg_output;
    (void)x;
    (void)y;
}

static void xdg_output_logical_size(void* data, struct zxdg_output_v1* xdg_output, int32_t width,
                                    int32_t height) {
    struct OutputEntry* entry = data;
    (void)xdg_output;
    if (entry != NULL) {
        entry->logical_width = width;
        entry->logical_height = height;
    }
}

static void xdg_output_done(void* data, struct zxdg_output_v1* xdg_output) {
    struct OutputEntry* entry = data;
    (void)xdg_output;
    if (entry != NULL) {
        entry->done++;
    }
}

static void xdg_output_name(void* data, struct zxdg_output_v1* xdg_output, const char* name) {
    (void)data;
    (void)xdg_output;
    (void)name;
}

static void xdg_output_description(void* data, struct zxdg_output_v1* xdg_output,
                                   const char* description) {
    (void)data;
    (void)xdg_output;
    (void)description;
}

static const struct zxdg_output_v1_listener xdg_output_listener = {
    .logical_position = xdg_output_logical_position,
    .logical_size = xdg_output_logical_size,
    .done = xdg_output_done,
    .name = xdg_output_name,
    .description = xdg_output_description,
};

static void registry_global(void* data, struct wl_registry* registry, uint32_t name,
                            const char* interface, uint32_t version) {
    struct ProbeState* state = data;
    if (strcmp(interface, "wl_output") == 0) {
        if (state->output_count >= MAX_OUTPUTS) {
            fprintf(stderr, "probe_outputs: too many wl_output globals\n");
            return;
        }
        struct OutputEntry* entry = &state->outputs[state->output_count++];
        memset(entry, 0, sizeof(*entry));
        entry->global_name = name;
        entry->version = version;
    } else if (strcmp(interface, "zxdg_output_manager_v1") == 0) {
        if (state->manager == NULL) {
            uint32_t bind_version = version < 2u ? version : 2u;
            state->manager = wl_registry_bind(registry, name, &zxdg_output_manager_v1_interface,
                                              bind_version);
        }
    }
}

static void registry_global_remove(void* data, struct wl_registry* registry, uint32_t name) {
    (void)data;
    (void)registry;
    (void)name;
}

static const struct wl_registry_listener registry_listener = {
    .global = registry_global,
    .global_remove = registry_global_remove,
};

static int parse_positive(const char* text, int* out) {
    if (text == NULL || text[0] == '\0') {
        return 0;
    }
    char* end = NULL;
    long value = strtol(text, &end, 10);
    if (end == text || *end != '\0' || value <= 0 || value > 100000) {
        return 0;
    }
    *out = (int)value;
    return 1;
}

static int parse_size(const char* text, int* width, int* height) {
    if (text == NULL) {
        return 0;
    }
    const char* sep = strchr(text, 'x');
    if (sep == NULL) {
        return 0;
    }
    char wbuf[32];
    char hbuf[32];
    size_t wlen = (size_t)(sep - text);
    size_t hlen = strlen(sep + 1);
    if (wlen == 0 || wlen >= sizeof(wbuf) || hlen == 0 || hlen >= sizeof(hbuf)) {
        return 0;
    }
    memcpy(wbuf, text, wlen);
    wbuf[wlen] = '\0';
    memcpy(hbuf, sep + 1, hlen + 1);
    return parse_positive(wbuf, width) && parse_positive(hbuf, height);
}

int main(int argc, char** argv) {
    int expect_outputs = -1;
    int expect_width = 0;
    int expect_height = 0;
    int expect_xdg = 1;

    for (int i = 1; i < argc; ++i) {
        if (strcmp(argv[i], "--expect-outputs") == 0) {
            if (i + 1 >= argc || !parse_positive(argv[i + 1], &expect_outputs)) {
                fprintf(stderr, "probe_outputs: --expect-outputs needs a positive integer\n");
                return 2;
            }
            ++i;
        } else if (strcmp(argv[i], "--expect-size") == 0) {
            if (i + 1 >= argc ||
                !parse_size(argv[i + 1], &expect_width, &expect_height)) {
                fprintf(stderr, "probe_outputs: --expect-size needs WxH\n");
                return 2;
            }
            ++i;
        } else if (strcmp(argv[i], "--no-xdg-output") == 0) {
            expect_xdg = 0;
        } else {
            fprintf(stderr, "probe_outputs: unknown argument '%s'\n", argv[i]);
            return 2;
        }
    }

    struct ProbeState state;
    memset(&state, 0, sizeof(state));

    state.display = wl_display_connect(NULL);
    if (state.display == NULL) {
        fprintf(stderr, "probe_outputs: failed to connect to Wayland display\n");
        return 1;
    }
    state.registry = wl_display_get_registry(state.display);
    if (state.registry == NULL) {
        fprintf(stderr, "probe_outputs: failed to get wl_registry\n");
        wl_display_disconnect(state.display);
        return 1;
    }
    wl_registry_add_listener(state.registry, &registry_listener, &state);
    if (wl_display_roundtrip(state.display) < 0) {
        fprintf(stderr, "probe_outputs: failed to roundtrip registry\n");
        wl_registry_destroy(state.registry);
        wl_display_disconnect(state.display);
        return 1;
    }

    if (expect_xdg && state.manager == NULL) {
        fprintf(stderr, "probe_outputs: missing zxdg_output_manager_v1 global\n");
        wl_registry_destroy(state.registry);
        wl_display_disconnect(state.display);
        return 1;
    }

    for (int i = 0; i < state.output_count; ++i) {
        struct OutputEntry* entry = &state.outputs[i];
        uint32_t bind_version = entry->version < 4u ? entry->version : 4u;
        entry->output = wl_registry_bind(state.registry, entry->global_name, &wl_output_interface,
                                         bind_version);
        if (entry->output == NULL) {
            fprintf(stderr, "probe_outputs: failed to bind wl_output %u\n", entry->global_name);
            wl_registry_destroy(state.registry);
            wl_display_disconnect(state.display);
            return 1;
        }
        wl_output_add_listener(entry->output, &output_listener, entry);
        if (state.manager != NULL) {
            entry->xdg_output =
                zxdg_output_manager_v1_get_xdg_output(state.manager, entry->output);
            if (entry->xdg_output == NULL) {
                fprintf(stderr, "probe_outputs: failed to create xdg_output %d\n", i);
                wl_registry_destroy(state.registry);
                wl_display_disconnect(state.display);
                return 1;
            }
            zxdg_output_v1_add_listener(entry->xdg_output, &xdg_output_listener, entry);
            state.xdg_output_count++;
        }
    }

    if (wl_display_roundtrip(state.display) < 0 ||
        wl_display_roundtrip(state.display) < 0) {
        fprintf(stderr, "probe_outputs: failed to roundtrip output state\n");
        wl_registry_destroy(state.registry);
        wl_display_disconnect(state.display);
        return 1;
    }

    int failed = 0;
    for (int i = 0; i < state.output_count; ++i) {
        struct OutputEntry* entry = &state.outputs[i];
        if (entry->xdg_output != NULL) {
            state.done_count += entry->done;
            if (entry->done != 1) {
                fprintf(stderr,
                        "probe_outputs: xdg_output %d got %d done events (expected 1)\n", i,
                        entry->done);
                failed = 1;
            }
            if (expect_width > 0 && expect_height > 0 &&
                (entry->logical_width != expect_width ||
                 entry->logical_height != expect_height)) {
                fprintf(stderr,
                        "probe_outputs: xdg_output %d logical size %dx%d (expected %dx%d)\n", i,
                        entry->logical_width, entry->logical_height, expect_width,
                        expect_height);
                failed = 1;
            }
        }
        if (expect_width > 0 && expect_height > 0 && entry->mode_width > 0 &&
            (entry->mode_width != expect_width || entry->mode_height != expect_height)) {
            fprintf(stderr, "probe_outputs: wl_output %d mode %dx%d (expected %dx%d)\n", i,
                    entry->mode_width, entry->mode_height, expect_width, expect_height);
            failed = 1;
        }
    }

    if (expect_outputs >= 0 && state.output_count != expect_outputs) {
        fprintf(stderr, "probe_outputs: found %d wl_output globals (expected %d)\n",
                state.output_count, expect_outputs);
        failed = 1;
    }
    if (expect_xdg) {
        if (state.xdg_output_count != state.output_count) {
            fprintf(stderr, "probe_outputs: created %d xdg_output objects for %d wl_outputs\n",
                    state.xdg_output_count, state.output_count);
            failed = 1;
        }
        if (state.done_count != state.output_count) {
            fprintf(stderr, "probe_outputs: got %d xdg_output done events for %d wl_outputs\n",
                    state.done_count, state.output_count);
            failed = 1;
        }
    }

    for (int i = 0; i < state.output_count; ++i) {
        if (state.outputs[i].xdg_output != NULL) {
            zxdg_output_v1_destroy(state.outputs[i].xdg_output);
        }
        if (state.outputs[i].output != NULL) {
            wl_output_destroy(state.outputs[i].output);
        }
    }
    if (state.manager != NULL) {
        zxdg_output_manager_v1_destroy(state.manager);
    }
    wl_registry_destroy(state.registry);
    wl_display_disconnect(state.display);

    if (failed) {
        return 1;
    }
    printf("probe_outputs: outputs=%d xdg_outputs=%d done=%d\n", state.output_count,
           state.xdg_output_count, state.done_count);
    return 0;
}

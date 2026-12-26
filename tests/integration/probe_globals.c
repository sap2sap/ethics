#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <wayland-client.h>

struct ProbeState {
    const char* required[32];
    int found[32];
    int required_count;
};

static void registry_global(void* data, struct wl_registry* registry,
                            uint32_t name, const char* interface,
                            uint32_t version) {
    struct ProbeState* state = data;
    (void)registry;
    (void)name;
    printf("%s %u\n", interface, version);
    for (int i = 0; i < state->required_count; ++i) {
        if (strcmp(interface, state->required[i]) == 0) {
            state->found[i] = 1;
        }
    }
}

static void registry_global_remove(void* data, struct wl_registry* registry,
                                   uint32_t name) {
    (void)data;
    (void)registry;
    (void)name;
}

static const struct wl_registry_listener registry_listener = {
    .global = registry_global,
    .global_remove = registry_global_remove,
};

static int add_required(struct ProbeState* state, const char* name) {
    if (state->required_count >= 32) {
        fprintf(stderr, "probe_globals: too many required globals\n");
        return 0;
    }
    state->required[state->required_count] = name;
    state->found[state->required_count] = 0;
    ++state->required_count;
    return 1;
}

int main(int argc, char** argv) {
    struct ProbeState state = {0};

    for (int i = 1; i < argc; ++i) {
        if (strcmp(argv[i], "--require-core") == 0) {
            if (!add_required(&state, "wl_compositor") ||
                !add_required(&state, "wl_subcompositor") ||
                !add_required(&state, "wl_data_device_manager")) {
                return 2;
            }
        } else if (strcmp(argv[i], "--require") == 0) {
            if (i + 1 >= argc) {
                fprintf(stderr, "probe_globals: --require needs an interface name\n");
                return 2;
            }
            if (!add_required(&state, argv[++i])) {
                return 2;
            }
        } else {
            fprintf(stderr, "probe_globals: unknown argument '%s'\n", argv[i]);
            return 2;
        }
    }

    struct wl_display* display = wl_display_connect(NULL);
    if (display == NULL) {
        fprintf(stderr, "probe_globals: failed to connect to Wayland display\n");
        return 1;
    }

    struct wl_registry* registry = wl_display_get_registry(display);
    if (registry == NULL) {
        fprintf(stderr, "probe_globals: failed to get wl_registry\n");
        wl_display_disconnect(display);
        return 1;
    }

    wl_registry_add_listener(registry, &registry_listener, &state);
    if (wl_display_roundtrip(display) < 0) {
        fprintf(stderr, "probe_globals: failed to roundtrip Wayland display\n");
        wl_registry_destroy(registry);
        wl_display_disconnect(display);
        return 1;
    }

    int missing = 0;
    for (int i = 0; i < state.required_count; ++i) {
        if (!state.found[i]) {
            fprintf(stderr, "probe_globals: missing required global: %s\n",
                    state.required[i]);
            missing = 1;
        }
    }

    wl_registry_destroy(registry);
    wl_display_disconnect(display);
    if (fflush(stdout) != 0) {
        return 1;
    }
    return missing ? 1 : 0;
}

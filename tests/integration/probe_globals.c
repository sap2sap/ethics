#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <wayland-client.h>

struct ProbeState {
    const char* required[32];
    int found[32];
    int required_count;
    struct wl_seat* seat;
    uint32_t seat_caps;
    int seat_caps_seen;
    uint32_t required_seat_caps;
    int require_seat_caps;
};

static void seat_capabilities(void* data, struct wl_seat* seat, uint32_t caps) {
    struct ProbeState* state = data;
    (void)seat;
    state->seat_caps = caps;
    state->seat_caps_seen = 1;
}

static void seat_name(void* data, struct wl_seat* seat, const char* name) {
    (void)data;
    (void)seat;
    (void)name;
}

static const struct wl_seat_listener seat_listener = {
    .capabilities = seat_capabilities,
    .name = seat_name,
};

static void registry_global(void* data, struct wl_registry* registry,
                            uint32_t name, const char* interface,
                            uint32_t version) {
    struct ProbeState* state = data;
    printf("%s %u\n", interface, version);
    for (int i = 0; i < state->required_count; ++i) {
        if (strcmp(interface, state->required[i]) == 0) {
            state->found[i] = 1;
        }
    }
    if (strcmp(interface, "wl_seat") == 0 && state->seat == NULL) {
        uint32_t bind_version = version < 5u ? version : 5u;
        state->seat = wl_registry_bind(registry, name, &wl_seat_interface,
                                       bind_version);
        if (state->seat != NULL) {
            wl_seat_add_listener(state->seat, &seat_listener, state);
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
        } else if (strcmp(argv[i], "--require-seat-caps") == 0) {
            if (i + 1 >= argc) {
                fprintf(stderr,
                        "probe_globals: --require-seat-caps needs a capability list\n");
                return 2;
            }
            const char* list = argv[++i];
            if (list[0] == '\0') {
                fprintf(stderr,
                        "probe_globals: --require-seat-caps needs a non-empty capability list\n");
                return 2;
            }
            state.require_seat_caps = 1;
            const char* p = list;
            while (*p != '\0') {
                const char* comma = strchr(p, ',');
                size_t len = comma != NULL ? (size_t)(comma - p) : strlen(p);
                if (len == 8 && strncmp(p, "keyboard", len) == 0) {
                    state.required_seat_caps |= WL_SEAT_CAPABILITY_KEYBOARD;
                } else if (len == 7 && strncmp(p, "pointer", len) == 0) {
                    state.required_seat_caps |= WL_SEAT_CAPABILITY_POINTER;
                } else if (len == 5 && strncmp(p, "touch", len) == 0) {
                    state.required_seat_caps |= WL_SEAT_CAPABILITY_TOUCH;
                } else {
                    fprintf(stderr,
                            "probe_globals: unknown seat capability '%.*s'\n",
                            (int)len, p);
                    return 2;
                }
                if (comma == NULL) {
                    break;
                }
                p = comma + 1;
                if (*p == '\0') {
                    fprintf(stderr,
                            "probe_globals: empty seat capability in '%s'\n",
                            list);
                    return 2;
                }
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
    if (state.require_seat_caps) {
        if (state.seat == NULL) {
            fprintf(stderr, "probe_globals: missing required global: wl_seat\n");
            missing = 1;
        } else {
            if (wl_display_roundtrip(display) < 0) {
                fprintf(stderr, "probe_globals: failed seat roundtrip\n");
                wl_seat_destroy(state.seat);
                wl_registry_destroy(registry);
                wl_display_disconnect(display);
                return 1;
            }
            printf("seat-caps 0x%x\n", state.seat_caps);
            if (!state.seat_caps_seen ||
                (state.seat_caps & state.required_seat_caps) !=
                    state.required_seat_caps) {
                fprintf(stderr,
                        "probe_globals: wl_seat capabilities 0x%x missing required 0x%x\n",
                        state.seat_caps, state.required_seat_caps);
                missing = 1;
            }
        }
    }

    if (state.seat != NULL) {
        wl_seat_destroy(state.seat);
    }
    wl_registry_destroy(registry);
    wl_display_disconnect(display);
    if (fflush(stdout) != 0) {
        return 1;
    }
    return missing ? 1 : 0;
}

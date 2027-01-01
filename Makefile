CC ?= cc
CXX ?= c++
PKG_CONFIG ?= pkg-config

V ?= 0
ifeq ($(V),1)
Q :=
else
Q := @
endif

SAN ?= 0
ifeq ($(SAN),1)
SAN_FLAGS := -fsanitize=address,undefined -fno-omit-frame-pointer
else
SAN_FLAGS :=
endif

BUILD_DIR := build
MODULES_H := config/modules.h
MODULES_DEFAULT_H := config/modules.default.h
MODULES_MK := build/generated/modules.mk

VERSION ?= 0.1.0-dev
REPO_URL ?= https://github.com/sap2sap/ethics
BUG_REPORT_URL ?= https://github.com/sap2sap/ethics/issues/new
VERSION_H := $(BUILD_DIR)/generated/version.hpp
SHADER_SOURCES := shaders/common/quad.vert shaders/window/surface.frag \
	shaders/window/surface_external.frag
SHADERS_H := $(BUILD_DIR)/generated/shaders.hpp

-include $(MODULES_MK)

MODULE_NAMES := MOD_LAYOUT_DWINDLE MOD_LAYOUT_CANVAS MOD_LAYOUT_MONOCLE MOD_ANIMATIONS \
	MOD_ROUNDING MOD_GRADIENT_BORDER MOD_SHADOWS MOD_BLUR MOD_IPC MOD_XWAYLAND
MOD_DEFINES := $(foreach mod,$(MODULE_NAMES),-D$(mod)=$($(mod)))

WLR_OPTIONAL_PKGS ?=
ifeq ($(MOD_XWAYLAND),1)
WLR_OPTIONAL_PKGS += xcb xcb-errors
endif
PKGS := wlroots-0.20 wayland-server xkbcommon pixman-1 egl glesv2 $(WLR_OPTIONAL_PKGS)
PKG_CFLAGS := $(shell $(PKG_CONFIG) --cflags $(PKGS))
PKG_LIBS := $(shell $(PKG_CONFIG) --libs $(PKGS))
WAYLAND_CLIENT_CFLAGS := $(shell $(PKG_CONFIG) --cflags wayland-client)
WAYLAND_CLIENT_LIBS := $(shell $(PKG_CONFIG) --libs wayland-client)
WAYLAND_SERVER_CFLAGS := $(shell $(PKG_CONFIG) --cflags wayland-server xkbcommon)
WAYLAND_SERVER_LIBS := $(shell $(PKG_CONFIG) --libs wayland-server xkbcommon)
WAYLAND_PROTOCOLS_DIR := $(shell $(PKG_CONFIG) --variable=pkgdatadir wayland-protocols)
WAYLAND_SCANNER ?= wayland-scanner
XDG_OUTPUT_XML := $(WAYLAND_PROTOCOLS_DIR)/unstable/xdg-output/xdg-output-unstable-v1.xml
XDG_OUTPUT_HEADER := $(BUILD_DIR)/generated/xdg-output-client-protocol.h
XDG_OUTPUT_CODE := $(BUILD_DIR)/generated/xdg-output-protocol.c
XDG_SHELL_XML := $(WAYLAND_PROTOCOLS_DIR)/stable/xdg-shell/xdg-shell.xml
XDG_SHELL_SERVER_HEADER := $(BUILD_DIR)/generated/protocols/xdg-shell-server-protocol.h
XDG_SHELL_CLIENT_HEADER := $(BUILD_DIR)/generated/protocols/xdg-shell-client-protocol.h
XDG_SHELL_CODE := $(BUILD_DIR)/generated/protocols/xdg-shell-protocol.c
XDG_DECORATION_XML := $(WAYLAND_PROTOCOLS_DIR)/unstable/xdg-decoration/xdg-decoration-unstable-v1.xml
XDG_DECORATION_CLIENT_HEADER := $(BUILD_DIR)/generated/protocols/xdg-decoration-unstable-v1-client-protocol.h
XDG_DECORATION_CODE := $(BUILD_DIR)/generated/protocols/xdg-decoration-unstable-v1-protocol.c
WLR_PREFIX := $(shell $(PKG_CONFIG) --variable=prefix wlroots-0.20)
WLR_PROTOCOLS_DIR ?= $(or $(shell $(PKG_CONFIG) --variable=pkgdatadir wlr-protocols 2>/dev/null),$(WLR_PREFIX)/share/wlr-protocols)
WLR_LAYER_SHELL_XML := $(WLR_PROTOCOLS_DIR)/unstable/wlr-layer-shell-unstable-v1.xml
WLR_LAYER_SHELL_SERVER_HEADER := $(BUILD_DIR)/generated/protocols/wlr-layer-shell-unstable-v1-server-protocol.h
WLR_LAYER_SHELL_PROTOCOL_HEADER := $(BUILD_DIR)/generated/protocols/wlr-layer-shell-unstable-v1-protocol.h
WLR_LAYER_SHELL_CLIENT_HEADER := $(BUILD_DIR)/generated/protocols/wlr-layer-shell-unstable-v1-client-protocol.h
WLR_LAYER_SHELL_CODE := $(BUILD_DIR)/generated/protocols/wlr-layer-shell-unstable-v1-protocol.c
PROTOCOL_TARGETS := $(XDG_SHELL_SERVER_HEADER) $(XDG_SHELL_CLIENT_HEADER) \
	$(XDG_SHELL_CODE) $(XDG_DECORATION_CLIENT_HEADER) \
	$(XDG_DECORATION_CODE) $(WLR_LAYER_SHELL_SERVER_HEADER) \
	$(WLR_LAYER_SHELL_PROTOCOL_HEADER) $(WLR_LAYER_SHELL_CLIENT_HEADER) \
	$(WLR_LAYER_SHELL_CODE)

TOML_CPPFLAGS := -isystem third_party
TOML_LIBS :=

WARN_FLAGS := -Wall -Wextra -Wpedantic
DEP_FLAGS := -MMD -MP
CPPFLAGS := -Iinclude -I$(BUILD_DIR)/generated $(PKG_CFLAGS)
CFLAGS := -std=c11 $(WARN_FLAGS) $(DEP_FLAGS) -DWLR_USE_UNSTABLE $(MOD_DEFINES) $(SAN_FLAGS)
CXXFLAGS := -std=c++20 $(WARN_FLAGS) $(DEP_FLAGS) $(MOD_DEFINES) $(SAN_FLAGS) $(TOML_CPPFLAGS)
LDFLAGS := $(SAN_FLAGS)
LDLIBS := $(PKG_LIBS) $(TOML_LIBS)

CORE_CPP_SOURCES ?= src/util/log.cpp src/util/log_c.cpp src/util/ansi.cpp src/util/error_lines.cpp src/util/os_release.cpp src/util/xdg_runtime.cpp src/app/lsan.cpp src/app/banner.cpp src/app/lifecycle.cpp src/app/server.cpp src/config/config.cpp src/config/file_read.cpp src/config/parse.cpp src/config/validate.cpp src/config/modules.cpp src/config/load.cpp src/config/active.cpp src/config/watcher.cpp src/config/reload.cpp src/core/output.cpp src/camera/transform.cpp src/core/view_registry.cpp src/core/view_ops.cpp src/core/hit_test.cpp src/core/action.cpp src/core/bindings.cpp src/core/pointer.cpp
INPUT_CPP_SOURCES ?=
RENDER_BASE_CPP_SOURCES ?= src/render/shader_library.cpp src/render/capabilities.cpp src/render/matrix.cpp src/render/gles2/quad.cpp src/render/gles2/gl_state.cpp src/render/gles2/renderer.cpp src/render/output_target.cpp src/render/render_scene.cpp
WLR_BRIDGE_BASE_C_SOURCES ?= src/platform/wlroots/bridge.c src/platform/wlroots/backend.c src/platform/wlroots/output.c src/platform/wlroots/renderer.c src/platform/wlroots/render.c src/platform/wlroots/compositor.c src/platform/wlroots/surface.c src/platform/wlroots/xdg_shell.c src/platform/wlroots/layer_shell.c src/platform/wlroots/screencopy.c src/platform/wlroots/cursor.c src/platform/wlroots/seat.c src/platform/wlroots/input.c
LAYOUT_DWINDLE_CPP_SOURCES ?=
LAYOUT_CANVAS_CPP_SOURCES ?=
LAYOUT_MONOCLE_CPP_SOURCES ?=
ANIMATIONS_CPP_SOURCES ?=
ROUNDING_CPP_SOURCES ?=
GRADIENT_BORDER_CPP_SOURCES ?=
SHADOWS_CPP_SOURCES ?=
BLUR_CPP_SOURCES ?=
IPC_CPP_SOURCES ?=
XWAYLAND_C_SOURCES ?=

C_SOURCES ?= $(WLR_BRIDGE_BASE_C_SOURCES)
CPP_SOURCES ?= $(CORE_CPP_SOURCES) $(INPUT_CPP_SOURCES) $(RENDER_BASE_CPP_SOURCES) src/main.cpp

ifeq ($(MOD_LAYOUT_DWINDLE),1)
CPP_SOURCES += $(LAYOUT_DWINDLE_CPP_SOURCES)
endif
ifeq ($(MOD_LAYOUT_CANVAS),1)
CPP_SOURCES += $(LAYOUT_CANVAS_CPP_SOURCES)
endif
ifeq ($(MOD_LAYOUT_MONOCLE),1)
CPP_SOURCES += $(LAYOUT_MONOCLE_CPP_SOURCES)
endif
ifeq ($(MOD_ANIMATIONS),1)
CPP_SOURCES += $(ANIMATIONS_CPP_SOURCES)
endif
ifeq ($(MOD_ROUNDING),1)
CPP_SOURCES += $(ROUNDING_CPP_SOURCES)
endif
ifeq ($(MOD_GRADIENT_BORDER),1)
CPP_SOURCES += $(GRADIENT_BORDER_CPP_SOURCES)
endif
ifeq ($(MOD_SHADOWS),1)
CPP_SOURCES += $(SHADOWS_CPP_SOURCES)
endif
ifeq ($(MOD_BLUR),1)
CPP_SOURCES += $(BLUR_CPP_SOURCES)
endif
ifeq ($(MOD_IPC),1)
CPP_SOURCES += $(IPC_CPP_SOURCES)
endif
ifeq ($(MOD_XWAYLAND),1)
C_SOURCES += $(XWAYLAND_C_SOURCES)
endif

OBJ_DIR := $(BUILD_DIR)/obj
BIN := $(BUILD_DIR)/ethics
OBJECTS = $(addprefix $(OBJ_DIR)/,$(addsuffix .o,$(C_SOURCES) $(CPP_SOURCES)))
DEPS = $(OBJECTS:.o=.d)

TEST_CONFIG_SOURCE := tests/unit/test_config.cpp
TEST_CONFIG_BIN := $(BUILD_DIR)/tests/test_config
TEST_CONFIG_OBJECTS = $(addprefix $(OBJ_DIR)/,$(addsuffix .o,$(C_SOURCES) $(filter-out src/main.cpp,$(CPP_SOURCES)) $(TEST_CONFIG_SOURCE)))
TEST_BANNER_SOURCE := tests/unit/test_banner.cpp
TEST_BANNER_BIN := $(BUILD_DIR)/tests/test_banner
TEST_BANNER_OBJECTS = $(addprefix $(OBJ_DIR)/,$(addsuffix .o,$(C_SOURCES) $(filter-out src/main.cpp,$(CPP_SOURCES)) $(TEST_BANNER_SOURCE)))
TEST_SERVER_SOURCE := tests/unit/test_server.cpp
TEST_SERVER_BIN := $(BUILD_DIR)/tests/test_server
TEST_SERVER_OBJECTS = $(addprefix $(OBJ_DIR)/,$(addsuffix .o,$(C_SOURCES) $(filter-out src/main.cpp,$(CPP_SOURCES)) $(TEST_SERVER_SOURCE)))
TEST_OUTPUT_SOURCE := tests/unit/test_output.cpp
TEST_OUTPUT_BIN := $(BUILD_DIR)/tests/test_output
TEST_OUTPUT_OBJECTS = $(addprefix $(OBJ_DIR)/,$(addsuffix .o,$(C_SOURCES) $(filter-out src/main.cpp,$(CPP_SOURCES)) $(TEST_OUTPUT_SOURCE)))
TEST_SURFACE_SOURCE := tests/unit/test_surface.cpp
TEST_SURFACE_BIN := $(BUILD_DIR)/tests/test_surface
TEST_SURFACE_OBJECTS = $(addprefix $(OBJ_DIR)/,$(addsuffix .o,$(C_SOURCES) $(filter-out src/main.cpp,$(CPP_SOURCES)) $(TEST_SURFACE_SOURCE)))
TEST_XDG_SHELL_SOURCE := tests/unit/test_xdg_shell.cpp
TEST_XDG_SHELL_BIN := $(BUILD_DIR)/tests/test_xdg_shell
TEST_XDG_SHELL_OBJECTS = $(addprefix $(OBJ_DIR)/,$(addsuffix .o,$(C_SOURCES) $(filter-out src/main.cpp,$(CPP_SOURCES)) $(TEST_XDG_SHELL_SOURCE) $(XDG_SHELL_CODE) $(XDG_DECORATION_CODE)))
TEST_LAYER_SHELL_SOURCE := tests/unit/test_layer_shell.cpp
TEST_LAYER_SHELL_GLUE_SOURCE := tests/unit/layer_shell_client_glue.c
TEST_LAYER_SHELL_BIN := $(BUILD_DIR)/tests/test_layer_shell
TEST_LAYER_SHELL_OBJECTS = $(addprefix $(OBJ_DIR)/,$(addsuffix .o,$(C_SOURCES) $(filter-out src/main.cpp,$(CPP_SOURCES)) $(TEST_LAYER_SHELL_SOURCE) $(TEST_LAYER_SHELL_GLUE_SOURCE) $(WLR_LAYER_SHELL_CODE) $(XDG_SHELL_CODE)))
TEST_RUN_IN_GL_SOURCE := tests/unit/test_run_in_gl.cpp
TEST_RUN_IN_GL_BIN := $(BUILD_DIR)/tests/test_run_in_gl
TEST_RUN_IN_GL_OBJECTS = $(addprefix $(OBJ_DIR)/,$(addsuffix .o,$(C_SOURCES) $(filter-out src/main.cpp,$(CPP_SOURCES)) $(TEST_RUN_IN_GL_SOURCE)))
TEST_VIEW_REGISTRY_SOURCE := tests/unit/test_view_registry.cpp
TEST_VIEW_REGISTRY_BIN := $(BUILD_DIR)/tests/test_view_registry
TEST_VIEW_REGISTRY_OBJECTS = $(addprefix $(OBJ_DIR)/,$(addsuffix .o,$(C_SOURCES) $(filter-out src/main.cpp,$(CPP_SOURCES)) $(TEST_VIEW_REGISTRY_SOURCE)))
TEST_FOCUS_SOURCE := tests/unit/test_focus.cpp
TEST_FOCUS_BIN := $(BUILD_DIR)/tests/test_focus
TEST_FOCUS_OBJECTS = $(addprefix $(OBJ_DIR)/,$(addsuffix .o,$(C_SOURCES) $(filter-out src/main.cpp,$(CPP_SOURCES)) $(TEST_FOCUS_SOURCE)))
TEST_WORKSPACE_SOURCE := tests/unit/test_workspace.cpp
TEST_WORKSPACE_BIN := $(BUILD_DIR)/tests/test_workspace
TEST_WORKSPACE_OBJECTS = $(addprefix $(OBJ_DIR)/,$(addsuffix .o,$(C_SOURCES) $(filter-out src/main.cpp,$(CPP_SOURCES)) $(TEST_WORKSPACE_SOURCE)))
TEST_WORKSPACE_OPS_SOURCE := tests/unit/test_workspace_ops.cpp
TEST_WORKSPACE_OPS_BIN := $(BUILD_DIR)/tests/test_workspace_ops
TEST_WORKSPACE_OPS_OBJECTS = $(addprefix $(OBJ_DIR)/,$(addsuffix .o,$(C_SOURCES) $(filter-out src/main.cpp,$(CPP_SOURCES)) $(TEST_WORKSPACE_OPS_SOURCE)))
TEST_VIEW_OPS_SOURCE := tests/unit/test_view_ops.cpp
TEST_VIEW_OPS_BIN := $(BUILD_DIR)/tests/test_view_ops
TEST_VIEW_OPS_OBJECTS = $(addprefix $(OBJ_DIR)/,$(addsuffix .o,$(C_SOURCES) $(filter-out src/main.cpp,$(CPP_SOURCES)) $(TEST_VIEW_OPS_SOURCE)))
TEST_ZORDER_SOURCE := tests/unit/test_zorder.cpp
TEST_ZORDER_BIN := $(BUILD_DIR)/tests/test_zorder
TEST_ZORDER_OBJECTS = $(addprefix $(OBJ_DIR)/,$(addsuffix .o,$(C_SOURCES) $(filter-out src/main.cpp,$(CPP_SOURCES)) $(TEST_ZORDER_SOURCE)))
TEST_OUTPUT_WORKSPACE_SOURCE := tests/unit/test_output_workspace.cpp
TEST_OUTPUT_WORKSPACE_BIN := $(BUILD_DIR)/tests/test_output_workspace
TEST_OUTPUT_WORKSPACE_OBJECTS = $(addprefix $(OBJ_DIR)/,$(addsuffix .o,$(C_SOURCES) $(filter-out src/main.cpp,$(CPP_SOURCES)) $(TEST_OUTPUT_WORKSPACE_SOURCE)))
TEST_ACTION_SOURCE := tests/unit/test_action.cpp
TEST_ACTION_BIN := $(BUILD_DIR)/tests/test_action
TEST_ACTION_OBJECTS = $(addprefix $(OBJ_DIR)/,$(addsuffix .o,$(C_SOURCES) $(filter-out src/main.cpp,$(CPP_SOURCES)) $(TEST_ACTION_SOURCE)))
TEST_BINDINGS_SOURCE := tests/unit/test_bindings.cpp
TEST_BINDINGS_BIN := $(BUILD_DIR)/tests/test_bindings
TEST_BINDINGS_OBJECTS = $(addprefix $(OBJ_DIR)/,$(addsuffix .o,$(C_SOURCES) $(filter-out src/main.cpp,$(CPP_SOURCES)) $(TEST_BINDINGS_SOURCE)))
TEST_TYPES_SOURCE := tests/unit/test_types.cpp
TEST_TYPES_BIN := $(BUILD_DIR)/tests/test_types
TEST_TYPES_OBJECTS = $(addprefix $(OBJ_DIR)/,$(addsuffix .o,$(C_SOURCES) $(filter-out src/main.cpp,$(CPP_SOURCES)) $(TEST_TYPES_SOURCE)))
TEST_VIEW_SOURCE := tests/unit/test_view.cpp
TEST_VIEW_BIN := $(BUILD_DIR)/tests/test_view
TEST_VIEW_OBJECTS = $(addprefix $(OBJ_DIR)/,$(addsuffix .o,$(C_SOURCES) $(filter-out src/main.cpp,$(CPP_SOURCES)) $(TEST_VIEW_SOURCE)))
TEST_SEAT_SOURCE := tests/unit/test_seat.cpp
TEST_SEAT_BIN := $(BUILD_DIR)/tests/test_seat
TEST_SEAT_OBJECTS = $(addprefix $(OBJ_DIR)/,$(addsuffix .o,$(C_SOURCES) $(filter-out src/main.cpp,$(CPP_SOURCES)) $(TEST_SEAT_SOURCE)))
TEST_HIT_TEST_SOURCE := tests/unit/test_hit_test.cpp
TEST_HIT_TEST_BIN := $(BUILD_DIR)/tests/test_hit_test
TEST_HIT_TEST_OBJECTS = $(addprefix $(OBJ_DIR)/,$(addsuffix .o,$(C_SOURCES) $(filter-out src/main.cpp,$(CPP_SOURCES)) $(TEST_HIT_TEST_SOURCE)))
TEST_POINTER_SOURCE := tests/unit/test_pointer.cpp
TEST_POINTER_BIN := $(BUILD_DIR)/tests/test_pointer
TEST_POINTER_OBJECTS = $(addprefix $(OBJ_DIR)/,$(addsuffix .o,$(C_SOURCES) $(filter-out src/main.cpp,$(CPP_SOURCES)) $(TEST_POINTER_SOURCE)))
TEST_TRANSFORM_SOURCE := tests/unit/test_transform.cpp
TEST_TRANSFORM_BIN := $(BUILD_DIR)/tests/test_transform
TEST_TRANSFORM_OBJECTS = $(addprefix $(OBJ_DIR)/,$(addsuffix .o,$(C_SOURCES) $(filter-out src/main.cpp,$(CPP_SOURCES)) $(TEST_TRANSFORM_SOURCE)))
TEST_CAMERA_SOURCE := tests/unit/test_camera.cpp
TEST_CAMERA_BIN := $(BUILD_DIR)/tests/test_camera
TEST_CAMERA_OBJECTS = $(addprefix $(OBJ_DIR)/,$(addsuffix .o,$(C_SOURCES) $(filter-out src/main.cpp,$(CPP_SOURCES)) $(TEST_CAMERA_SOURCE)))
TEST_CAMERA_OPS_SOURCE := tests/unit/test_camera_ops.cpp
TEST_CAMERA_OPS_BIN := $(BUILD_DIR)/tests/test_camera_ops
TEST_CAMERA_OPS_OBJECTS = $(addprefix $(OBJ_DIR)/,$(addsuffix .o,$(C_SOURCES) $(filter-out src/main.cpp,$(CPP_SOURCES)) $(TEST_CAMERA_OPS_SOURCE)))
TEST_TWEEN_SOURCE := tests/unit/test_tween.cpp
TEST_TWEEN_BIN := $(BUILD_DIR)/tests/test_tween
TEST_TWEEN_OBJECTS = $(addprefix $(OBJ_DIR)/,$(addsuffix .o,$(C_SOURCES) $(filter-out src/main.cpp,$(CPP_SOURCES)) $(TEST_TWEEN_SOURCE)))
TEST_CAMERA_COMMANDS_SOURCE := tests/unit/test_camera_commands.cpp
TEST_CAMERA_COMMANDS_BIN := $(BUILD_DIR)/tests/test_camera_commands
TEST_CAMERA_COMMANDS_OBJECTS = $(addprefix $(OBJ_DIR)/,$(addsuffix .o,$(C_SOURCES) $(filter-out src/main.cpp,$(CPP_SOURCES)) $(TEST_CAMERA_COMMANDS_SOURCE)))
TEST_RENDER_SCENE_SOURCE := tests/unit/test_render_scene.cpp
TEST_RENDER_SCENE_BIN := $(BUILD_DIR)/tests/test_render_scene
TEST_RENDER_SCENE_OBJECTS = $(addprefix $(OBJ_DIR)/,$(addsuffix .o,$(C_SOURCES) $(filter-out src/main.cpp,$(CPP_SOURCES)) $(TEST_RENDER_SCENE_SOURCE)))
TEST_PROBE_SOURCE := tests/integration/probe_globals.c
TEST_PROBE_BIN := $(BUILD_DIR)/tests/probe_globals
TEST_PROBE_OBJECTS = $(addprefix $(OBJ_DIR)/,$(addsuffix .o,$(TEST_PROBE_SOURCE)))
TEST_PROBE_OUTPUTS_SOURCE := tests/integration/probe_outputs.c
TEST_PROBE_OUTPUTS_BIN := $(BUILD_DIR)/tests/probe_outputs
TEST_PROBE_OUTPUTS_OBJECTS = $(addprefix $(OBJ_DIR)/,$(addsuffix .o,$(TEST_PROBE_OUTPUTS_SOURCE) $(XDG_OUTPUT_CODE)))
FAKE_HOST_SOURCE := tests/integration/fake_host_wayland.c
FAKE_HOST_BIN := $(BUILD_DIR)/tests/fake_host_wayland
FAKE_HOST_OBJECTS = $(addprefix $(OBJ_DIR)/,$(addsuffix .o,$(FAKE_HOST_SOURCE) $(XDG_SHELL_CODE)))
TEST_EXTRA_UNIT_DEFS := \
	VIEW_REGISTRY FOCUS WORKSPACE WORKSPACE_OPS VIEW_OPS ZORDER \
	OUTPUT_WORKSPACE ACTION BINDINGS TYPES VIEW SEAT CAMERA_COMMANDS RENDER_SCENE \
	TRANSFORM CAMERA CAMERA_OPS TWEEN HIT_TEST POINTER
TEST_OBJECTS = $(TEST_CONFIG_OBJECTS) $(TEST_BANNER_OBJECTS) $(TEST_SERVER_OBJECTS) $(TEST_OUTPUT_OBJECTS) $(TEST_SURFACE_OBJECTS) $(TEST_XDG_SHELL_OBJECTS) $(TEST_LAYER_SHELL_OBJECTS) $(if $(wildcard $(TEST_RUN_IN_GL_SOURCE)),$(TEST_RUN_IN_GL_OBJECTS),) $(foreach t,$(TEST_EXTRA_UNIT_DEFS),$(if $(wildcard $(TEST_$(t)_SOURCE)),$(TEST_$(t)_OBJECTS),)) $(TEST_PROBE_OBJECTS) $(TEST_PROBE_OUTPUTS_OBJECTS) $(if $(wildcard $(FAKE_HOST_SOURCE)),$(FAKE_HOST_OBJECTS),)
TEST_BINS := $(TEST_CONFIG_BIN) $(TEST_BANNER_BIN) $(TEST_SERVER_BIN) $(TEST_OUTPUT_BIN) $(TEST_SURFACE_BIN) $(TEST_XDG_SHELL_BIN) $(TEST_LAYER_SHELL_BIN) $(if $(wildcard $(TEST_RUN_IN_GL_SOURCE)),$(TEST_RUN_IN_GL_BIN),) $(foreach t,$(TEST_EXTRA_UNIT_DEFS),$(if $(wildcard $(TEST_$(t)_SOURCE)),$(TEST_$(t)_BIN),))
TEST_EXTRA_RUNS := $(foreach t,$(TEST_EXTRA_UNIT_DEFS),$(if $(wildcard $(TEST_$(t)_SOURCE)),./$(TEST_$(t)_BIN),))
TEST_DEPS = $(TEST_OBJECTS:.o=.d)
TEST_STAGE5_SCRIPT := tests/integration/test_stage5.sh
TEST_STAGE6_SCRIPT := tests/integration/test_stage6.sh
TEST_STAGE10_SCRIPT := $(wildcard tests/integration/test_stage10_gate.sh)
TEST_STAGE11_SCRIPT := $(wildcard tests/integration/test_stage11_gate.sh)

BIN_TARGET = $(if $(wildcard src/main.cpp),$(if $(strip $(OBJECTS)),$(BIN),),)
PROBE_TARGET = $(if $(wildcard $(TEST_PROBE_SOURCE)),$(TEST_PROBE_BIN),)
PROBE_OUTPUTS_TARGET = $(if $(wildcard $(TEST_PROBE_OUTPUTS_SOURCE)),$(TEST_PROBE_OUTPUTS_BIN),)
FAKE_HOST_TARGET = $(if $(wildcard $(FAKE_HOST_SOURCE)),$(FAKE_HOST_BIN),)

.PHONY: all clean test
all: $(BUILD_DIR) $(MODULES_MK) $(VERSION_H) $(SHADERS_H) $(PROTOCOL_TARGETS) $(OBJECTS) $(BIN_TARGET) $(PROBE_TARGET) $(PROBE_OUTPUTS_TARGET) $(FAKE_HOST_TARGET)

$(OBJECTS) $(TEST_OBJECTS): $(MODULES_H)

$(OBJ_DIR)/$(TEST_PROBE_SOURCE:.c=.c.o): CPPFLAGS += $(WAYLAND_CLIENT_CFLAGS)
$(OBJ_DIR)/$(TEST_PROBE_OUTPUTS_SOURCE:.c=.c.o): CPPFLAGS += $(WAYLAND_CLIENT_CFLAGS) -I$(BUILD_DIR)/generated
$(OBJ_DIR)/$(TEST_PROBE_OUTPUTS_SOURCE:.c=.c.o): $(XDG_OUTPUT_HEADER)
$(OBJ_DIR)/$(TEST_SURFACE_SOURCE:.cpp=.cpp.o): CPPFLAGS += $(WAYLAND_CLIENT_CFLAGS)
$(OBJ_DIR)/$(TEST_XDG_SHELL_SOURCE:.cpp=.cpp.o): CPPFLAGS += $(WAYLAND_CLIENT_CFLAGS) -I$(BUILD_DIR)/generated/protocols
$(OBJ_DIR)/$(TEST_XDG_SHELL_SOURCE:.cpp=.cpp.o): $(XDG_SHELL_CLIENT_HEADER) $(XDG_DECORATION_CLIENT_HEADER)
$(OBJ_DIR)/$(TEST_LAYER_SHELL_SOURCE:.cpp=.cpp.o): CPPFLAGS += $(WAYLAND_CLIENT_CFLAGS)
$(OBJ_DIR)/$(TEST_LAYER_SHELL_GLUE_SOURCE:.c=.c.o): CPPFLAGS += $(WAYLAND_CLIENT_CFLAGS) -I$(BUILD_DIR)/generated/protocols
$(OBJ_DIR)/$(TEST_LAYER_SHELL_GLUE_SOURCE:.c=.c.o): $(WLR_LAYER_SHELL_CLIENT_HEADER)
$(OBJ_DIR)/src/platform/wlroots/layer_shell.c.o: CPPFLAGS += -I$(BUILD_DIR)/generated/protocols
$(OBJ_DIR)/src/platform/wlroots/layer_shell.c.o: $(WLR_LAYER_SHELL_PROTOCOL_HEADER)
$(OBJ_DIR)/$(WLR_LAYER_SHELL_CODE:.c=.c.o): CPPFLAGS += -I$(BUILD_DIR)/generated/protocols
$(OBJ_DIR)/$(XDG_OUTPUT_CODE:.c=.c.o): CPPFLAGS += $(WAYLAND_CLIENT_CFLAGS) -I$(BUILD_DIR)/generated
$(OBJ_DIR)/$(FAKE_HOST_SOURCE:.c=.c.o): CPPFLAGS += $(WAYLAND_SERVER_CFLAGS) -I$(BUILD_DIR)/generated/protocols
$(OBJ_DIR)/$(FAKE_HOST_SOURCE:.c=.c.o): $(XDG_SHELL_SERVER_HEADER)
$(OBJ_DIR)/$(XDG_SHELL_CODE:.c=.c.o): CPPFLAGS += $(WAYLAND_SERVER_CFLAGS)
$(OBJ_DIR)/$(XDG_DECORATION_CODE:.c=.c.o): CPPFLAGS += $(WAYLAND_SERVER_CFLAGS) -I$(BUILD_DIR)/generated/protocols

$(XDG_OUTPUT_HEADER): $(XDG_OUTPUT_XML)
	$(Q)mkdir -p $(@D)
	$(Q)$(WAYLAND_SCANNER) client-header $< $@

$(XDG_OUTPUT_CODE): $(XDG_OUTPUT_XML)
	$(Q)mkdir -p $(@D)
	$(Q)$(WAYLAND_SCANNER) private-code $< $@

$(XDG_SHELL_SERVER_HEADER): $(XDG_SHELL_XML)
	$(Q)mkdir -p $(@D)
	$(Q)$(WAYLAND_SCANNER) server-header $< $@

$(XDG_SHELL_CLIENT_HEADER): $(XDG_SHELL_XML)
	$(Q)mkdir -p $(@D)
	$(Q)$(WAYLAND_SCANNER) client-header $< $@

$(XDG_SHELL_CODE): $(XDG_SHELL_XML)
	$(Q)mkdir -p $(@D)
	$(Q)$(WAYLAND_SCANNER) private-code $< $@

$(XDG_DECORATION_CLIENT_HEADER): $(XDG_DECORATION_XML)
	$(Q)mkdir -p $(@D)
	$(Q)$(WAYLAND_SCANNER) client-header $< $@

$(XDG_DECORATION_CODE): $(XDG_DECORATION_XML)
	$(Q)mkdir -p $(@D)
	$(Q)$(WAYLAND_SCANNER) private-code $< $@

$(WLR_LAYER_SHELL_SERVER_HEADER): $(WLR_LAYER_SHELL_XML)
	$(Q)mkdir -p $(@D)
	$(Q)$(WAYLAND_SCANNER) server-header $< $@

$(WLR_LAYER_SHELL_PROTOCOL_HEADER): $(WLR_LAYER_SHELL_XML)
	$(Q)mkdir -p $(@D)
	$(Q)$(WAYLAND_SCANNER) server-header $< $@

$(WLR_LAYER_SHELL_CLIENT_HEADER): $(WLR_LAYER_SHELL_XML)
	$(Q)mkdir -p $(@D)
	$(Q)$(WAYLAND_SCANNER) client-header $< $@

$(WLR_LAYER_SHELL_CODE): $(WLR_LAYER_SHELL_XML)
	$(Q)mkdir -p $(@D)
	$(Q)$(WAYLAND_SCANNER) private-code $< $@

$(BUILD_DIR):
	$(Q)mkdir -p $@

$(MODULES_H): | $(MODULES_DEFAULT_H)
	$(Q)cp $(MODULES_DEFAULT_H) $@

$(MODULES_MK): $(MODULES_H) scripts/gen_modules_mk.py
	$(Q)mkdir -p $(@D)
	python3 scripts/gen_modules_mk.py $(MODULES_H) $@

$(VERSION_H): scripts/gen_version.py Makefile
	$(Q)mkdir -p $(@D)
	ETHICS_VERSION='$(VERSION)' ETHICS_REPO_URL='$(REPO_URL)' \
	ETHICS_BUG_REPORT_URL='$(BUG_REPORT_URL)' \
	python3 scripts/gen_version.py $@

$(SHADERS_H): scripts/embed_shaders.py $(SHADER_SOURCES)
	$(Q)mkdir -p $(@D)
	$(Q)python3 scripts/embed_shaders.py $@ $(SHADER_SOURCES)

$(OBJ_DIR)/src/render/shader_library.cpp.o: $(SHADERS_H)

$(OBJ_DIR)/%.c.o: %.c
	$(Q)mkdir -p $(@D)
	$(Q)$(CC) $(CPPFLAGS) $(CFLAGS) -c $< -o $@

$(OBJ_DIR)/%.cpp.o: %.cpp $(VERSION_H)
	$(Q)mkdir -p $(@D)
	$(Q)$(CXX) $(CPPFLAGS) $(CXXFLAGS) -c $< -o $@

ifneq ($(BIN_TARGET),)
$(BIN): $(OBJECTS)
	$(Q)mkdir -p $(@D)
	$(Q)$(CXX) $(LDFLAGS) $(OBJECTS) -o $@ $(LDLIBS)
endif

ifneq ($(wildcard $(TEST_CONFIG_SOURCE)),)
$(TEST_CONFIG_BIN): $(TEST_CONFIG_OBJECTS)
	$(Q)mkdir -p $(@D)
	$(Q)$(CXX) $(LDFLAGS) $(TEST_CONFIG_OBJECTS) -o $@ $(LDLIBS)
endif

ifneq ($(wildcard $(TEST_BANNER_SOURCE)),)
$(TEST_BANNER_BIN): $(TEST_BANNER_OBJECTS)
	$(Q)mkdir -p $(@D)
	$(Q)$(CXX) $(LDFLAGS) $(TEST_BANNER_OBJECTS) -o $@ $(LDLIBS)
endif

ifneq ($(wildcard $(TEST_SERVER_SOURCE)),)
$(TEST_SERVER_BIN): $(TEST_SERVER_OBJECTS)
	$(Q)mkdir -p $(@D)
	$(Q)$(CXX) $(LDFLAGS) $(TEST_SERVER_OBJECTS) -o $@ $(LDLIBS)
endif

ifneq ($(wildcard $(TEST_OUTPUT_SOURCE)),)
$(TEST_OUTPUT_BIN): $(TEST_OUTPUT_OBJECTS)
	$(Q)mkdir -p $(@D)
	$(Q)$(CXX) $(LDFLAGS) $(TEST_OUTPUT_OBJECTS) -o $@ $(LDLIBS)
endif

ifneq ($(wildcard $(TEST_SURFACE_SOURCE)),)
$(TEST_SURFACE_BIN): $(TEST_SURFACE_OBJECTS)
	$(Q)mkdir -p $(@D)
	$(Q)$(CXX) $(LDFLAGS) $(TEST_SURFACE_OBJECTS) -o $@ $(LDLIBS) $(WAYLAND_CLIENT_LIBS)
endif

ifneq ($(wildcard $(TEST_XDG_SHELL_SOURCE)),)
$(TEST_XDG_SHELL_BIN): $(TEST_XDG_SHELL_OBJECTS)
	$(Q)mkdir -p $(@D)
	$(Q)$(CXX) $(LDFLAGS) $(TEST_XDG_SHELL_OBJECTS) -o $@ $(LDLIBS) $(WAYLAND_CLIENT_LIBS)
endif

ifneq ($(wildcard $(TEST_LAYER_SHELL_SOURCE)),)
$(TEST_LAYER_SHELL_BIN): $(TEST_LAYER_SHELL_OBJECTS)
	$(Q)mkdir -p $(@D)
	$(Q)$(CXX) $(LDFLAGS) $(TEST_LAYER_SHELL_OBJECTS) -o $@ $(LDLIBS) $(WAYLAND_CLIENT_LIBS)
endif

ifneq ($(wildcard $(TEST_RUN_IN_GL_SOURCE)),)
$(TEST_RUN_IN_GL_BIN): $(TEST_RUN_IN_GL_OBJECTS)
	$(Q)mkdir -p $(@D)
	$(Q)$(CXX) $(LDFLAGS) $(TEST_RUN_IN_GL_OBJECTS) -o $@ $(LDLIBS)
endif

define TEST_EXTRA_UNIT_RULE
ifneq ($$(wildcard $$(TEST_$(1)_SOURCE)),)
$$(TEST_$(1)_BIN): $$(TEST_$(1)_OBJECTS)
	$$(Q)mkdir -p $$(@D)
	$$(Q)$$(CXX) $$(LDFLAGS) $$(TEST_$(1)_OBJECTS) -o $$@ $$(LDLIBS)
endif
endef
$(foreach t,$(TEST_EXTRA_UNIT_DEFS),$(eval $(call TEST_EXTRA_UNIT_RULE,$(t))))

ifneq ($(wildcard $(TEST_PROBE_SOURCE)),)
$(TEST_PROBE_BIN): $(TEST_PROBE_OBJECTS)
	$(Q)mkdir -p $(@D)
	$(Q)$(CC) $(LDFLAGS) $(TEST_PROBE_OBJECTS) -o $@ $(WAYLAND_CLIENT_LIBS)
endif

ifneq ($(wildcard $(TEST_PROBE_OUTPUTS_SOURCE)),)
$(TEST_PROBE_OUTPUTS_BIN): $(TEST_PROBE_OUTPUTS_OBJECTS)
	$(Q)mkdir -p $(@D)
	$(Q)$(CC) $(LDFLAGS) $(TEST_PROBE_OUTPUTS_OBJECTS) -o $@ $(WAYLAND_CLIENT_LIBS)
endif

ifneq ($(wildcard $(FAKE_HOST_SOURCE)),)
$(FAKE_HOST_BIN): $(FAKE_HOST_OBJECTS)
	$(Q)mkdir -p $(@D)
	$(Q)$(CC) $(LDFLAGS) $(FAKE_HOST_OBJECTS) -o $@ $(WAYLAND_SERVER_LIBS)
endif

-include $(DEPS) $(TEST_DEPS)

test: all $(TEST_BINS) $(TEST_PROBE_OUTPUTS_BIN) $(FAKE_HOST_TARGET)
	$(Q)./$(TEST_CONFIG_BIN)
	$(Q)./$(TEST_BANNER_BIN)
	$(Q)./$(TEST_SERVER_BIN)
	$(Q)./$(TEST_OUTPUT_BIN)
	$(Q)./$(TEST_SURFACE_BIN)
	$(Q)./$(TEST_XDG_SHELL_BIN)
	$(Q)./$(TEST_LAYER_SHELL_BIN)
	$(Q)./$(TEST_RUN_IN_GL_BIN)
	$(Q)set -e; for t in $(TEST_EXTRA_RUNS); do $$t; done
	$(Q)sh $(TEST_STAGE5_SCRIPT)
	$(Q)sh $(TEST_STAGE6_SCRIPT)
ifneq ($(TEST_STAGE10_SCRIPT),)
	$(Q)sh $(TEST_STAGE10_SCRIPT)
endif
ifneq ($(TEST_STAGE11_SCRIPT),)
	$(Q)sh $(TEST_STAGE11_SCRIPT)
endif

clean:
	$(Q)rm -rf $(BUILD_DIR)

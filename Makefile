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

-include $(MODULES_MK)

WLR_OPTIONAL_PKGS ?=
PKGS := wlroots-0.20 wayland-server xkbcommon pixman-1 egl glesv2 $(WLR_OPTIONAL_PKGS)
PKG_CFLAGS := $(shell $(PKG_CONFIG) --cflags $(PKGS))
PKG_LIBS := $(shell $(PKG_CONFIG) --libs $(PKGS))

WARN_FLAGS := -Wall -Wextra -Wpedantic
DEP_FLAGS := -MMD -MP
CPPFLAGS := -Iinclude $(PKG_CFLAGS)
CFLAGS := -std=c11 $(WARN_FLAGS) $(DEP_FLAGS) -DWLR_USE_UNSTABLE $(SAN_FLAGS)
CXXFLAGS := -std=c++20 $(WARN_FLAGS) $(DEP_FLAGS) $(SAN_FLAGS)
LDFLAGS := $(SAN_FLAGS)
LDLIBS := $(PKG_LIBS)

.PHONY: all clean
all: $(BUILD_DIR) $(MODULES_MK)

$(BUILD_DIR):
	$(Q)mkdir -p $@

$(MODULES_H): | $(MODULES_DEFAULT_H)
	$(Q)cp $(MODULES_DEFAULT_H) $@

$(MODULES_MK): $(MODULES_H) scripts/gen_modules_mk.py
	$(Q)mkdir -p $(@D)
	python3 scripts/gen_modules_mk.py $(MODULES_H) $@

clean:
	$(Q)rm -rf $(BUILD_DIR)

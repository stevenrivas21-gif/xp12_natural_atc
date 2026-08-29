# Natural ATC for X-Plane 12
# Copyright (C) 2026 Steven Rivas
# Licensed under the GNU GPL-3.0-or-later. See LICENSE.

OS := $(shell uname -s)

# Override on the command line if X-Plane lives somewhere else:
#   make install XPLANE_ROOT=/Volumes/Sim/X-Plane\ 12
XPLANE_ROOT ?= $(HOME)/X-Plane 12

PLUGIN_NAME := NaturalATC
ifeq ($(OS),Darwin)
    ARCH_DIR := mac_x64
else ifeq ($(OS),Linux)
    ARCH_DIR := lin_x64
else
    ARCH_DIR := win_x64
endif
PLUGIN_DIR := $(XPLANE_ROOT)/Resources/plugins/$(PLUGIN_NAME)

BUILD_DIR := build
XPL := $(BUILD_DIR)/$(PLUGIN_NAME).xpl

SDK_VERSION := 411
SDK_URL := https://developer.x-plane.com/wp-content/plugins/code-sample-generation/sdk_zip_files/XPSDK$(SDK_VERSION).zip
IMGUI_VERSION := v1.91.8
JSON_VERSION := v3.11.3

.PHONY: all setup build install clean reinstall format lint help

help:
	@echo "Natural ATC"
	@echo "  make setup      Download the X-Plane SDK, Dear ImGui and nlohmann/json"
	@echo "  make build      Build $(XPL)"
	@echo "  make install    Sign and install into $(PLUGIN_DIR)"
	@echo "  make reinstall  build + install"
	@echo "  make clean      Remove the build directory"

all: build

# ── Dependencies ─────────────────────────────────────────────────

setup: sdk/XPLM vendor/imgui/imgui.cpp vendor/json.hpp
	@echo "Dependencies ready."

sdk/XPLM:
	@echo "=== X-Plane SDK $(SDK_VERSION) ==="
	@rm -rf sdk .sdk_tmp && mkdir -p .sdk_tmp
	@curl -fsSL "$(SDK_URL)" -o .sdk_tmp/sdk.zip
	@cd .sdk_tmp && unzip -q sdk.zip
	@mkdir -p sdk
	@cp -R .sdk_tmp/SDK/CHeaders/XPLM sdk/XPLM
	@cp -R .sdk_tmp/SDK/CHeaders/Widgets sdk/XPWidgets
	@cp -R .sdk_tmp/SDK/Libraries sdk/Libraries
	@rm -rf .sdk_tmp

vendor/imgui/imgui.cpp:
	@echo "=== Dear ImGui $(IMGUI_VERSION) ==="
	@rm -rf vendor/imgui
	@git clone -q --depth 1 --branch $(IMGUI_VERSION) \
	    https://github.com/ocornut/imgui.git vendor/imgui
	@rm -rf vendor/imgui/.git

vendor/json.hpp:
	@echo "=== nlohmann/json $(JSON_VERSION) ==="
	@mkdir -p vendor
	@curl -fsSL -o vendor/json.hpp \
	    https://github.com/nlohmann/json/releases/download/$(JSON_VERSION)/json.hpp

# ── Build ────────────────────────────────────────────────────────

build: setup
	@cmake -S . -B $(BUILD_DIR) -DCMAKE_BUILD_TYPE=Release
	@cmake --build $(BUILD_DIR) -j
	@echo "Built $(XPL)"

clean:
	@rm -rf $(BUILD_DIR)

reinstall: build install

# ── Install ──────────────────────────────────────────────────────

install:
	@if [ ! -f "$(XPL)" ]; then echo "Not built yet - run 'make build'."; exit 1; fi
	@echo "=== Installing to $(PLUGIN_DIR) ==="
	@mkdir -p "$(PLUGIN_DIR)/$(ARCH_DIR)"
	@cp "$(XPL)" "$(PLUGIN_DIR)/$(ARCH_DIR)/"
ifeq ($(OS),Darwin)
	@# Ad-hoc signature plus a quarantine sweep, or Gatekeeper refuses to
	@# let X-Plane load a freshly built plugin.
	@codesign --force --sign - "$(PLUGIN_DIR)/$(ARCH_DIR)/$(PLUGIN_NAME).xpl"
	@xattr -dr com.apple.quarantine "$(PLUGIN_DIR)" 2>/dev/null || true
endif
	@echo "Installed. Restart X-Plane - it loads plugin binaries at startup"
	@echo "and will not pick up a new one while it is running."

# ── Housekeeping ─────────────────────────────────────────────────

format:
	@find src -name '*.cpp' -o -name '*.hpp' -o -name '*.mm' | \
	    xargs clang-format -i 2>/dev/null || \
	    echo "clang-format not installed - skipped"

lint:
	@cmake -S . -B build-lint -DCMAKE_EXPORT_COMPILE_COMMANDS=ON >/dev/null
	@run-clang-tidy -p build-lint src 2>/dev/null || \
	    echo "clang-tidy not installed - skipped"

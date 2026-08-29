# Natural ATC for X-Plane 12
# Copyright (C) 2026 Steven Rivas
# Licensed under the GNU GPL-3.0-or-later. See LICENSE.

cmake_minimum_required(VERSION 3.26)
project(natural_atc VERSION 1.0.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

# Inference is entirely a cloud call now, so there is nothing to link
# against beyond libcurl, the X-Plane SDK and ImGui. One universal binary
# covers both Mac architectures with no per-slice configuration.
if(APPLE)
  set(CMAKE_OSX_ARCHITECTURES "arm64;x86_64" CACHE STRING "" FORCE)
  set(CMAKE_OSX_DEPLOYMENT_TARGET "11.0" CACHE STRING "" FORCE)
  enable_language(OBJCXX)
  set(CMAKE_OBJCXX_STANDARD 17)
endif()

find_package(CURL REQUIRED)

# ── Vendored dependencies (populated by `make setup`) ────────────
set(SDK_DIR ${CMAKE_SOURCE_DIR}/sdk)
set(IMGUI_DIR ${CMAKE_SOURCE_DIR}/vendor/imgui)
if(NOT EXISTS ${SDK_DIR}/CHeaders AND NOT EXISTS ${SDK_DIR}/XPLM)
  message(FATAL_ERROR "X-Plane SDK headers not found under sdk/. Run: make setup")
endif()
if(NOT EXISTS ${IMGUI_DIR}/imgui.cpp)
  message(FATAL_ERROR "Dear ImGui not found under vendor/imgui. Run: make setup")
endif()

set(IMGUI_SOURCES
    ${IMGUI_DIR}/imgui.cpp
    ${IMGUI_DIR}/imgui_draw.cpp
    ${IMGUI_DIR}/imgui_tables.cpp
    ${IMGUI_DIR}/imgui_widgets.cpp
    ${IMGUI_DIR}/backends/imgui_impl_opengl2.cpp)

# ── Sources ──────────────────────────────────────────────────────
set(SOURCES
    src/main.cpp

    src/core/logging.cpp
    src/core/paths.cpp
    src/core/dispatch.cpp

    src/sim/xplane_context.cpp
    src/sim/xplane_context_runtime.cpp
    src/sim/airspace_db.cpp
    src/sim/cifp_reader.cpp
    src/sim/traffic_context.cpp
    src/sim/traffic_context_runtime.cpp
    src/sim/traffic_geometry.cpp
    src/sim/traffic_phase_classifier.cpp

    src/net/http.cpp
    src/net/mistral.cpp
    src/net/simbrief_ofp.cpp
    src/net/simbrief_client.cpp

    src/atc/spoken.cpp
    src/atc/facts.cpp
    src/atc/guard.cpp
    src/atc/session.cpp
    src/atc/actions.cpp
    src/atc/brief.cpp
    src/atc/brain.cpp
    src/atc/radio.cpp

    src/audio/audio_recorder.cpp
    src/audio/audio_player.cpp
    src/audio/ptt_input.cpp
    src/audio/timescale.cpp

    src/persist/settings.cpp
    src/persist/keychain.cpp

    src/ui/window.cpp)

if(APPLE)
  list(APPEND SOURCES
       src/audio/audio_input_coreaudio.cpp
       src/audio/mic_permission.mm
       src/ui/clipboard.mm)
elseif(WIN32)
  list(APPEND SOURCES
       src/audio/audio_input_wasapi.cpp
       src/audio/mic_permission_win.cpp
       src/ui/clipboard_win.cpp)
else()
  list(APPEND SOURCES
       src/audio/audio_input_pulseaudio.cpp
       src/audio/mic_permission_linux.cpp
       src/ui/clipboard_linux.cpp)
endif()

add_library(natural_atc SHARED ${SOURCES} ${IMGUI_SOURCES})

set_target_properties(natural_atc PROPERTIES
    PREFIX ""
    OUTPUT_NAME "NaturalATC"
    SUFFIX ".xpl")

target_compile_definitions(natural_atc PRIVATE
    XPLM200=1 XPLM210=1 XPLM300=1 XPLM301=1 XPLM303=1 XPLM400=1
    NATURAL_ATC_VERSION="${PROJECT_VERSION}")

if(APPLE)
  target_compile_definitions(natural_atc PRIVATE APL=1 IBM=0 LIN=0
                             GL_SILENCE_DEPRECATION=1)
elseif(WIN32)
  target_compile_definitions(natural_atc PRIVATE APL=0 IBM=1 LIN=0)
else()
  target_compile_definitions(natural_atc PRIVATE APL=0 IBM=0 LIN=1)
endif()

target_include_directories(natural_atc PRIVATE
    ${CMAKE_SOURCE_DIR}/src
    ${CMAKE_SOURCE_DIR}/vendor
    ${IMGUI_DIR}
    ${IMGUI_DIR}/backends)

# The SDK ships with the headers either directly under sdk/ or nested in
# sdk/CHeaders depending on how it was unpacked.
if(EXISTS ${SDK_DIR}/CHeaders)
  target_include_directories(natural_atc PRIVATE
      ${SDK_DIR}/CHeaders/XPLM ${SDK_DIR}/CHeaders/Widgets)
  set(SDK_LIB_DIR ${SDK_DIR}/Libraries)
else()
  target_include_directories(natural_atc PRIVATE
      ${SDK_DIR}/XPLM ${SDK_DIR}/XPWidgets)
  set(SDK_LIB_DIR ${SDK_DIR}/Libraries)
endif()

target_link_libraries(natural_atc PRIVATE CURL::libcurl)

if(APPLE)
  find_library(F_XPLM XPLM PATHS ${SDK_LIB_DIR}/Mac REQUIRED)
  find_library(F_AUDIOTOOLBOX AudioToolbox REQUIRED)
  find_library(F_AUDIOUNIT AudioUnit REQUIRED)
  find_library(F_COREAUDIO CoreAudio REQUIRED)
  find_library(F_AVFOUNDATION AVFoundation REQUIRED)
  find_library(F_COREFOUNDATION CoreFoundation REQUIRED)
  find_library(F_SECURITY Security REQUIRED)
  find_library(F_OPENGL OpenGL REQUIRED)
  find_library(F_COCOA Cocoa REQUIRED)
  target_link_libraries(natural_atc PRIVATE
      ${F_XPLM} ${F_AUDIOTOOLBOX} ${F_AUDIOUNIT} ${F_COREAUDIO}
      ${F_AVFOUNDATION} ${F_COREFOUNDATION} ${F_SECURITY} ${F_OPENGL}
      ${F_COCOA})
  # X-Plane loads the .xpl with its own symbols already resolved.
  target_link_options(natural_atc PRIVATE -undefined dynamic_lookup)
elseif(WIN32)
  target_link_libraries(natural_atc PRIVATE
      ${SDK_LIB_DIR}/Win/XPLM_64.lib opengl32 ole32 advapi32)
else()
  find_package(OpenGL REQUIRED)
  find_package(PkgConfig REQUIRED)
  pkg_check_modules(PULSE REQUIRED libpulse-simple)
  target_include_directories(natural_atc PRIVATE ${PULSE_INCLUDE_DIRS})
  target_link_libraries(natural_atc PRIVATE OpenGL::GL ${PULSE_LIBRARIES})
  target_link_options(natural_atc PRIVATE -shared -rdynamic -nodefaultlibs
                      -undefined_warning)
endif()

target_compile_options(natural_atc PRIVATE
    -Wall -Wextra -fvisibility=hidden $<$<CONFIG:Release>:-O2>)

# ImGui is third-party; its warnings are not ours to fix.
set_source_files_properties(${IMGUI_SOURCES} PROPERTIES COMPILE_OPTIONS "-w")

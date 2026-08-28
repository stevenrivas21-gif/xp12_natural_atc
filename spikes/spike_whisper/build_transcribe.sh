#!/usr/bin/env bash
# Builds whisper_transcribe directly against the prebuilt xp_wellys_libs
# bundle (the same whisper.cpp/ggml build the plugin itself links) —
# no CMake, no whisper.cpp submodule (that was dropped from this repo;
# see commit 7ed34ee). Run `make setup` first if the bundle isn't present.
set -euo pipefail

cd "$(dirname "$0")"
REPO_ROOT="$(cd ../.. && pwd)"

VERSION="$(cat "$REPO_ROOT/PREBUILT_LIBS_VERSION")"
BUNDLE="$REPO_ROOT/vendor/prebuilt/xp_wellys_libs-arm64-macos-$VERSION"

if [[ ! -d "$BUNDLE" ]]; then
    echo "error: $BUNDLE not found — run 'make setup' in the repo root first." >&2
    exit 1
fi

mkdir -p build
clang++ -std=c++17 -O2 \
    -I "$BUNDLE/include" \
    -I "$BUNDLE/include/ggml" \
    -I "$BUNDLE/include/common" \
    src/whisper_transcribe.cpp \
    "$BUNDLE/lib/libwhisper.a" \
    "$BUNDLE/lib/libllama-common.a" \
    "$BUNDLE/lib/libllama-common-base.a" \
    "$BUNDLE/lib/libllama.a" \
    "$BUNDLE/lib/libggml-metal.a" \
    "$BUNDLE/lib/libggml-cpu.a" \
    "$BUNDLE/lib/libggml-base.a" \
    "$BUNDLE/lib/libggml.a" \
    -framework Metal -framework MetalKit -framework Foundation -framework Accelerate \
    -o build/whisper_transcribe

echo "Built: spikes/spike_whisper/build/whisper_transcribe"

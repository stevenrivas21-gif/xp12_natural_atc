#!/usr/bin/env bash
# A/B compares two local whisper.cpp models on the same WAV, using the
# standalone whisper_transcribe tool (built with the same wparams as
# src/backends/whisper_stt.cpp). Prints both transcripts plus a diff.
#
# Usage:
#   ./ab_test.sh <audio.wav> [model_a.bin] [model_b.bin]
#
# Defaults to the two models named in the branch's A/B request:
#   model_a = ggml-base.en-atc.bin        (WhisperATC, fine-tuned)
#   model_b = ggml-small.en-q8_0.bin      (stock Whisper small.en)
#
# Model files are resolved by filename against MODELS_DIR (env var,
# default: the currently installed plugin's Resources/models/ — set it
# to spikes/spike_whisper/models/ or anywhere else if you'd rather keep
# a separate copy there).
#
# Record a same-format test phrase with sox (`brew install sox`):
#   rec -r 16000 -c 1 -b 16 my_phrase.wav
# (Ctrl-C to stop. 16 kHz mono 16-bit PCM — exactly what audio_recorder.cpp
# captures from the mic, so no conversion needed.)
set -euo pipefail

cd "$(dirname "$0")"

AUDIO="${1:?usage: ab_test.sh <audio.wav> [model_a.bin] [model_b.bin]}"
MODEL_A_NAME="${2:-ggml-base.en-atc.bin}"
MODEL_B_NAME="${3:-ggml-small.en-q8_0.bin}"

MODELS_DIR="${MODELS_DIR:-$HOME/X-Plane 12/Resources/plugins/xp_wellys_atc/Resources/models}"
MODEL_A="$MODELS_DIR/$MODEL_A_NAME"
MODEL_B="$MODELS_DIR/$MODEL_B_NAME"
BIN="build/whisper_transcribe"

if [[ ! -x "$BIN" ]]; then
    echo "whisper_transcribe not built yet — running build_transcribe.sh..." >&2
    ./build_transcribe.sh
fi
for f in "$MODEL_A" "$MODEL_B" "$AUDIO"; do
    if [[ ! -f "$f" ]]; then
        echo "error: missing file: $f" >&2
        exit 1
    fi
done

# Same static aviation-vocabulary bias whisper_stt.cpp sends as
# initial_prompt (data/atc_prompt_templates.json -> whisper_prompt.prompt),
# minus the per-airport VRP names the plugin appends at runtime.
PROMPT="ATC radio communication. ICAO phraseology. Callsigns use NATO phonetic alphabet: Alpha, Bravo, Charlie, Delta, Echo, Foxtrot, Golf, Hotel, India, Juliet, Kilo, Lima, Mike, November, Oscar, Papa, Quebec, Romeo, Sierra, Tango, Uniform, Victor, Whiskey, X-ray, Yankee, Zulu. VFR phrases: request taxi, ready to taxi, holding point, holding short, ready for departure, cleared for takeoff, climb, climbing, descend, descending, downwind, base, final, cleared to land, runway vacated, request taxi to parking, radio check, inbound for landing, touch and go, QNH, squawk, wilco, roger."

TMP_A="$(mktemp)"
TMP_B="$(mktemp)"
trap 'rm -f "$TMP_A" "$TMP_B"' EXIT

echo "=== [A] $MODEL_A_NAME ==="
"$BIN" "$MODEL_A" "$AUDIO" --prompt "$PROMPT" 2>&1 1>"$TMP_A" | sed 's/^/  /'
echo "  transcript: $(cat "$TMP_A")"
echo

echo "=== [B] $MODEL_B_NAME ==="
"$BIN" "$MODEL_B" "$AUDIO" --prompt "$PROMPT" 2>&1 1>"$TMP_B" | sed 's/^/  /'
echo "  transcript: $(cat "$TMP_B")"
echo

if diff -q "$TMP_A" "$TMP_B" >/dev/null; then
    echo "=== MATCH — both models produced the same transcript ==="
else
    echo "=== DIFF (A | B) ==="
    diff -y --suppress-common-lines "$TMP_A" "$TMP_B" || true
fi

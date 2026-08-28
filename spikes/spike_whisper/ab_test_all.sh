#!/usr/bin/env bash
# Runs the whisper A/B comparison over every .wav in a directory (default:
# test_audio/user/, populated by record_batch.sh) and prints a compact
# summary: both models' transcripts per phrase, plus MATCH/DIFF.
#
# Usage: ./ab_test_all.sh [dir]
#   MODEL_A / MODEL_B  -- filenames to compare (default: the ATC fine-tune
#                         vs stock small.en q8_0)
#   MODELS_DIR          -- where to resolve those filenames (default: the
#                         installed plugin's Resources/models/)
set -euo pipefail
cd "$(dirname "$0")"

DIR="${1:-test_audio/user}"
MODEL_A_NAME="${MODEL_A:-ggml-base.en-atc.bin}"
MODEL_B_NAME="${MODEL_B:-ggml-small.en-q8_0.bin}"
MODELS_DIR="${MODELS_DIR:-$HOME/X-Plane 12/Resources/plugins/xp_wellys_atc/Resources/models}"
MODEL_A="$MODELS_DIR/$MODEL_A_NAME"
MODEL_B="$MODELS_DIR/$MODEL_B_NAME"
BIN="build/whisper_transcribe"

if [[ ! -x "$BIN" ]]; then
    echo "whisper_transcribe not built yet -- running build_transcribe.sh..." >&2
    ./build_transcribe.sh
fi
for f in "$MODEL_A" "$MODEL_B"; do
    [[ -f "$f" ]] || { echo "error: missing model: $f" >&2; exit 1; }
done

shopt -s nullglob
wavs=("$DIR"/*.wav)
if [[ ${#wavs[@]} -eq 0 ]]; then
    echo "no .wav files found in $DIR -- record some first with ./record_batch.sh" >&2
    exit 1
fi

# Same static aviation-vocabulary bias whisper_stt.cpp sends as
# initial_prompt (data/atc_prompt_templates.json -> whisper_prompt.prompt).
PROMPT="ATC radio communication. ICAO phraseology. Callsigns use NATO phonetic alphabet: Alpha, Bravo, Charlie, Delta, Echo, Foxtrot, Golf, Hotel, India, Juliet, Kilo, Lima, Mike, November, Oscar, Papa, Quebec, Romeo, Sierra, Tango, Uniform, Victor, Whiskey, X-ray, Yankee, Zulu. VFR phrases: request taxi, ready to taxi, holding point, holding short, ready for departure, cleared for takeoff, climb, climbing, descend, descending, downwind, base, final, cleared to land, runway vacated, request taxi to parking, radio check, inbound for landing, touch and go, QNH, squawk, wilco, roger."

n_match=0
n_total=0

for wav in "${wavs[@]}"; do
    name="$(basename "$wav" .wav)"
    out_a="$("$BIN" "$MODEL_A" "$wav" --prompt "$PROMPT" 2>/dev/null)"
    out_b="$("$BIN" "$MODEL_B" "$wav" --prompt "$PROMPT" 2>/dev/null)"
    n_total=$((n_total + 1))

    echo
    echo "### $name"
    echo "  [A $MODEL_A_NAME] $out_a"
    echo "  [B $MODEL_B_NAME] $out_b"
    if [[ "$out_a" == "$out_b" ]]; then
        echo "  -> MATCH"
        n_match=$((n_match + 1))
    else
        echo "  -> DIFF"
    fi
done

echo
echo "=== $n_match / $n_total phrases matched exactly ==="

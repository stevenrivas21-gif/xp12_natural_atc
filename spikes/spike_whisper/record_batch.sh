#!/usr/bin/env bash
# Records one or more test phrases in the exact format whisper_transcribe
# expects (16 kHz mono 16-bit PCM), one per phrase name given as an arg.
# Saved under test_audio/user/<name>.wav (gitignored -- your voice, not a
# repo fixture).
#
# Usage: ./record_batch.sh phrase1 phrase2 phrase3 ...
# Example: ./record_batch.sh taxi_request readback_clearance go_around
#
# Each recording runs for DURATION seconds (default 8) after you press
# Enter -- fixed-length, no Ctrl-C needed, so it's safe to run through the
# `!` shell. Override the length with: DURATION=10 ./record_batch.sh ...
set -euo pipefail
cd "$(dirname "$0")"

if [[ $# -eq 0 ]]; then
    echo "usage: $0 <phrase_name> [phrase_name...]" >&2
    echo "  env DURATION=<seconds> to change the per-phrase recording length (default 8)" >&2
    exit 1
fi

DURATION="${DURATION:-8}"
OUT_DIR="test_audio/user"
mkdir -p "$OUT_DIR"

for name in "$@"; do
    out="$OUT_DIR/$name.wav"
    echo
    echo "=== $name -> $out (records for ${DURATION}s) ==="
    read -rp "Press Enter to start recording, then speak immediately. " _
    rec -r 16000 -c 1 -b 16 "$out" trim 0 "$DURATION"
    echo "saved: $out"
done

echo
echo "Recorded $# phrase(s) in $OUT_DIR/"
echo "Run: ./ab_test_all.sh"

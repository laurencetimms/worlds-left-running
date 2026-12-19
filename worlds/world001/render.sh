#!/usr/bin/env bash
# Render a World 001 video with sound.
# Usage: ./render.sh SEED HOURS [TICKS_PER_FRAME] [WIDTH HEIGHT]
# Example (the release video): ./render.sh 1 8
set -euo pipefail
cd "$(dirname "$0")"
gcc -O3 -march=native -ffast-math -o world001 world001.c $(pkg-config --cflags --libs cairo) -lm
SEED=${1:-1}; HOURS=${2:-8}; TPF=${3:-1}; W=${4:-1920}; H=${5:-1080}
OUT="world001_seed${SEED}_${HOURS}h.mp4"
PIPE=$(mktemp -u /tmp/world001_audio.XXXXXX); mkfifo "$PIPE"; trap 'rm -f "$PIPE"' EXIT
# The same seed gives the same world, so the sound pass runs its own copy of the simulation.
AUDIO=1 ./world001 "$SEED" "$HOURS" "$TPF" > "$PIPE" &
./world001 "$SEED" "$HOURS" "$TPF" "$W" "$H" | \
  ffmpeg -y -loglevel error -stats \
    -f rawvideo -pix_fmt rgb24 -s "${W}x${H}" -r 30 -i - \
    -f s16le -ar 48000 -ac 2 -i "$PIPE" \
    -c:v libx264 -preset veryfast -crf 20 -pix_fmt yuv420p \
    -c:a aac -b:a 160k -movflags +faststart "$OUT"
wait
echo "wrote $OUT, chapters.txt, events.txt"

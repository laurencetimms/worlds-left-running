#!/usr/bin/env bash
# Render a World 001 video.  Usage: ./render.sh SEED HOURS [TICKS_PER_FRAME] [WIDTH HEIGHT]
# Example (the real video): ./render.sh 1 8
set -euo pipefail
cd "$(dirname "$0")"
[ -x world001 ] || gcc -O3 -march=native -ffast-math -o world001 world001.c $(pkg-config --cflags --libs cairo) -lm
SEED=${1:-1}; HOURS=${2:-8}; TPF=${3:-1}; W=${4:-1920}; H=${5:-1080}
OUT="world001_seed${SEED}_${HOURS}h.mp4"
./world001 "$SEED" "$HOURS" "$TPF" "$W" "$H" | \
  ffmpeg -y -loglevel error -stats -f rawvideo -pix_fmt rgb24 -s "${W}x${H}" -r 30 -i - \
    -f lavfi -i anullsrc=r=48000:cl=stereo -shortest \
    -c:v libx264 -preset veryfast -crf 20 -pix_fmt yuv420p -c:a aac -b:a 96k -movflags +faststart "$OUT"
echo "wrote $OUT, chapters.txt, events.txt"

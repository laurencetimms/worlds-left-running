#!/usr/bin/env bash
# Cut a finished video into pieces small enough to download, with a checksum and
# ready-made join scripts for Windows (join.bat) and Mac/Linux (join.sh).
# Usage: ./package.sh path/to/video.mp4 [PIECE_SIZE]     (default piece size 1900M)
set -euo pipefail
FILE=$1; SIZE=${2:-1900M}
DIR=$(dirname "$FILE"); NAME=$(basename "$FILE"); OUT="$DIR/${NAME%.mp4}_pieces"
mkdir -p "$OUT"
( cd "$DIR" && sha256sum "$NAME" ) > "$OUT/$NAME.sha256"
split -b "$SIZE" -d -a 2 "$FILE" "$OUT/$NAME.part-"
PARTS=$(cd "$OUT" && ls "$NAME".part-* | sort)
{ printf '@echo off\r\nrem Joins the pieces back into %s\r\ncopy /b ' "$NAME"
  printf '%s' "$(echo $PARTS | sed 's/ / + /g')"
  printf ' "%s"\r\ncertutil -hashfile "%s" SHA256\r\necho Compare with the hash in %s.sha256\r\npause\r\n' "$NAME" "$NAME" "$NAME"; } > "$OUT/join.bat"
{ echo "#!/usr/bin/env sh"; echo "cat $(echo $PARTS) > \"$NAME\" && sha256sum -c \"$NAME.sha256\""; } > "$OUT/join.sh"
chmod +x "$OUT/join.sh"
echo "Pieces, checksum and join scripts are in $OUT:"; ls -la "$OUT"

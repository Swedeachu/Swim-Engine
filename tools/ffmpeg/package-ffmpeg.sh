#!/usr/bin/env bash
# Zips an FFmpeg build (build-ffmpeg.sh's output, by default the newest in the per-user
# dependency cache) for SWIM_FFMPEG_PREBUILT_URL and prints its SHA256. Uploads nothing.
#
#   tools/ffmpeg/package-ffmpeg.sh [build-folder] [output.zip]
set -euo pipefail

CACHE="${XDG_CACHE_HOME:-$HOME/.cache}/swim-engine/deps"
BUILD="${1:-$(ls -dt "$CACHE"/ffmpeg-* 2> /dev/null | grep -v -- '-work$' | head -1)}"
[ -n "$BUILD" ] || { echo "no FFmpeg build in $CACHE; give the folder" >&2; exit 1; }

for part in include lib SOURCES.txt BUILD.txt; do
	[ -e "$BUILD/$part" ] || { echo "$BUILD has no $part" >&2; exit 1; }
done

if find "$BUILD" -name '*.dll' -o -name '*.so*' | grep -q .; then
	echo "$BUILD holds shared libraries; the archive must be static only" >&2
	exit 1
fi

OUTPUT="${2:-$PWD/swim-$(basename "$BUILD").zip}"
rm -f "$OUTPUT"
(cd "$BUILD" && zip -qr9 "$OUTPUT" include lib SOURCES.txt BUILD.txt)
HASH="$(sha256sum "$OUTPUT" | cut -d' ' -f1)"
echo "Archive: $OUTPUT"
echo "SHA256:  $HASH"
echo "After uploading it, configure with:"
echo "  -DSWIM_FFMPEG_PREBUILT_URL=<url> -DSWIM_FFMPEG_PREBUILT_SHA256=$HASH"

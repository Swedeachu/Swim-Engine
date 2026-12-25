# FFmpeg in the video export

The video export (`Source/Engine/Systems/Video`) links a static FFmpeg build when one is present.
Without it, the export uses Media Foundation (Windows: H.264, HEVC and AV1 in MP4, with AAC) and
PNG sequences.

## Licence: LGPL 2.1 or later

The build is configured LGPL only: no `--enable-gpl`, no `--enable-nonfree`, and no x264 or x265.
Linking it statically into a closed program is allowed under the LGPL if you meet these terms:

1. **Notice.** Say that the program uses FFmpeg under the LGPL 2.1 or later, and ship the licence
   text (`COPYING.LGPLv2.1` from the FFmpeg source) with it.
2. **Source.** Give the exact FFmpeg source that was used, or a written offer for it.
   `SOURCES.txt` beside the libraries lists each repository, tag and commit. The build script and
   its configure line (`BUILD.txt`) are part of what to give.
3. **Relinking.** Users must be able to relink the program with their own modified FFmpeg. With
   static linking, that means shipping the program's object files (or a static library of them)
   for each release, so that the program can be relinked against a rebuilt FFmpeg. See below.
4. **No restrictions.** Licence terms or technical measures must not forbid that modification or
   the reverse engineering needed to debug it.

The libraries it links:
- SVT-AV1: BSD-3-Clause-Clear.
- The oneVPL dispatcher: MIT.

The NVENC headers are MIT. Their runtimes ship with the GPU drivers and are not part of the program.

The AMD AMF encoders need AMD's AMF headers (MIT, `github.com/GPUOpen-LibrariesAndSDKs/AMF`).
They are not fetched until that dependency is approved. Set `AMF_INCLUDE` to enable them.

## Pins

| Source | Tag | Commit |
|---|---|---|
| FFmpeg `github.com/FFmpeg/FFmpeg` | n9.1 | 74e4393595cf2b5857f0da925c4e0dd74ea306e5 |
| nv-codec-headers `github.com/FFmpeg/nv-codec-headers` | n13.0.19.1 | 88fee5c37318c991a8762d423530f91681e32e3a |
| SVT-AV1 `gitlab.com/AOMediaCodec/SVT-AV1` | v4.3.0 | e3d63405f9ba8219913a7276c2c47d10e5d022fe |
| libvpl `github.com/intel/libvpl` (Windows) | v2.17.0 | recorded in SOURCES.txt |

## How a build gets it

`cmake/VideoDependencies.cmake` finds FFmpeg in this order. Configure never fails over it: without FFmpeg, the export uses Media Foundation and PNG.

1. **A folder you name.** `-DSWIM_FFMPEG_ROOT=<folder>` (with `include/` and `lib/`).
2. **The per-user cache.** `%USERPROFILE%/.swim-engine/deps/ffmpeg-<tag>-<script hash>-<platform>` (Linux: `~/.cache/swim-engine/deps`).
   - It is not in `%LOCALAPPDATA%`, because Windows hides what a packaged app writes there from every other program.
   - Clean builds do not delete it.
   - Any change to the pins or the build script changes the folder name, so it builds again.
3. **The pinned prebuilt zip.** Used when `SWIM_FFMPEG_PREBUILT_URL` and `SWIM_FFMPEG_PREBUILT_SHA256` are set. Both are empty until an archive is published.
4. **A build on this machine, once.** `SWIM_FFMPEG_AUTO_BUILD` is ON by default.
   - **Windows:** downloads the pinned MSYS2 base archive (`SWIM_MSYS2_URL`, SHA256-checked) into the cache and installs make, diffutils, nasm, pkgconf and git there with pacman. It then runs `tools/ffmpeg/build-ffmpeg.sh` with the configure's MSVC environment. Libraries are `/MT` (checked with `dumpbin /directives`), with no DLLs.
   - **Linux:** the same script runs with the system gcc/clang, make, nasm, pkg-config and git.

Disconnected configures (soft builds) skip steps 3 and 4.

To publish a prebuilt archive:
1. Run `tools/ffmpeg/package-ffmpeg.ps1` (or `.sh`). It zips the cached build and prints its SHA256.
2. Upload the zip yourself.
3. Set the URL and the hash.

## Relinking with a modified FFmpeg

1. Rebuild FFmpeg: edit the source in `.cache/ffmpeg-build/ffmpeg`, then run the script again (or
   your own build with the same configure line from `BUILD.txt`).
2. Point `SWIM_FFMPEG_ROOT` at the result.
3. Relink the program from its shipped object files. The libraries to link are listed in
   `cmake/VideoDependencies.cmake`.

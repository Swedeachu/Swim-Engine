#!/usr/bin/env bash
# Builds the pinned static FFmpeg the video export links (Engine/Systems/Video, cmake/VideoDependencies.cmake).
#
# cmake/VideoDependencies.cmake runs it by itself when no FFmpeg is found (SWIM_FFMPEG_AUTO_BUILD):
# on Windows inside a private MSYS2 copy with the MSVC environment, on Linux with the system
# toolchain. By hand:
#   Windows: from an MSYS2 bash started inside "x64 Native Tools Command Prompt for VS" (with
#            MSYS2_PATH_TYPE=inherit), after: pacman -S --needed make diffutils nasm pkgconf git
#   Linux:   needs gcc/clang, make, nasm, pkg-config, git, cmake.
#
#   tools/ffmpeg/build-ffmpeg.sh <output>
#
# The output gets include/, lib/ (static libraries only), SOURCES.txt (the exact sources, for the
# LGPL) and BUILD.txt (the configure line). Sources and objects go to $SWIM_FFMPEG_WORK
# (default <output>.work).
#
# LGPL only: no --enable-gpl, no --enable-nonfree, no x264/x265. Static; on Windows /MT
# (matches CMAKE_MSVC_RUNTIME_LIBRARY MultiThreaded) and checked. Only what the export uses.
set -euo pipefail
# CMake starts bash with --noprofile and the MSVC PATH, so put MSYS2's tools (uname, mkdir...) first.
[ -x /usr/bin/uname ] && export PATH="/usr/bin:$PATH"

FFMPEG_URL=https://github.com/FFmpeg/FFmpeg.git
FFMPEG_TAG=n9.1
FFMPEG_COMMIT=74e4393595cf2b5857f0da925c4e0dd74ea306e5
NVCODEC_URL=https://github.com/FFmpeg/nv-codec-headers.git
NVCODEC_TAG=n13.0.19.1 # NVENC API 13.0: NVIDIA driver 570 or newer.
NVCODEC_COMMIT=88fee5c37318c991a8762d423530f91681e32e3a
SVTAV1_URL=https://gitlab.com/AOMediaCodec/SVT-AV1.git
SVTAV1_TAG=v4.3.0
SVTAV1_COMMIT=e3d63405f9ba8219913a7276c2c47d10e5d022fe
VPL_URL=https://github.com/intel/libvpl.git
VPL_TAG=v2.17.0
# AMD AMF needs AMD's AMF headers (github.com/GPUOpen-LibrariesAndSDKs/AMF, MIT). Not fetched
# until approved: set AMF_INCLUDE to a folder holding AMF/core/*.h to enable the AMF encoders.
AMF_INCLUDE=${AMF_INCLUDE:-}

case "$(uname -s)" in
MSYS* | MINGW* | CYGWIN*) WINDOWS=1 ;;
*) WINDOWS=0 ;;
esac

if [ "$WINDOWS" = 1 ]; then
	# MSYS2's tools, with MSVC's compiler and linker ahead of them (MSYS2 has its own link).
	export PATH="/usr/bin:$PATH"
	CL="$(command -v cl.exe || true)"
	[ -n "$CL" ] || { echo "build-ffmpeg: cl.exe is not on PATH (run inside the MSVC environment)" >&2; exit 1; }
	export PATH="$(dirname "$CL"):$PATH"
	# Capture first: grep -q would close the pipe early and pipefail would report link's SIGPIPE.
	link_banner="$(link 2>&1 || true)"
	case "$link_banner" in *Microsoft*) ;; *) echo "build-ffmpeg: link is not MSVC's link.exe ($(command -v link))" >&2; exit 1 ;; esac
fi

[ $# -ge 1 ] || { echo "usage: build-ffmpeg.sh <output>" >&2; exit 2; }
mkdir -p "$1"
OUT="$(cd "$1" && pwd)"
WORK="${SWIM_FFMPEG_WORK:-$OUT.work}"
CMAKE="${SWIM_CMAKE:-cmake}"
JOBS="${JOBS:-$(nproc)}"
mkdir -p "$WORK"
# CMake passes C:/... paths; make them /c/... so ":" never splits PKG_CONFIG_PATH.
WORK="$(cd "$WORK" && pwd)"
PREFIX="$WORK/prefix"

for tool in make nasm pkg-config git "$CMAKE"; do
	command -v "$tool" > /dev/null || { echo "build-ffmpeg: missing $tool" >&2; exit 1; }
done

native_path() { if [ "$WINDOWS" = 1 ]; then cygpath -m "$1"; else echo "$1"; fi; }

# Pinned by commit: fetched straight by its id (no tag lookups), verified after checkout.
fetch() { # url tag commit dir
	local dir="$WORK/$4" ref="${3:-refs/tags/$2}" head
	if [ ! -d "$dir/.git" ]; then
		git init -q "$dir"
		git -C "$dir" remote add origin "$1"
	fi
	git -C "$dir" -c advice.detachedHead=false fetch -q --depth 1 origin "$ref"
	git -C "$dir" -c advice.detachedHead=false checkout -q --force FETCH_HEAD
	head="$(git -C "$dir" rev-parse HEAD)"
	if [ -n "$3" ] && [ "$head" != "$3" ]; then
		echo "build-ffmpeg: $4 is $head, expected $3" >&2
		exit 1
	fi
	echo "$4 $1 $2 $head" >> "$OUT/SOURCES.txt.new"
}

rm -f "$OUT/SOURCES.txt.new"
fetch "$FFMPEG_URL" "$FFMPEG_TAG" "$FFMPEG_COMMIT" ffmpeg
fetch "$NVCODEC_URL" "$NVCODEC_TAG" "$NVCODEC_COMMIT" nv-codec-headers
fetch "$SVTAV1_URL" "$SVTAV1_TAG" "$SVTAV1_COMMIT" svt-av1
[ "$WINDOWS" = 1 ] && fetch "$VPL_URL" "$VPL_TAG" "" libvpl

rm -rf "$PREFIX"
make -C "$WORK/nv-codec-headers" PREFIX="$PREFIX" install > /dev/null

GENERATOR=()
command -v ninja > /dev/null && GENERATOR=(-G Ninja) || { [ "$WINDOWS" = 1 ] && GENERATOR=(-G "NMake Makefiles"); }

# Static, release, /MT on Windows (the variable and the flags both, for projects that set their own).
cmake_static() { # source build-dir extra...
	local source="$1" build="$2"
	shift 2
	local flags=()
	if [ "$WINDOWS" = 1 ]; then
		flags=(-DCMAKE_MSVC_RUNTIME_LIBRARY=MultiThreaded -DCMAKE_POLICY_DEFAULT_CMP0091=NEW
			"-DCMAKE_C_FLAGS_RELEASE=-MT -O2 -Ob2 -DNDEBUG" "-DCMAKE_CXX_FLAGS_RELEASE=-MT -O2 -Ob2 -DNDEBUG")
		# Dashes, not slashes: MSYS2 rewrites a lone "/MT" argument into a path under its root.
	else
		flags=(-DCMAKE_POSITION_INDEPENDENT_CODE=ON)
	fi
	rm -rf "$build"
	"$CMAKE" -S "$source" -B "$build" "${GENERATOR[@]}" -DCMAKE_BUILD_TYPE=Release -DBUILD_SHARED_LIBS=OFF \
		-DCMAKE_INSTALL_PREFIX="$(native_path "$PREFIX")" -DCMAKE_INSTALL_LIBDIR=lib "${flags[@]}" "$@" > "$build.log" 2>&1 || { tail -40 "$build.log" >&2; exit 1; }
	"$CMAKE" --build "$build" --parallel "$JOBS" >> "$build.log" || { tail -40 "$build.log" >&2; exit 1; }
	"$CMAKE" --install "$build" >> "$build.log" || { tail -40 "$build.log" >&2; exit 1; }
}

# SVT-AV1 (BSD-3-Clause-Clear), and on Windows the oneVPL dispatcher (MIT).
cmake_static "$WORK/svt-av1" "$WORK/svt-av1-out" -DBUILD_APPS=OFF -DBUILD_TESTING=OFF -DBUILD_DEC=OFF
# FFmpeg passes pkg-config cflags to the linker too; MSVC's link rejects -UEB_DLL (static needs no undef).
sed -i 's/ -UEB_DLL//' "$PREFIX/lib/pkgconfig/SvtAv1Enc.pc"
if [ "$WINDOWS" = 1 ]; then
	cmake_static "$WORK/libvpl" "$WORK/libvpl-out" -DUSE_MSVC_STATIC_RUNTIME=ON -DBUILD_TESTS=OFF -DBUILD_EXAMPLES=OFF \
		-DINSTALL_EXAMPLES=OFF -DINSTALL_DEV=ON -DINSTALL_LIB=ON -DCMAKE_INSTALL_SYSTEM_RUNTIME_LIBS_SKIP=TRUE
	# The static dispatcher reads the registry and formats GUIDs; its vpl.pc leaves those out.
	sed -i 's/^Libs.private:.*/Libs.private: -ladvapi32 -lole32/' "$PREFIX/lib/pkgconfig/vpl.pc"
fi
rm -rf "$PREFIX/bin" "$PREFIX/share"

export PKG_CONFIG_PATH="$PREFIX/lib/pkgconfig"
EXTRA_CFLAGS="-I$(native_path "$PREFIX/include")"
HW=()

if [ "$WINDOWS" = 1 ]; then
	TOOLCHAIN=(--toolchain=msvc --target-os=win64 --arch=x86_64)
	EXTRA_CFLAGS="-MT $EXTRA_CFLAGS"
	EXTRA_LDFLAGS="-LIBPATH:$(native_path "$PREFIX/lib")"
	HW=(--enable-libvpl --enable-encoder=h264_qsv,hevc_qsv,av1_qsv
		--enable-mediafoundation --enable-encoder=h264_mf,hevc_mf
		--enable-d3d11va --enable-d3d12va --enable-dxva2)
	if [ -n "$AMF_INCLUDE" ]; then
		EXTRA_CFLAGS="$EXTRA_CFLAGS -I$(native_path "$AMF_INCLUDE")"
		HW+=(--enable-amf --enable-encoder=h264_amf,hevc_amf,av1_amf)
	fi
else
	TOOLCHAIN=(--enable-pic)
	EXTRA_LDFLAGS="-L$PREFIX/lib"
fi

CONFIGURE=(
	"${TOOLCHAIN[@]}" --prefix="$PREFIX"
	--enable-static --disable-shared --disable-programs --disable-doc --disable-debug --disable-network
	--disable-autodetect --disable-everything
	--extra-cflags="$EXTRA_CFLAGS" --extra-ldflags="$EXTRA_LDFLAGS" --pkg-config-flags=--static
	--enable-avcodec --enable-avformat --enable-avutil --enable-swscale --enable-swresample
	--disable-avdevice --disable-avfilter
	# NVIDIA (the runtime comes with the driver).
	--enable-ffnvcodec --enable-nvenc --enable-encoder=h264_nvenc,hevc_nvenc,av1_nvenc
	"${HW[@]}"
	--enable-libsvtav1 --enable-encoder=libsvtav1
	--enable-encoder=prores_ks,dnxhd,ffv1,aac,opus,pcm_s16le,pcm_s24le,pcm_f32le
	--enable-muxer=mp4,mov,matroska,ipod
	--enable-protocol=file
	--enable-parser=h264,hevc,av1
	--enable-bsf=h264_mp4toannexb,hevc_mp4toannexb,extract_extradata,aac_adtstoasc
)
[ "$WINDOWS" = 1 ] || CONFIGURE+=(--enable-decoder=h264,aac --enable-demuxer=mov) # linux-only: the startup film.

cd "$WORK/ffmpeg"
make distclean > /dev/null 2>&1 || true
./configure "${CONFIGURE[@]}" > "$WORK/ffmpeg-configure.log" || { tail -30 ffbuild/config.log >&2; exit 1; }
make -j"$JOBS" > "$WORK/ffmpeg-build.log" 2>&1 || { grep -iE "error|fatal" "$WORK/ffmpeg-build.log" | tail -40 >&2; exit 1; }
make install > /dev/null

# The output: headers, static libraries (FFmpeg's MSVC build names them libavcodec.a: renamed
# to avcodec.lib), no DLLs.
STAGE="$OUT.stage"
rm -rf "$STAGE"
mkdir -p "$STAGE/lib"
cp -r "$PREFIX/include" "$STAGE/include"
for a in "$PREFIX"/lib/*.lib "$PREFIX"/lib/*.a; do
	[ -e "$a" ] || continue
	name="$(basename "$a")"
	if [ "$WINDOWS" = 1 ] && [[ "$name" == lib*.a ]]; then
		name="${name#lib}"
		name="${name%.a}.lib"
	fi
	cp "$a" "$STAGE/lib/$name"
done

# Every library must use the static runtime.
if [ "$WINDOWS" = 1 ]; then
	for lib in "$STAGE"/lib/*.lib; do
		directives="$(dumpbin -nologo -directives "$(native_path "$lib")" 2> /dev/null || true)"
		if printf '%s\n' "$directives" | grep -i 'DEFAULTLIB:"\?MSVCRT' > /dev/null; then
			echo "build-ffmpeg: $(basename "$lib") uses the DLL runtime (/MD)" >&2
			exit 1
		fi
	done
fi

mv "$OUT/SOURCES.txt.new" "$STAGE/SOURCES.txt"
{
	echo "Built $(date -u +%Y-%m-%dT%H:%M:%SZ) on $(uname -s)"
	[ "$WINDOWS" = 1 ] && cl 2>&1 | head -1
	echo "configure ${CONFIGURE[*]}"
} > "$STAGE/BUILD.txt"

# Replace the output in one step (a half-written output is never mistaken for a build).
find "$OUT" -mindepth 1 -maxdepth 1 -exec rm -rf {} +
mv "$STAGE"/* "$OUT"/
rmdir "$STAGE"
echo "build-ffmpeg: FFmpeg $FFMPEG_TAG installed in $OUT"

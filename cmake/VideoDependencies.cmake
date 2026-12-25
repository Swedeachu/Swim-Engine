# Video export dependencies (Engine/Systems/Video).
#
# Media Foundation (Windows, part of the OS): H.264/HEVC/AV1 in MP4 with the hardware encoders
# the GPU driver installs, and AAC audio. Always on Windows.
#
# FFmpeg (LGPL, static, no GPL parts; docs/ThirdParty-FFmpeg.md), found in this order:
#   1. SWIM_FFMPEG_ROOT (a folder with include/ and lib/, e.g. a hand-run build-ffmpeg.sh);
#   2. the per-user dependency cache, from an earlier configure on this machine;
#   3. the pinned prebuilt archive (SWIM_FFMPEG_PREBUILT_URL + SHA256), when a URL is set;
#   4. built once on this machine (SWIM_FFMPEG_AUTO_BUILD): tools/ffmpeg/build-ffmpeg.sh, on
#      Windows inside a private pinned MSYS2 copy with this configure's MSVC environment, on
#      Linux with the system toolchain.
# The cache lives outside the repository (SWIM_DEPENDENCY_CACHE), so clean builds keep it; its
# folder is keyed by the pins and the build script, so a pin change builds again. Disconnected
# configures (FETCHCONTENT_FULLY_DISCONNECTED: soft builds) never download or build. Nothing here
# fails the configure: without FFmpeg the export uses Media Foundation and PNG sequences.

set(SWIM_FFMPEG_VERSION "n9.1" CACHE INTERNAL "Pinned FFmpeg tag (tools/ffmpeg/build-ffmpeg.sh)")
set(SWIM_FFMPEG_ROOT "" CACHE PATH "A static FFmpeg build (include/, lib/); empty: the dependency cache")
# Build trees configured before the dependency cache kept the old in-repository default.
if(SWIM_FFMPEG_ROOT MATCHES "/\\.cache/cpm/swim_ffmpeg/")
	set(SWIM_FFMPEG_ROOT "" CACHE PATH "A static FFmpeg build (include/, lib/); empty: the dependency cache" FORCE)
endif()
set(SWIM_FFMPEG_PREBUILT_URL "" CACHE STRING "Pinned prebuilt FFmpeg archive (tools/ffmpeg/package-ffmpeg.*); empty: none")
set(SWIM_FFMPEG_PREBUILT_SHA256 "" CACHE STRING "SHA256 of SWIM_FFMPEG_PREBUILT_URL")
option(SWIM_FFMPEG_AUTO_BUILD "Build FFmpeg once on this machine when no build is found (slow, once)" ON)
set(SWIM_MSYS2_URL "https://github.com/msys2/msys2-installer/releases/download/2026-11-20/msys2-base-x86_64-20261120.tar.xz"
	CACHE STRING "Pinned MSYS2 base archive the Windows FFmpeg build runs in")
set(SWIM_MSYS2_SHA256 "bd267f65e3656706d5e3b27d4f7d6c498e8ee3a54fcc3be200b7079bfc01f74a" CACHE STRING "SHA256 of SWIM_MSYS2_URL")

# Not in %LOCALAPPDATA%: Windows keeps what a packaged app (from the Store, or an MSIX one) writes
# there to that app alone, so a build made inside one names files that no other program can see.
if(WIN32 AND DEFINED ENV{USERPROFILE})
	set(swim_default_dependency_cache "$ENV{USERPROFILE}/.swim-engine/deps")
elseif(DEFINED ENV{XDG_CACHE_HOME})
	set(swim_default_dependency_cache "$ENV{XDG_CACHE_HOME}/swim-engine/deps")
else()
	set(swim_default_dependency_cache "$ENV{HOME}/.cache/swim-engine/deps")
endif()
set(SWIM_DEPENDENCY_CACHE "${swim_default_dependency_cache}" CACHE PATH
	"Per-user cache for slow-to-build dependencies (kept by clean builds)")
file(TO_CMAKE_PATH "${SWIM_DEPENDENCY_CACHE}" SWIM_DEPENDENCY_CACHE_DIR)

# Build trees configured before that moved: they follow, and FFmpeg is copied instead of built again.
set(swim_old_dependency_cache "")
if(WIN32 AND DEFINED ENV{LOCALAPPDATA})
	file(TO_CMAKE_PATH "$ENV{LOCALAPPDATA}/SwimEngine/deps" swim_old_dependency_cache)
	if(SWIM_DEPENDENCY_CACHE_DIR STREQUAL swim_old_dependency_cache)
		set(SWIM_DEPENDENCY_CACHE "${swim_default_dependency_cache}" CACHE PATH
			"Per-user cache for slow-to-build dependencies (kept by clean builds)" FORCE)
		file(TO_CMAKE_PATH "${SWIM_DEPENDENCY_CACHE}" SWIM_DEPENDENCY_CACHE_DIR)
	endif()
endif()

set(SWIM_FFMPEG_AVAILABLE OFF)
set(SWIM_MEDIA_FOUNDATION_AVAILABLE OFF)

if(WIN32)
	set(SWIM_MEDIA_FOUNDATION_AVAILABLE ON)
	set(swim_ffmpeg_platform "windows-x64-msvc")
	set(swim_ffmpeg_probe "lib/avcodec.lib")
else()
	set(swim_ffmpeg_platform "${CMAKE_SYSTEM_NAME}-${CMAKE_SYSTEM_PROCESSOR}")
	string(TOLOWER "${swim_ffmpeg_platform}" swim_ffmpeg_platform)
	set(swim_ffmpeg_probe "lib/libavcodec.a")
endif()

# The cache key: the tag plus the script (which holds every pin and the configure line).
set(swim_ffmpeg_script "${CMAKE_CURRENT_LIST_DIR}/../tools/ffmpeg/build-ffmpeg.sh")
file(READ "${swim_ffmpeg_script}" swim_ffmpeg_script_text)
if(WIN32)
	# Lines for Linux alone do not make a Windows build any older.
	string(REGEX REPLACE "[^\n]*# linux-only[^\n]*\n" "" swim_ffmpeg_script_text "${swim_ffmpeg_script_text}")
endif()
string(SHA256 swim_ffmpeg_script_hash "${swim_ffmpeg_script_text}")
string(SUBSTRING "${swim_ffmpeg_script_hash}" 0 12 swim_ffmpeg_script_hash)
set(SWIM_FFMPEG_CACHE_DIR "${SWIM_DEPENDENCY_CACHE_DIR}/ffmpeg-${SWIM_FFMPEG_VERSION}-${swim_ffmpeg_script_hash}-${swim_ffmpeg_platform}")

function(swim_ffmpeg_valid folder result)
	if(EXISTS "${folder}/include/libavcodec/avcodec.h" AND EXISTS "${folder}/${swim_ffmpeg_probe}")
		set(${result} TRUE PARENT_SCOPE)
	else()
		set(${result} FALSE PARENT_SCOPE)
	endif()
endfunction()

# Downloads a pinned file into the dependency cache (kept, verified by hash). Sets <result> to
# the file, or empty with a warning.
function(swim_download_pinned url sha256 result)
	get_filename_component(name "${url}" NAME)
	set(file "${SWIM_DEPENDENCY_CACHE_DIR}/downloads/${name}")
	if(EXISTS "${file}")
		file(SHA256 "${file}" actual)
		if(actual STREQUAL sha256)
			set(${result} "${file}" PARENT_SCOPE)
			return()
		endif()
		file(REMOVE "${file}")
	endif()
	message(STATUS "Downloading ${url}")
	file(DOWNLOAD "${url}" "${file}.part" EXPECTED_HASH SHA256=${sha256} STATUS status TLS_VERIFY ON)
	list(GET status 0 code)
	if(NOT code EQUAL 0)
		list(GET status 1 reason)
		file(REMOVE "${file}.part")
		message(WARNING "Video export: cannot download ${url}: ${reason}")
		set(${result} "" PARENT_SCOPE)
		return()
	endif()
	file(RENAME "${file}.part" "${file}")
	set(${result} "${file}" PARENT_SCOPE)
endfunction()

# Builds FFmpeg into SWIM_FFMPEG_CACHE_DIR. Warns and returns on any failure.
function(swim_ffmpeg_auto_build)
	set(work "${SWIM_DEPENDENCY_CACHE_DIR}/ffmpeg-work")
	set(log "${SWIM_DEPENDENCY_CACHE_DIR}/ffmpeg-${SWIM_FFMPEG_VERSION}-${swim_ffmpeg_platform}.log")
	file(MAKE_DIRECTORY "${work}")

	if(WIN32)
		find_program(swim_cl cl.exe NO_CACHE)
		if(NOT swim_cl OR NOT MSVC)
			message(WARNING "Video export: FFmpeg is built with MSVC; configure from the MSVC environment (the build scripts do). "
				"Using Media Foundation.")
			return()
		endif()

		# A private MSYS2 (make, nasm, pkg-config, git), set up once.
		string(REGEX MATCH "[0-9]+\\.tar\\.xz$" msys_date "${SWIM_MSYS2_URL}")
		string(REPLACE ".tar.xz" "" msys_date "${msys_date}")
		set(msys "${SWIM_DEPENDENCY_CACHE_DIR}/msys2-${msys_date}/msys64")
		if(NOT EXISTS "${msys}/.swim-ready")
			swim_download_pinned("${SWIM_MSYS2_URL}" "${SWIM_MSYS2_SHA256}" archive)
			if(NOT archive)
				return()
			endif()
			message(STATUS "Video export: setting up a private MSYS2 for the FFmpeg build (once)")
			file(REMOVE_RECURSE "${SWIM_DEPENDENCY_CACHE_DIR}/msys2-${msys_date}")
			file(ARCHIVE_EXTRACT INPUT "${archive}" DESTINATION "${SWIM_DEPENDENCY_CACHE_DIR}/msys2-${msys_date}")
			# The first login shell initializes the keyring; then the build tools.
			execute_process(
				COMMAND "${msys}/usr/bin/bash.exe" -lc "true"
				OUTPUT_FILE "${log}" ERROR_FILE "${log}.setup" RESULT_VARIABLE code)
			execute_process(
				COMMAND "${msys}/usr/bin/bash.exe" -lc "pacman -Sy --needed --noconfirm make diffutils nasm pkgconf git"
				OUTPUT_FILE "${log}" ERROR_FILE "${log}.setup" RESULT_VARIABLE code)
			if(NOT code EQUAL 0)
				message(WARNING "Video export: the MSYS2 setup failed (${log}.setup). Using Media Foundation.")
				return()
			endif()
			file(TOUCH "${msys}/.swim-ready")
		endif()
		set(command "${CMAKE_COMMAND}" -E env MSYS2_PATH_TYPE=inherit MSYSTEM=MSYS CHERE_INVOKING=1
			"SWIM_FFMPEG_WORK=${work}" "SWIM_CMAKE=${CMAKE_COMMAND}"
			"${msys}/usr/bin/bash.exe" --noprofile --norc "${swim_ffmpeg_script}" "${SWIM_FFMPEG_CACHE_DIR}")
	else()
		foreach(tool make nasm pkg-config git)
			find_program(swim_tool_${tool} ${tool} NO_CACHE)
			if(NOT swim_tool_${tool})
				message(WARNING "Video export: building FFmpeg needs ${tool} (install it, then configure again). "
					"Using PNG sequences only.")
				return()
			endif()
		endforeach()
		set(command "${CMAKE_COMMAND}" -E env "SWIM_FFMPEG_WORK=${work}" "SWIM_CMAKE=${CMAKE_COMMAND}"
			bash "${swim_ffmpeg_script}" "${SWIM_FFMPEG_CACHE_DIR}")
	endif()

	message(STATUS "Video export: building FFmpeg ${SWIM_FFMPEG_VERSION} once on this machine; this takes a while "
		"(log: ${log})")
	execute_process(COMMAND ${command} OUTPUT_FILE "${log}" ERROR_FILE "${log}.err" RESULT_VARIABLE code)
	if(NOT code EQUAL 0)
		file(READ "${log}.err" errors LIMIT 4000)
		message(WARNING "Video export: the FFmpeg build failed (${log}, ${log}.err):\n${errors}\nUsing Media Foundation.")
		file(REMOVE_RECURSE "${SWIM_FFMPEG_CACHE_DIR}")
		return()
	endif()
	file(REMOVE_RECURSE "${work}")
endfunction()

set(swim_ffmpeg_found "")

if(SWIM_FFMPEG_ROOT)
	swim_ffmpeg_valid("${SWIM_FFMPEG_ROOT}" valid)
	if(valid)
		set(swim_ffmpeg_found "${SWIM_FFMPEG_ROOT}")
	else()
		message(WARNING "Video export: SWIM_FFMPEG_ROOT (${SWIM_FFMPEG_ROOT}) has no include/libavcodec or ${swim_ffmpeg_probe}")
	endif()
else()
	file(MAKE_DIRECTORY "${SWIM_DEPENDENCY_CACHE_DIR}")
	# One configure at a time fills the cache (another tree configuring in parallel waits).
	file(LOCK "${SWIM_DEPENDENCY_CACHE_DIR}/ffmpeg.lock" GUARD FILE TIMEOUT 7200 RESULT_VARIABLE lock_result)
	swim_ffmpeg_valid("${SWIM_FFMPEG_CACHE_DIR}" valid)

	if(NOT valid AND swim_old_dependency_cache)
		get_filename_component(name "${SWIM_FFMPEG_CACHE_DIR}" NAME)
		swim_ffmpeg_valid("${swim_old_dependency_cache}/${name}" old_valid)
		if(old_valid)
			file(COPY "${swim_old_dependency_cache}/${name}" DESTINATION "${SWIM_DEPENDENCY_CACHE_DIR}")
			swim_ffmpeg_valid("${SWIM_FFMPEG_CACHE_DIR}" valid)
		endif()
	endif()

	if(NOT valid AND FETCHCONTENT_FULLY_DISCONNECTED)
		message(WARNING "Video export: no FFmpeg in ${SWIM_FFMPEG_CACHE_DIR} and this configure is disconnected "
			"(a soft build); a clean build fetches or builds it. Using Media Foundation.")
	elseif(NOT valid AND SWIM_FFMPEG_PREBUILT_URL)
		swim_download_pinned("${SWIM_FFMPEG_PREBUILT_URL}" "${SWIM_FFMPEG_PREBUILT_SHA256}" archive)
		if(archive)
			file(REMOVE_RECURSE "${SWIM_FFMPEG_CACHE_DIR}")
			file(ARCHIVE_EXTRACT INPUT "${archive}" DESTINATION "${SWIM_FFMPEG_CACHE_DIR}")
			swim_ffmpeg_valid("${SWIM_FFMPEG_CACHE_DIR}" valid)
		endif()
	endif()

	if(NOT valid AND NOT FETCHCONTENT_FULLY_DISCONNECTED AND SWIM_FFMPEG_AUTO_BUILD)
		swim_ffmpeg_auto_build()
		swim_ffmpeg_valid("${SWIM_FFMPEG_CACHE_DIR}" valid)
	endif()

	if(valid)
		set(swim_ffmpeg_found "${SWIM_FFMPEG_CACHE_DIR}")
	endif()
	file(LOCK "${SWIM_DEPENDENCY_CACHE_DIR}/ffmpeg.lock" RELEASE)
endif()

if(swim_ffmpeg_found)
	add_library(SwimFFmpeg INTERFACE)
	add_library(Swim::FFmpeg ALIAS SwimFFmpeg)
	target_include_directories(SwimFFmpeg SYSTEM INTERFACE "${swim_ffmpeg_found}/include")

	# Link order: users before what they use.
	foreach(name avformat avcodec swscale swresample avutil SvtAv1Enc vpl)
		if(WIN32 AND EXISTS "${swim_ffmpeg_found}/lib/${name}.lib")
			target_link_libraries(SwimFFmpeg INTERFACE "${swim_ffmpeg_found}/lib/${name}.lib")
		elseif(NOT WIN32 AND EXISTS "${swim_ffmpeg_found}/lib/lib${name}.a")
			target_link_libraries(SwimFFmpeg INTERFACE "${swim_ffmpeg_found}/lib/lib${name}.a")
		endif()
	endforeach()

	if(WIN32)
		target_link_libraries(SwimFFmpeg INTERFACE mfplat mfuuid strmiids ole32 oleaut32 bcrypt user32 secur32 ws2_32 advapi32
			shlwapi d3d11 dxgi)
	else()
		find_package(Threads)
		target_link_libraries(SwimFFmpeg INTERFACE Threads::Threads m ${CMAKE_DL_LIBS})
	endif()
	set(SWIM_FFMPEG_AVAILABLE ON)
	if(NOT WIN32)
		set(SWIM_FFMPEG_DECODERS ON) # The startup film's player.
	endif()
	message(STATUS "Video export: FFmpeg ${SWIM_FFMPEG_VERSION} from ${swim_ffmpeg_found}")
else()
	message(STATUS "Video export: no FFmpeg; Media Foundation (Windows) and PNG sequences")
endif()

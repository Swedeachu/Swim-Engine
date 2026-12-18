# NVIDIA Streamline (core MIT; the DLSS, frame generation and Reflex plugins ship under NVIDIA's
# own licences, next to each DLL): upscaling (DLSS Super Resolution and DLAA), DLSS Ray
# Reconstruction, DLSS Frame Generation and Reflex, for the Direct3D 12 and Vulkan backends.
# The pinned SDK release is downloaded into the CPM cache (SHA256-checked) when it is missing,
# and its signed production DLLs are copied to Streamline/ beside every engine executable
# (swim_configure_engine_executable). Only the headers are compiled against: the backends load
# sl.interposer.dll at run time after checking its signature, so an executable without the
# folder, or a machine without an NVIDIA GPU, runs without these features.
# Sets SWIM_STREAMLINE_AVAILABLE, SWIM_STREAMLINE_BIN and the SwimStreamline target.

set(SWIM_STREAMLINE_VERSION "2.14.16" CACHE INTERNAL "Pinned Streamline SDK release")
set(SWIM_STREAMLINE_URL "https://github.com/NVIDIA-RTX/Streamline/releases/download/v2.14.16/streamline-sdk-v2.14.16.zip"
	CACHE STRING "Pinned Streamline SDK archive")
set(SWIM_STREAMLINE_SHA256 "32041e51db0cab709a271b72a352281b690c2abbd669a827809401a5dd23956b" CACHE STRING "SHA256 of SWIM_STREAMLINE_URL")
option(SWIM_ENABLE_STREAMLINE "Use NVIDIA Streamline (DLSS, frame generation, Reflex) when the SDK can be had" ON)

# The production plugins the engine loads; the SDK's development/ folder (watermarked, unsigned
# builds) is never shipped.
set(SWIM_STREAMLINE_RUNTIME_FILES
	sl.interposer.dll sl.common.dll sl.dlss.dll sl.dlss_d.dll sl.dlss_g.dll sl.reflex.dll sl.pcl.dll
	nvngx_dlss.dll nvngx_dlssd.dll nvngx_dlssg.dll NvLowLatencyVk.dll
	nvngx_dlss.license.txt reflex.license.txt CACHE INTERNAL "Streamline files shipped beside executables")
# The latency plugins alone, in Streamline/ itself; the full set goes in Streamline/Upscaling/,
# which the engine only opens when a feature in it is wanted (each library costs startup time).
set(SWIM_STREAMLINE_CORE_FILES
	sl.interposer.dll sl.common.dll sl.reflex.dll sl.pcl.dll NvLowLatencyVk.dll reflex.license.txt
	CACHE INTERNAL "Streamline files in the latency-only folder")

set(SWIM_STREAMLINE_AVAILABLE OFF)
set(SWIM_STREAMLINE_BIN "")

if(WIN32 AND SWIM_ENABLE_STREAMLINE AND CMAKE_SIZEOF_VOID_P EQUAL 8 AND NOT SWIM_OFFLINE_DEPENDENCY_STUBS)
	set(swim_sl_root "${CPM_SOURCE_CACHE}/streamline/${SWIM_STREAMLINE_VERSION}")
	if(CMAKE_SYSTEM_PROCESSOR MATCHES "^(ARM64|arm64|aarch64)$")
		set(swim_sl_bin "")
	else()
		set(swim_sl_bin "${swim_sl_root}/bin/x64")
	endif()

	if(swim_sl_bin AND NOT EXISTS "${swim_sl_bin}/sl.interposer.dll" AND NOT FETCHCONTENT_FULLY_DISCONNECTED)
		set(swim_sl_archive "${CPM_SOURCE_CACHE}/streamline/streamline-sdk-v${SWIM_STREAMLINE_VERSION}.zip")
		set(swim_sl_have_archive OFF)
		if(EXISTS "${swim_sl_archive}")
			file(SHA256 "${swim_sl_archive}" swim_sl_actual)
			if(swim_sl_actual STREQUAL SWIM_STREAMLINE_SHA256)
				set(swim_sl_have_archive ON)
			endif()
		endif()
		if(NOT swim_sl_have_archive)
			message(STATUS "Downloading Streamline ${SWIM_STREAMLINE_VERSION} (276 MB) to ${swim_sl_archive}")
			file(DOWNLOAD "${SWIM_STREAMLINE_URL}" "${swim_sl_archive}.part" EXPECTED_HASH SHA256=${SWIM_STREAMLINE_SHA256}
				STATUS swim_sl_status TLS_VERIFY ON)
			list(GET swim_sl_status 0 swim_sl_code)
			if(swim_sl_code EQUAL 0)
				file(RENAME "${swim_sl_archive}.part" "${swim_sl_archive}")
				set(swim_sl_have_archive ON)
			else()
				list(GET swim_sl_status 1 swim_sl_reason)
				file(REMOVE "${swim_sl_archive}.part")
				message(WARNING "Cannot download Streamline ${SWIM_STREAMLINE_VERSION}: ${swim_sl_reason}")
			endif()
		endif()
		if(swim_sl_have_archive)
			file(REMOVE_RECURSE "${swim_sl_root}")
			file(ARCHIVE_EXTRACT INPUT "${swim_sl_archive}" DESTINATION "${swim_sl_root}"
				PATTERNS "include/*" "bin/x64/*" "license.txt" "3rd-party-licenses.md")
		endif()
	endif()

	if(swim_sl_bin AND EXISTS "${swim_sl_root}/include/sl.h" AND EXISTS "${swim_sl_bin}/sl.interposer.dll")
		add_library(SwimStreamline INTERFACE IMPORTED GLOBAL)
		set_target_properties(SwimStreamline PROPERTIES
			INTERFACE_INCLUDE_DIRECTORIES "${swim_sl_root}/include"
			INTERFACE_COMPILE_DEFINITIONS "SWIM_WITH_STREAMLINE=1")
		set(SWIM_STREAMLINE_AVAILABLE ON)
		set(SWIM_STREAMLINE_BIN "${swim_sl_bin}")
		message(STATUS "Streamline: ${swim_sl_root}")
	else()
		message(STATUS "Streamline: not available (no DLSS, frame generation or Reflex)")
	endif()
endif()

set(SWIM_STREAMLINE_AVAILABLE "${SWIM_STREAMLINE_AVAILABLE}" CACHE INTERNAL "Streamline SDK found")
set(SWIM_STREAMLINE_BIN "${SWIM_STREAMLINE_BIN}" CACHE INTERNAL "Folder with Streamline's runtime DLLs")
set(SWIM_STREAMLINE_ROOT "${CPM_SOURCE_CACHE}/streamline/${SWIM_STREAMLINE_VERSION}" CACHE INTERNAL "Streamline SDK root")

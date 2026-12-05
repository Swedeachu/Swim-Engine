# DXC (dxcompiler.dll, dxil.dll, MIT/NCSA): Slang compiles DXIL through it, at build time for the
# runtime shaders and at run time in the shader lab and hot reload. A pinned release is
# downloaded into the CPM cache (SHA256-checked) and shipped beside executables
# (swim_configure_engine_executable), so nothing comes from the Windows SDK. When the pin
# cannot be had (offline and not cached), the newest Windows SDK's copy is the fallback.
# Sets SWIM_SLANG_DXC_DIR (a folder with dxcompiler.dll and dxil.dll; empty: no DXIL).

set(SWIM_DXC_VERSION "1.10.2611" CACHE INTERNAL "Pinned DXC release")
set(SWIM_DXC_URL "https://github.com/microsoft/DirectXShaderCompiler/releases/download/v1.10.2611/dxc_2026_11_26.zip"
	CACHE STRING "Pinned DXC release archive")
set(SWIM_DXC_SHA256 "c3a3a2ae487b80907671eb2b141749a875fe316f50de228d1bf20eb96374f113" CACHE STRING "SHA256 of SWIM_DXC_URL")

set(SWIM_SLANG_DXC_DIR "")

if(WIN32 AND SWIM_ENABLE_D3D12_RHI AND NOT SWIM_OFFLINE_DEPENDENCY_STUBS)
	set(swim_dxc_root "${CPM_SOURCE_CACHE}/dxc/${SWIM_DXC_VERSION}")
	if(CMAKE_SYSTEM_PROCESSOR MATCHES "^(ARM64|arm64|aarch64)$")
		set(swim_dxc_bin "${swim_dxc_root}/bin/arm64")
	else()
		set(swim_dxc_bin "${swim_dxc_root}/bin/x64")
	endif()

	if(NOT EXISTS "${swim_dxc_bin}/dxcompiler.dll" AND NOT FETCHCONTENT_FULLY_DISCONNECTED)
		set(swim_dxc_archive "${CPM_SOURCE_CACHE}/dxc/dxc-${SWIM_DXC_VERSION}.zip")
		message(STATUS "Downloading DXC ${SWIM_DXC_VERSION} to ${swim_dxc_archive}")
		file(DOWNLOAD "${SWIM_DXC_URL}" "${swim_dxc_archive}" EXPECTED_HASH SHA256=${SWIM_DXC_SHA256} STATUS swim_dxc_status TLS_VERIFY ON)
		list(GET swim_dxc_status 0 swim_dxc_code)
		if(swim_dxc_code EQUAL 0)
			file(REMOVE_RECURSE "${swim_dxc_root}")
			file(ARCHIVE_EXTRACT INPUT "${swim_dxc_archive}" DESTINATION "${swim_dxc_root}")
		else()
			list(GET swim_dxc_status 1 swim_dxc_reason)
			file(REMOVE "${swim_dxc_archive}")
			message(WARNING "Cannot download DXC ${SWIM_DXC_VERSION}: ${swim_dxc_reason}")
		endif()
	endif()

	if(EXISTS "${swim_dxc_bin}/dxcompiler.dll" AND EXISTS "${swim_dxc_bin}/dxil.dll")
		set(SWIM_SLANG_DXC_DIR "${swim_dxc_bin}")
	else()
		# Fallback: the Windows SDK's copy (development machines only; not shipped from there).
		set(swim_dxc_candidates "")
		if(DEFINED ENV{WindowsSdkDir} AND DEFINED ENV{WindowsSDKVersion})
			file(TO_CMAKE_PATH "$ENV{WindowsSdkDir}bin/$ENV{WindowsSDKVersion}x64" swim_dxc_candidates)
		endif()
		file(GLOB swim_sdk_bins LIST_DIRECTORIES true "C:/Program Files (x86)/Windows Kits/10/bin/10.*")
		list(SORT swim_sdk_bins COMPARE NATURAL ORDER DESCENDING)
		foreach(bin IN LISTS swim_sdk_bins)
			list(APPEND swim_dxc_candidates "${bin}/x64")
		endforeach()
		foreach(candidate IN LISTS swim_dxc_candidates)
			if(EXISTS "${candidate}/dxcompiler.dll" AND EXISTS "${candidate}/dxil.dll")
				set(SWIM_SLANG_DXC_DIR "${candidate}")
				message(WARNING "DXC ${SWIM_DXC_VERSION} is not in the dependency cache; using the Windows SDK's (${candidate})")
				break()
			endif()
		endforeach()
	endif()

	if(NOT SWIM_SLANG_DXC_DIR)
		message(WARNING "No DXC: the Direct3D 12 backend is built without DXIL shaders")
	endif()
endif()

# Cached too, so host projects that embed the engine see it from their own directories
# (swim_configure_engine_executable, swim_add_runtime_shader).
set(SWIM_SLANG_DXC_DIR "${SWIM_SLANG_DXC_DIR}" CACHE INTERNAL "Folder with the DXC the build uses")

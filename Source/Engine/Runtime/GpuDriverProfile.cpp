#include "Engine/Runtime/GpuDriverProfile.h"

#if defined(_WIN32) && defined(SWIM_WITH_NVAPI) && SWIM_WITH_NVAPI
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <Windows.h>
#include <nvapi.h>
#include <NvApiDriverSettings.h>

#include <array>
#include <cwchar>
#include <filesystem>
#include <utility>
#endif

namespace Engine
{

#if defined(_WIN32) && defined(SWIM_WITH_NVAPI) && SWIM_WITH_NVAPI

	namespace
	{

		std::string Status(NvAPI_Status status)
		{
			NvAPI_ShortString text{};
			NvAPI_GetErrorMessage(status, text);
			return text;
		}

		void Copy(NvAPI_UnicodeString& destination, const std::wstring& source)
		{
			static_assert(sizeof(NvU16) == sizeof(wchar_t));
			wcsncpy_s(reinterpret_cast<wchar_t*>(destination), NVAPI_UNICODE_STRING_MAX, source.c_str(), _TRUNCATE);
		}

		struct Session
		{
			NvDRSSessionHandle Handle = nullptr;

			~Session()
			{
				if (Handle)
				{
					NvAPI_DRS_DestroySession(Handle);
				}
			}
		};

	} // namespace

	GpuDriverProfileResult ApplyGpuDriverProfile(bool dryRun)
	{
		GpuDriverProfileResult result;

		// NvAPI_Initialize fails without an NVIDIA driver (nvapi64.dll is the driver's).
		if (NvAPI_Initialize() != NVAPI_OK)
		{
			result.Summary = "no NVIDIA driver";
			return result;
		}

		// Declared before the session, so the session is destroyed first.
		struct Library
		{
			~Library() { NvAPI_Unload(); }
		} library;

		NvPhysicalGpuHandle gpus[NVAPI_MAX_PHYSICAL_GPUS]{};
		NvU32 gpuCount = 0;

		if (NvAPI_EnumPhysicalGPUs(gpus, &gpuCount) != NVAPI_OK || gpuCount == 0)
		{
			result.Summary = "no NVIDIA GPU";
			return result;
		}

		result.Available = true;
		wchar_t modulePath[MAX_PATH]{};
		GetModuleFileNameW(nullptr, modulePath, MAX_PATH);
		const std::filesystem::path executable(modulePath);
		const std::wstring appName = executable.filename().wstring();
		Session session;
		NvAPI_Status status = NvAPI_DRS_CreateSession(&session.Handle);

		if (status == NVAPI_OK)
		{
			status = NvAPI_DRS_LoadSettings(session.Handle);
		}

		if (status != NVAPI_OK)
		{
			result.Summary = "driver settings unavailable: " + Status(status);
			return result;
		}

		NvDRSProfileHandle profile = nullptr;
		NVDRS_APPLICATION application{};
		application.version = NVDRS_APPLICATION_VER;
		NvAPI_UnicodeString name{};
		Copy(name, appName);
		status = NvAPI_DRS_FindApplicationByName(session.Handle, name, &profile, &application);
		bool created = false;

		if (status == NVAPI_EXECUTABLE_NOT_FOUND)
		{
			created = true;

			if (dryRun)
			{
				profile = nullptr; // Nothing to compare against: every setting would change.
				status = NVAPI_OK;
			}
			else
			{
				NVDRS_PROFILE profileInfo{};
				profileInfo.version = NVDRS_PROFILE_VER;
				Copy(profileInfo.profileName, executable.stem().wstring());
				status = NvAPI_DRS_CreateProfile(session.Handle, &profileInfo, &profile);

				if (status == NVAPI_PROFILE_NAME_IN_USE)
				{
					status = NvAPI_DRS_FindProfileByName(session.Handle, profileInfo.profileName, &profile);
				}

				if (status == NVAPI_OK)
				{
					NVDRS_APPLICATION newApplication{};
					newApplication.version = NVDRS_APPLICATION_VER;
					Copy(newApplication.appName, appName);
					Copy(newApplication.userFriendlyName, executable.stem().wstring());
					status = NvAPI_DRS_CreateApplication(session.Handle, profile, &newApplication);
				}
			}
		}

		if (status != NVAPI_OK)
		{
			result.Summary = "cannot open the application profile: " + Status(status);
			return result;
		}

		const std::array<std::pair<NvU32, NvU32>, 3> wanted{ {
			{ PREFERRED_PSTATE_ID, PREFERRED_PSTATE_PREFER_MAX },
			{ SHIM_MCCOMPAT_ID, SHIM_MCCOMPAT_ENABLE },
			{ SHIM_RENDERING_MODE_ID, SHIM_RENDERING_MODE_ENABLE },
		} };
		int differing = 0;

		for (const auto& [id, value] : wanted)
		{
			NVDRS_SETTING current{};
			current.version = NVDRS_SETTING_VER;
			const bool same = profile && NvAPI_DRS_GetSetting(session.Handle, profile, id, &current) == NVAPI_OK &&
				current.settingLocation == NVDRS_CURRENT_PROFILE_LOCATION && current.u32CurrentValue == value;

			if (same)
			{
				continue;
			}

			++differing;

			if (!dryRun)
			{
				NVDRS_SETTING setting{};
				setting.version = NVDRS_SETTING_VER;
				setting.settingId = id;
				setting.settingType = NVDRS_DWORD_TYPE;
				setting.u32CurrentValue = value;
				status = NvAPI_DRS_SetSetting(session.Handle, profile, &setting);

				if (status != NVAPI_OK)
				{
					break;
				}
			}
		}

		std::string exe = executable.filename().string();
		result.Changed = differing > 0;

		if (status != NVAPI_OK)
		{
			result.Summary = "cannot set the profile for " + exe + ": " + Status(status);
		}
		else if (!result.Changed)
		{
			result.Summary = "profile for " + exe + " already asks for maximum performance and the discrete GPU";
		}
		else if (dryRun)
		{
			result.Summary = "dry run: " + std::to_string(differing) + " setting(s) of " + exe + (created ? " (no profile yet)" : "") + " would change";
		}
		else
		{
			status = NvAPI_DRS_SaveSettings(session.Handle);
			result.Saved = status == NVAPI_OK;
			result.Summary = result.Saved ? "profile for " + exe + " set to maximum performance and the discrete GPU (from the next launch)"
										  : "cannot save the profile for " + exe + ": " + Status(status);
		}

		return result;
	}

#else

	GpuDriverProfileResult ApplyGpuDriverProfile(bool)
	{
		return { false, false, false, "no vendor driver profile support in this build" };
	}

#endif

} // namespace Engine

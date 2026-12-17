#include "Engine/Systems/Renderer/RHI/Backends/Streamline/StreamlineDevice.h"

#if SWIM_WITH_STREAMLINE

	#include "Engine/Systems/Renderer/RHI/Backends/Streamline/StreamlineCore.h"

	#include <sl_security.h>

	#include <filesystem>
	#include <iterator>

namespace Swim::RhiStreamline
{

	std::shared_ptr<Runtime> Load(Rhi::DiagnosticLog& log, Api api)
	{
		wchar_t exe[MAX_PATH]{};

		if (GetModuleFileNameW(nullptr, exe, MAX_PATH) == 0)
		{
			return nullptr;
		}

		const auto folder = std::filesystem::path(exe).parent_path() / L"Streamline";
		const auto interposer = folder / L"sl.interposer.dll";
		std::error_code error;

		if (!std::filesystem::exists(interposer, error))
		{
			return nullptr;
		}

		if (!sl::security::verifyEmbeddedSignature(interposer.c_str()))
		{
			log.Record(Rhi::DiagnosticSeverity::Warning, "Streamline", "sl.interposer.dll is not signed by NVIDIA; not loaded");
			Logging::Write(Logging::Level::Warning, "[Streamline] sl.interposer.dll is not signed by NVIDIA; DLSS is off");
			return nullptr;
		}

		auto runtime = std::make_shared<Runtime>();
		runtime->module = LoadLibraryExW(interposer.c_str(), nullptr, LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32);
		auto& r = *runtime;

		if (!r.module || !r.Get(r.Init, "slInit") || !r.Get(r.Shutdown, "slShutdown") || !r.Get(r.IsFeatureSupported, "slIsFeatureSupported") ||
			!r.Get(r.SetFeatureLoaded, "slSetFeatureLoaded") || !r.Get(r.EvaluateFeature, "slEvaluateFeature") ||
			!r.Get(r.FreeResources, "slFreeResources") || !r.Get(r.SetTagForFrame, "slSetTagForFrame") ||
			!r.Get(r.UpgradeInterface, "slUpgradeInterface") || !r.Get(r.SetConstants, "slSetConstants") ||
			!r.Get(r.GetFeatureFunction, "slGetFeatureFunction") || !r.Get(r.GetNewFrameToken, "slGetNewFrameToken") ||
			(api == Api::D3D12 && !r.Get(r.SetD3DDevice, "slSetD3DDevice")) ||
			(api == Api::Vulkan && !(r.VulkanGetInstanceProcAddr = reinterpret_cast<void*>(GetProcAddress(r.module, "vkGetInstanceProcAddr")))))
		{
			r.Shutdown = nullptr;
			Logging::Write(Logging::Level::Warning, "[Streamline] sl.interposer.dll could not be loaded; DLSS is off");
			return nullptr;
		}

		const std::wstring pluginFolder = folder.wstring();
		const wchar_t* paths[] = { pluginFolder.c_str() };
		const sl::Feature features[] = { sl::kFeatureDLSS, sl::kFeatureDLSS_G, sl::kFeatureReflex, sl::kFeaturePCL };
		sl::Preferences preferences{};
		preferences.showConsole = false;
		preferences.logLevel = Logging::GetDebugLevel() >= 3 ? sl::LogLevel::eVerbose : sl::LogLevel::eDefault;
		preferences.pathsToPlugins = paths;
		preferences.numPathsToPlugins = 1;
		preferences.pathToLogsAndData = nullptr;
		preferences.logMessageCallback = &OnStreamlineMessage;
		// No over-the-air updates: the shipped, signed plugins are what runs.
		preferences.flags = sl::PreferenceFlags::eDisableCLStateTracking | sl::PreferenceFlags::eUseManualHooking |
							sl::PreferenceFlags::eUseFrameBasedResourceTagging;
		preferences.featuresToLoad = features;
		preferences.numFeaturesToLoad = static_cast<std::uint32_t>(std::size(features));
		preferences.engine = sl::EngineType::eCustom;
		preferences.engineVersion = "1.0";
		preferences.projectId = ProjectId;
		preferences.renderAPI = api == Api::Vulkan ? sl::RenderAPI::eVulkan : sl::RenderAPI::eD3D12;
		r.RenderApi = api;

		if (const auto result = r.Init(preferences, sl::kSDKVersion); result != sl::Result::eOk)
		{
			r.Shutdown = nullptr;
			Logging::Write(Logging::Level::Warning, "[Streamline] Not started: " + Describe(result));
			return nullptr;
		}

		log.Record(Rhi::DiagnosticSeverity::Info, "Streamline", "Streamline started from " + folder.string());
		return runtime;
	}

	void* GetVulkanInstanceProcAddr(const Runtime& runtime) { return runtime.VulkanGetInstanceProcAddr; }

} // namespace Swim::RhiStreamline

#else

namespace Swim::RhiStreamline
{

	std::shared_ptr<Runtime> Load(Rhi::DiagnosticLog&, Api) { return nullptr; }

	void* GetVulkanInstanceProcAddr(const Runtime&) { return nullptr; }

} // namespace Swim::RhiStreamline

#endif

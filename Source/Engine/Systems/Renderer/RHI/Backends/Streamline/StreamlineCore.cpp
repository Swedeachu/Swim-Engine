#include "Engine/Systems/Renderer/RHI/Backends/Streamline/StreamlineDevice.h"

#if SWIM_WITH_STREAMLINE

	#include "Engine/Systems/Renderer/RHI/Backends/Streamline/StreamlineCore.h"

	#include <sl_security.h>

	#include <filesystem>
	#include <iterator>
	#include <vector>

namespace Swim::RhiStreamline
{

	std::shared_ptr<Runtime> Load(Rhi::DiagnosticLog& log, Api api, std::uint32_t wanted)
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

		// Streamline opens every library in its plugin folder at startup (seconds for the large
		// models) and uses the first folder with plugins in it, so the latency plugins alone sit
		// in Streamline/ and the full set in Streamline/Upscaling/, used only when a feature
		// there is wanted.
		std::vector<sl::Feature> features{ sl::kFeatureReflex, sl::kFeaturePCL };

		for (const auto& [bit, feature] : { std::pair{ Rhi::UpscalerSuperResolution, sl::kFeatureDLSS },
				 std::pair{ Rhi::UpscalerRayReconstruction, sl::kFeatureDLSS_RR }, std::pair{ Rhi::UpscalerFrameGeneration, sl::kFeatureDLSS_G } })
		{
			if ((wanted & bit) != 0u)
			{
				features.push_back(feature);
			}
		}

		const auto full = folder / L"Upscaling";
		const bool hasFull = std::filesystem::exists(full, error);
		const std::wstring pluginFolder = (features.size() > 2 && hasFull ? full : folder).wstring();
		r.OnDemand = hasFull ? ~wanted & (Rhi::UpscalerSuperResolution | Rhi::UpscalerRayReconstruction | Rhi::UpscalerFrameGeneration) : 0u;
		const wchar_t* paths[] = { pluginFolder.c_str() };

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
		preferences.featuresToLoad = features.data();
		preferences.numFeaturesToLoad = static_cast<std::uint32_t>(features.size());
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

	void ShutDown(Runtime& runtime) { runtime.ShutDown(); }

} // namespace Swim::RhiStreamline

#else

namespace Swim::RhiStreamline
{

	std::shared_ptr<Runtime> Load(Rhi::DiagnosticLog&, Api, std::uint32_t) { return nullptr; }

	void* GetVulkanInstanceProcAddr(const Runtime&) { return nullptr; }

	void ShutDown(Runtime&) {}

} // namespace Swim::RhiStreamline

#endif

#pragma once

// Streamline's runtime and the backend-neutral half of a device using it; only for files built
// with SWIM_WITH_STREAMLINE (they include the SDK's headers).

#include "Engine/Systems/Renderer/RHI/Backends/Streamline/StreamlineDevice.h"

#include "Engine/Logging/Log.h"

#ifndef NOMINMAX
	#define NOMINMAX
#endif
#include <Windows.h>

#include <sl.h>
#include <sl_consts.h>
#include <sl_dlss.h>
#include <sl_dlss_d.h>
#include <sl_dlss_g.h>
#include <sl_helpers.h>
#include <sl_pcl.h>
#include <sl_reflex.h>

#include <algorithm>
#include <deque>
#include <mutex>
#include <stdexcept>
#include <string>

namespace Swim::RhiStreamline
{

	namespace Detail
	{

		namespace Logging = Engine::Logging;

		// Identifies this engine to the runtime (it has no NVIDIA application id).
		inline constexpr const char* ProjectId = "6f1c2d1e-8b7a-4f43-9d0e-2a5b7c3e9f14";
		inline const sl::ViewportHandle Viewport{ 0u };

		inline void OnStreamlineMessage(sl::LogType type, const char* message)
		{
			if (!message)
			{
				return;
			}

			std::string text(message);

			while (!text.empty() && (text.back() == '\n' || text.back() == '\r'))
			{
				text.pop_back();
			}

			if (type == sl::LogType::eError)
			{
				Logging::Write(Logging::Level::Warning, "[Streamline] " + text);
			}
			else if (Logging::GetDebugLevel() >= 2)
			{
				Logging::Write(Logging::Level::Debug, "[Streamline] " + text);
			}
		}

		inline std::string Describe(sl::Result result)
		{
			switch (result)
			{
			case sl::Result::eOk:
				return {};
			case sl::Result::eErrorDriverOutOfDate:
				return "the graphics driver is too old";
			case sl::Result::eErrorOSOutOfDate:
				return "Windows is too old";
			case sl::Result::eErrorOSDisabledHWS:
				return "hardware-accelerated GPU scheduling is off (Windows graphics settings)";
			case sl::Result::eErrorNoSupportedAdapterFound:
			case sl::Result::eErrorAdapterNotSupported:
				return "this GPU does not support it";
			default:
				return sl::getResultAsStr(result);
			}
		}

		inline sl::float4x4 ToMatrix(const std::array<float, 16>& m)
		{
			sl::float4x4 result;

			for (int row = 0; row < 4; ++row)
			{
				result.row[row] = { m[row * 4 + 0], m[row * 4 + 1], m[row * 4 + 2], m[row * 4 + 3] };
			}

			return result;
		}

		inline sl::DLSSMode ToDlssMode(Rhi::UpscalerQuality quality)
		{
			switch (quality)
			{
			case Rhi::UpscalerQuality::Native:
				return sl::DLSSMode::eDLAA;
			case Rhi::UpscalerQuality::Quality:
				return sl::DLSSMode::eMaxQuality;
			case Rhi::UpscalerQuality::Balanced:
				return sl::DLSSMode::eBalanced;
			case Rhi::UpscalerQuality::Performance:
				return sl::DLSSMode::eMaxPerformance;
			case Rhi::UpscalerQuality::UltraPerformance:
				return sl::DLSSMode::eUltraPerformance;
			}

			return sl::DLSSMode::eMaxQuality;
		}

		inline sl::Extent ToExtent(Rhi::Extent2D size) { return sl::Extent{ 0, 0, size.Width, size.Height }; }

	} // namespace Detail

	// The process's Streamline: slInit once, slShutdown when the last system and device let go.
	class Runtime
	{

	  public:

		~Runtime() { ShutDown(); }

		void ShutDown()
		{
			if (Shutdown)
			{
				Shutdown();
				Shutdown = nullptr;
			}
		}

		template<typename T>
		bool Get(T*& function, const char* name)
		{
			function = reinterpret_cast<T*>(GetProcAddress(module, name));
			return function != nullptr;
		}

		template<typename T>
		bool GetFeature(sl::Feature feature, T*& function, const char* name)
		{
			void* address = nullptr;
			function = GetFeatureFunction && GetFeatureFunction(feature, name, address) == sl::Result::eOk ? reinterpret_cast<T*>(address) : nullptr;
			return function != nullptr;
		}

		HMODULE module = nullptr;
		std::uint32_t OnDemand = 0; // Rhi::UpscalerFeature bits not loaded now (UpscalerCapabilities::OnDemand).
		PFun_slInit* Init = nullptr;
		PFun_slShutdown* Shutdown = nullptr;
		PFun_slIsFeatureSupported* IsFeatureSupported = nullptr;
		PFun_slSetFeatureLoaded* SetFeatureLoaded = nullptr;
		PFun_slEvaluateFeature* EvaluateFeature = nullptr;
		PFun_slFreeResources* FreeResources = nullptr;
		PFun_slSetTagForFrame* SetTagForFrame = nullptr;
		PFun_slUpgradeInterface* UpgradeInterface = nullptr;
		PFun_slSetConstants* SetConstants = nullptr;
		PFun_slGetFeatureFunction* GetFeatureFunction = nullptr;
		PFun_slGetNewFrameToken* GetNewFrameToken = nullptr;
		PFun_slSetD3DDevice* SetD3DDevice = nullptr; // D3D12 only.
		void* VulkanGetInstanceProcAddr = nullptr;	   // Vulkan only.
		Api RenderApi = Api::D3D12;
		std::mutex Mutex;
		bool Attached = false; // One device per process.

	};

	using namespace Detail;

	class CoreDevice : public Device
	{

	  public:

		explicit CoreDevice(std::shared_ptr<Runtime> runtimeValue) : runtime(std::move(runtimeValue)) {}

		~CoreDevice() override
		{
			Release();
			std::scoped_lock lock(runtime->Mutex);
			runtime->Attached = false;
		}

		void Start(const sl::AdapterInfo& adapter, std::string adapterName)
		{
			auto& r = *runtime;
			std::string missing;
			const auto check = [&](sl::Feature feature, const char* name)
			{
				const auto result = r.IsFeatureSupported(feature, adapter);

				if (result != sl::Result::eOk)
				{
					missing += std::string(missing.empty() ? "" : "; ") + name + ": " + Describe(result);
				}

				return result == sl::Result::eOk;
			};

			const auto checkLoaded = [&](sl::Feature feature, std::uint32_t bit, const char* name)
			{ return (r.OnDemand & bit) == 0u && check(feature, name); };
			const bool dlss = checkLoaded(sl::kFeatureDLSS, Rhi::UpscalerSuperResolution, "DLSS");
			const bool rayReconstruction = checkLoaded(sl::kFeatureDLSS_RR, Rhi::UpscalerRayReconstruction, "ray reconstruction");
			const bool frameGeneration = checkLoaded(sl::kFeatureDLSS_G, Rhi::UpscalerFrameGeneration, "frame generation");
			const bool reflex = check(sl::kFeatureReflex, "Reflex");
			capabilities.Name = "NVIDIA DLSS";
			capabilities.Status = missing;
			capabilities.SuperResolution = dlss && r.GetFeature(sl::kFeatureDLSS, dlssOptimal, "slDLSSGetOptimalSettings") &&
										   r.GetFeature(sl::kFeatureDLSS, dlssSetOptions, "slDLSSSetOptions");
			capabilities.RayReconstruction = capabilities.SuperResolution && rayReconstruction &&
											 r.GetFeature(sl::kFeatureDLSS_RR, denoiseSetOptions, "slDLSSDSetOptions");
			capabilities.LowLatency = reflex && r.GetFeature(sl::kFeatureReflex, reflexSetOptions, "slReflexSetOptions") &&
									  r.GetFeature(sl::kFeatureReflex, reflexSleep, "slReflexSleep") &&
									  r.GetFeature(sl::kFeaturePCL, pclMarker, "slPCLSetMarker");
			// Frame generation needs the latency markers.
			capabilities.FrameGeneration = frameGeneration && capabilities.LowLatency &&
										   r.GetFeature(sl::kFeatureDLSS_G, frameGenerationSetOptions, "slDLSSGSetOptions") &&
										   r.GetFeature(sl::kFeatureDLSS_G, frameGenerationGetState, "slDLSSGGetState");

			if (capabilities.FrameGeneration)
			{
				sl::DLSSGState state{};
				sl::DLSSGOptions options{};

				if (frameGenerationGetState(Viewport, state, &options) == sl::Result::eOk)
				{
					capabilities.MaxGeneratedFrames = std::max(state.numFramesToGenerateMax, 1u);
					capabilities.DynamicFrameGeneration = state.bIsDynamicMFGSupported == sl::Boolean::eTrue;
				}
				else
				{
					capabilities.MaxGeneratedFrames = 1;
				}
			}

			if (frameGeneration)
			{
				// Loaded only while it is on, for the swapchain built then (it renders off-screen
				// and adds a present queue while loaded, even when off).
				r.SetFeatureLoaded(sl::kFeatureDLSS_G, false);
			}

			// The rest load with a new device; offered where the latency runtime runs (the vendor's GPU).
			capabilities.OnDemand = capabilities.LowLatency ? r.OnDemand : 0u;

			std::string summary = "DLSS " + std::string(capabilities.SuperResolution ? "yes" : "no") + ", ray reconstruction " +
								  (capabilities.RayReconstruction ? "yes" : "no") + ", frame generation " +
								  (capabilities.FrameGeneration ? std::to_string(capabilities.MaxGeneratedFrames) + "x" : std::string("no")) +
								  (capabilities.DynamicFrameGeneration ? " (dynamic)" : "") + ", Reflex " +
								  (capabilities.LowLatency ? "yes" : "no") + " on " + adapterName;

			if (!missing.empty())
			{
				summary += " (" + missing + ")";
			}

			Logging::Write(Logging::Level::Info, "[Streamline] " + summary);
		}

		bool Useful() const { return capabilities.SuperResolution || capabilities.FrameGeneration || capabilities.LowLatency; }

		Rhi::UpscalerCapabilities GetCapabilities() const override { return capabilities; }

		std::optional<Rhi::UpscalerRenderSize> GetRenderSize(Rhi::UpscalerQuality quality, Rhi::Extent2D output) override
		{
			if (!capabilities.SuperResolution || output.Width == 0 || output.Height == 0)
			{
				return std::nullopt;
			}

			sl::DLSSOptions options{};
			options.mode = ToDlssMode(quality);
			options.outputWidth = output.Width;
			options.outputHeight = output.Height;
			sl::DLSSOptimalSettings settings{};

			if (dlssOptimal(options, settings) != sl::Result::eOk || settings.optimalRenderWidth == 0 || settings.optimalRenderHeight == 0)
			{
				return std::nullopt;
			}

			Rhi::UpscalerRenderSize size;
			size.Optimal = { settings.optimalRenderWidth, settings.optimalRenderHeight };
			size.Min = { std::max(settings.renderWidthMin, 1u), std::max(settings.renderHeightMin, 1u) };
			size.Max = { std::max(settings.renderWidthMax, size.Optimal.Width), std::max(settings.renderHeightMax, size.Optimal.Height) };
			return size;
		}

		void BeginFrame() override
		{
			sl::FrameToken* next = nullptr;

			{
				std::scoped_lock lock(mutex);
				++frameIndex;

				if (runtime->GetNewFrameToken(next, &frameIndex) != sl::Result::eOk || !next)
				{
					token = nullptr;
					return;
				}

				token = next;

				if (!capabilities.LowLatency)
				{
					return;
				}

				// Applies the options before the first sleep (Reflex wants them set once at least).
				ApplyLatency();

				if (!Tracking())
				{
					return;
				}
			}

			// Outside the lock: the sleep waits for the GPU and for presents, which take it.
			reflexSleep(*next);
			pclMarker(sl::PCLMarker::eSimulationStart, *next);
		}

		void Mark(Rhi::LatencyMarker marker) override
		{
			std::scoped_lock lock(mutex);

			if (!token)
			{
				return;
			}

			if (marker == Rhi::LatencyMarker::RenderSubmitEnd)
			{
				// The frame the next present shows (presents run in submission order).
				presents.push_back(token);

				while (presents.size() > 3)
				{
					presents.pop_front();
				}
			}

			if (!Tracking())
			{
				return;
			}

			switch (marker)
			{
			case Rhi::LatencyMarker::SimulationStart:
				pclMarker(sl::PCLMarker::eSimulationStart, *token);
				break;
			case Rhi::LatencyMarker::SimulationEnd:
				pclMarker(sl::PCLMarker::eSimulationEnd, *token);
				break;
			case Rhi::LatencyMarker::RenderSubmitStart:
				pclMarker(sl::PCLMarker::eRenderSubmitStart, *token);
				break;
			case Rhi::LatencyMarker::RenderSubmitEnd:
				pclMarker(sl::PCLMarker::eRenderSubmitEnd, *token);
				break;
			case Rhi::LatencyMarker::InputSample:
				pclMarker(sl::PCLMarker::ePCLatencyPing, *token);
				break;
			}
		}

		void SetLatency(Rhi::LatencyMode mode, std::uint32_t frameLimitMicroseconds) override
		{
			std::scoped_lock lock(mutex);
			const auto wanted = mode == Rhi::LatencyMode::Boost ? sl::ReflexMode::eLowLatencyWithBoost
							  : mode == Rhi::LatencyMode::On	? sl::ReflexMode::eLowLatency
																: sl::ReflexMode::eOff;

			if (wanted != latencyMode || frameLimitMicroseconds != frameLimit)
			{
				latencyMode = wanted;
				frameLimit = frameLimitMicroseconds;
				latencyDirty = true;
			}
		}

		bool SetFrameGeneration(const Rhi::FrameGenerationDesc& desc) override
		{
			std::scoped_lock lock(mutex);
			const bool on = capabilities.FrameGeneration && desc.Mode != Rhi::FrameGenerationMode::Off;
			sl::DLSSGOptions options{};

			if (on && !desc.Paused)
			{
				options.mode = desc.Mode == Rhi::FrameGenerationMode::Dynamic && capabilities.DynamicFrameGeneration ? sl::DLSSGMode::eDynamic
																													  : sl::DLSSGMode::eOn;
				options.numFramesToGenerate = std::clamp(desc.GeneratedFrames, 1u, std::max(capabilities.MaxGeneratedFrames, 1u));
				options.dynamicTargetFrameRate = std::max(desc.TargetFps, 0.0f);
			}

			// Paused keeps its memory, so leaving a menu does not stutter.
			options.flags = sl::DLSSGFlags::eRetainResourcesWhenOff;
			options.enableUserInterfaceRecomposition = uiTagged ? sl::Boolean::eTrue : sl::Boolean::eFalse;

			if (options.mode != wantedOptions.mode || options.numFramesToGenerate != wantedOptions.numFramesToGenerate ||
				options.dynamicTargetFrameRate != wantedOptions.dynamicTargetFrameRate ||
				options.enableUserInterfaceRecomposition != wantedOptions.enableUserInterfaceRecomposition)
			{
				wantedOptions = options;
				optionsDirty = true;
			}

			const bool changed = on != frameGenerationWanted;
			frameGenerationWanted = on;
			return changed;
		}

		Rhi::FrameGenerationStatus GetFrameGenerationStatus() override
		{
			std::scoped_lock lock(mutex);
			return frameGenerationStatus;
		}

		// On the presenting thread after each present (the state is synchronized with presents).
		void ReadFrameGenerationState()
		{
			Rhi::FrameGenerationStatus status;

			if (!frameGenerationLoaded || !frameGenerationGetState)
			{
				frameGenerationStatus = status;
				return;
			}

			sl::DLSSGState state{};

			if (frameGenerationGetState(Viewport, state, nullptr) != sl::Result::eOk)
			{
				frameGenerationStatus = status;
				return;
			}

			status.PresentedPerFrame = std::max(state.numFramesActuallyPresented, 1u);
			status.Active = wantedOptions.mode != sl::DLSSGMode::eOff && status.PresentedPerFrame > 1;
			const auto flags = static_cast<std::uint32_t>(state.status);

			if (Logging::GetDebugLevel() >= 2)
			{
				const std::string summary = "frame generation mode " + std::to_string(static_cast<int>(wantedOptions.mode)) + " (" +
											std::to_string(wantedOptions.numFramesToGenerate) + " frames), presented " +
											std::to_string(state.numFramesActuallyPresented) + ", status " + std::to_string(flags) +
											", options " + (optionsDirty ? "pending" : "set");

				if (summary != loggedState)
				{
					loggedState = summary;
					Logging::Write(Logging::Level::Debug, "[Streamline] " + summary);
				}
			}

			if (flags & static_cast<std::uint32_t>(sl::DLSSGStatus::eFailResolutionTooLow))
			{
				status.Error = "the resolution is too low";
			}
			else if (flags & static_cast<std::uint32_t>(sl::DLSSGStatus::eFailReflexNotDetectedAtRuntime))
			{
				status.Error = "Reflex markers are missing";
			}
			else if (flags & static_cast<std::uint32_t>(sl::DLSSGStatus::eFailHDRFormatNotSupported))
			{
				status.Error = "the HDR format is not supported";
			}
			else if (flags & static_cast<std::uint32_t>(sl::DLSSGStatus::eFailCommonConstantsInvalid))
			{
				status.Error = "the camera constants are invalid";
			}
			else if (flags != 0)
			{
				status.Error = "unavailable (" + std::to_string(flags) + ")";
			}

			frameGenerationStatus = status;
		}

		void SetConstants(const Rhi::UpscalerFrameConstants& c) override
		{
			std::scoped_lock lock(mutex);

			if (!token)
			{
				return;
			}

			sl::Constants constants{};
			constants.cameraViewToClip = ToMatrix(c.ViewToClip);
			constants.clipToCameraView = ToMatrix(c.ClipToView);
			constants.clipToLensClip = ToMatrix({ 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1 });
			constants.clipToPrevClip = ToMatrix(c.ClipToPreviousClip);
			constants.prevClipToClip = ToMatrix(c.PreviousClipToClip);
			constants.jitterOffset = { c.JitterPixels[0], c.JitterPixels[1] };
			constants.mvecScale = { c.MotionScale[0], c.MotionScale[1] };
			constants.cameraPinholeOffset = { 0.0f, 0.0f };
			constants.cameraPos = { c.CameraPosition[0], c.CameraPosition[1], c.CameraPosition[2] };
			constants.cameraUp = { c.CameraUp[0], c.CameraUp[1], c.CameraUp[2] };
			constants.cameraRight = { c.CameraRight[0], c.CameraRight[1], c.CameraRight[2] };
			constants.cameraFwd = { c.CameraForward[0], c.CameraForward[1], c.CameraForward[2] };
			constants.cameraNear = c.Near;
			constants.cameraFar = c.Far;
			constants.cameraFOV = c.VerticalFov;
			constants.cameraAspectRatio = c.Aspect;
			constants.depthInverted = c.DepthInverted ? sl::Boolean::eTrue : sl::Boolean::eFalse;
			constants.cameraMotionIncluded = sl::Boolean::eTrue;
			constants.motionVectors3D = sl::Boolean::eFalse;
			constants.reset = c.Reset ? sl::Boolean::eTrue : sl::Boolean::eFalse;
			constants.orthographicProjection = sl::Boolean::eFalse;
			constants.motionVectorsDilated = sl::Boolean::eFalse;
			constants.motionVectorsJittered = sl::Boolean::eFalse;
			runtime->SetConstants(constants, *token, Viewport);
			constantsSet = true;
		}

		void Evaluate(Rhi::CommandList& commands, const Rhi::UpscaleDispatch& d) override
		{
			std::scoped_lock lock(mutex);

			if (!capabilities.SuperResolution || !token || !constantsSet || !d.Color || !d.Depth || !d.Motion || !d.Output)
			{
				throw std::logic_error("Streamline: Evaluate needs DLSS, the frame's constants and every input");
			}

			if (d.Guides && capabilities.RayReconstruction)
			{
				EvaluateDenoised(commands, d);
				return;
			}

			const auto mode = ToDlssMode(d.Quality);

			if (mode != dlssMode || d.OutputSize.Width != dlssOutput.Width || d.OutputSize.Height != dlssOutput.Height || d.Hdr != dlssHdr)
			{
				sl::DLSSOptions options{};
				options.mode = mode;
				options.outputWidth = d.OutputSize.Width;
				options.outputHeight = d.OutputSize.Height;
				// The default presets follow NVIDIA's newest recommendation per mode (the
				// transformer models), as the shipped plugins define it.
				options.colorBuffersHDR = d.Hdr ? sl::Boolean::eTrue : sl::Boolean::eFalse;
				options.useAutoExposure = d.Exposure ? sl::Boolean::eFalse : sl::Boolean::eTrue;
				dlssSetOptions(Viewport, options);
				dlssMode = mode;
				dlssOutput = d.OutputSize;
				dlssHdr = d.Hdr;
			}

			auto color = ToResource(*d.Color, Rhi::ResourceState::ShaderRead);
			auto depth = ToResource(*d.Depth, Rhi::ResourceState::ShaderRead);
			auto motion = ToResource(*d.Motion, Rhi::ResourceState::ShaderRead);
			auto output = ToResource(*d.Output, Rhi::ResourceState::ShaderWrite);
			const auto renderExtent = ToExtent(d.RenderSize);
			const auto outputExtent = ToExtent(d.OutputSize);
			sl::ResourceTag tags[5] = {
				sl::ResourceTag(&color, sl::kBufferTypeScalingInputColor, sl::ResourceLifecycle::eValidUntilEvaluate, &renderExtent),
				sl::ResourceTag(&depth, sl::kBufferTypeDepth, sl::ResourceLifecycle::eValidUntilEvaluate, &renderExtent),
				sl::ResourceTag(&motion, sl::kBufferTypeMotionVectors, sl::ResourceLifecycle::eValidUntilEvaluate, &renderExtent),
				sl::ResourceTag(&output, sl::kBufferTypeScalingOutputColor, sl::ResourceLifecycle::eValidUntilEvaluate, &outputExtent),
				sl::ResourceTag(nullptr, sl::kBufferTypeExposure, sl::ResourceLifecycle::eValidUntilEvaluate),
			};
			std::uint32_t count = 4;
			sl::Resource exposure;

			if (d.Exposure)
			{
				exposure = ToResource(*d.Exposure, Rhi::ResourceState::ShaderRead);
				const sl::Extent one{ 0, 0, 1, 1 };
				tags[4] = sl::ResourceTag(&exposure, sl::kBufferTypeExposure, sl::ResourceLifecycle::eValidUntilEvaluate, &one);
				count = 5;
			}

			auto* native = NativeList(commands);
			runtime->SetTagForFrame(*token, Viewport, tags, count, native);
			const sl::BaseStructure* inputs[] = { &Viewport };
			const auto result = runtime->EvaluateFeature(sl::kFeatureDLSS, *token, inputs, 1, native);
			RestoreList(commands);

			if (result != sl::Result::eOk && !reportedEvaluate)
			{
				reportedEvaluate = true;
				Logging::Write(Logging::Level::Warning, "[Streamline] DLSS evaluation failed: " + Describe(result));
			}
		}

		// Ray reconstruction: the noisy frame, its guides and the camera to the denoised output.
		void EvaluateDenoised(Rhi::CommandList& commands, const Rhi::UpscaleDispatch& d)
		{
			const auto& g = *d.Guides;

			if (!g.DiffuseAlbedo || !g.SpecularAlbedo || !g.NormalRoughness)
			{
				throw std::logic_error("Streamline: ray reconstruction needs every guide");
			}

			const auto mode = ToDlssMode(d.Quality);
			sl::DLSSDOptions options{};
			options.mode = mode;
			options.outputWidth = d.OutputSize.Width;
			options.outputHeight = d.OutputSize.Height;
			options.colorBuffersHDR = d.Hdr ? sl::Boolean::eTrue : sl::Boolean::eFalse;
			options.normalRoughnessMode = sl::DLSSDNormalRoughnessMode::ePacked;
			options.worldToCameraView = ToMatrix(g.WorldToView);
			options.cameraViewToWorld = ToMatrix(g.ViewToWorld);
			// The latest transformer model in every mode (the default may pick an older one).
			options.dlaaPreset = options.qualityPreset = options.balancedPreset = options.performancePreset =
				options.ultraPerformancePreset = options.ultraQualityPreset = sl::DLSSDPreset::ePresetF;
			// Set every frame: the camera matrices are part of the options.
			denoiseSetOptions(Viewport, options);
			denoiseMode = mode;

			auto color = ToResource(*d.Color, Rhi::ResourceState::ShaderRead);
			auto depth = ToResource(*d.Depth, Rhi::ResourceState::ShaderRead);
			auto motion = ToResource(*d.Motion, Rhi::ResourceState::ShaderRead);
			auto output = ToResource(*d.Output, Rhi::ResourceState::ShaderWrite);
			auto diffuse = ToResource(*g.DiffuseAlbedo, Rhi::ResourceState::ShaderRead);
			auto specular = ToResource(*g.SpecularAlbedo, Rhi::ResourceState::ShaderRead);
			auto normals = ToResource(*g.NormalRoughness, Rhi::ResourceState::ShaderRead);
			auto hitDistance = g.SpecularHitDistance ? ToResource(*g.SpecularHitDistance, Rhi::ResourceState::ShaderRead) : normals;
			const auto renderExtent = ToExtent(d.RenderSize);
			const auto outputExtent = ToExtent(d.OutputSize);
			constexpr auto valid = sl::ResourceLifecycle::eValidUntilEvaluate;
			auto before = g.ColorBeforeTransparency ? ToResource(*g.ColorBeforeTransparency, Rhi::ResourceState::ShaderRead) : color;
			sl::ResourceTag tags[9] = {
				sl::ResourceTag(&color, sl::kBufferTypeScalingInputColor, valid, &renderExtent),
				sl::ResourceTag(&depth, sl::kBufferTypeDepth, valid, &renderExtent),
				sl::ResourceTag(&motion, sl::kBufferTypeMotionVectors, valid, &renderExtent),
				sl::ResourceTag(&output, sl::kBufferTypeScalingOutputColor, valid, &outputExtent),
				sl::ResourceTag(&diffuse, sl::kBufferTypeAlbedo, valid, &renderExtent),
				sl::ResourceTag(&specular, sl::kBufferTypeSpecularAlbedo, valid, &renderExtent),
				sl::ResourceTag(&normals, sl::kBufferTypeNormalRoughness, valid, &renderExtent),
				sl::ResourceTag(&before, sl::kBufferTypeColorBeforeTransparency, valid, &renderExtent),
				sl::ResourceTag(&hitDistance, sl::kBufferTypeSpecularHitDistance, valid, &renderExtent),
			};
			auto* native = NativeList(commands);
			runtime->SetTagForFrame(*token, Viewport, tags, g.SpecularHitDistance ? 9u : 8u, native);
			const sl::BaseStructure* inputs[] = { &Viewport };
			const auto result = runtime->EvaluateFeature(sl::kFeatureDLSS_RR, *token, inputs, 1, native);
			RestoreList(commands);

			if (result != sl::Result::eOk && !reportedDenoise)
			{
				reportedDenoise = true;
				Logging::Write(Logging::Level::Warning, "[Streamline] Ray reconstruction failed: " + Describe(result));
			}
		}

		void TagFrameGeneration(Rhi::CommandList& commands, const Rhi::FrameGenerationInputs& in) override
		{
			std::scoped_lock lock(mutex);

			if (!frameGenerationLoaded || !token || !in.Depth || !in.Motion || !in.Hudless)
			{
				return;
			}

			auto depth = ToResource(*in.Depth, Rhi::ResourceState::ShaderRead);
			auto motion = ToResource(*in.Motion, Rhi::ResourceState::ShaderRead);
			auto hudless = ToResource(*in.Hudless, Rhi::ResourceState::ShaderRead);
			sl::Resource ui;
			const auto renderExtent = ToExtent(in.RenderSize);
			const auto outputExtent = ToExtent(in.OutputSize);
			// Copied now: the graph reuses these targets before the frame is presented.
			sl::ResourceTag tags[4] = {
				sl::ResourceTag(&depth, sl::kBufferTypeDepth, sl::ResourceLifecycle::eOnlyValidNow, &renderExtent),
				sl::ResourceTag(&motion, sl::kBufferTypeMotionVectors, sl::ResourceLifecycle::eOnlyValidNow, &renderExtent),
				sl::ResourceTag(&hudless, sl::kBufferTypeHUDLessColor, sl::ResourceLifecycle::eOnlyValidNow, &outputExtent),
				sl::ResourceTag(nullptr, sl::kBufferTypeUIColorAndAlpha, sl::ResourceLifecycle::eOnlyValidNow),
			};

			if (in.Ui)
			{
				ui = ToResource(*in.Ui, Rhi::ResourceState::ShaderRead);
				tags[3] = sl::ResourceTag(&ui, sl::kBufferTypeUIColorAndAlpha, sl::ResourceLifecycle::eOnlyValidNow, &outputExtent);
			}

			if (uiTagged != (in.Ui != nullptr))
			{
				uiTagged = in.Ui != nullptr;
				wantedOptions.enableUserInterfaceRecomposition = uiTagged ? sl::Boolean::eTrue : sl::Boolean::eFalse;
				optionsDirty = true;
			}

			runtime->SetTagForFrame(*token, Viewport, tags, 4, NativeList(commands));
			RestoreList(commands);
		}

		void Release() override
		{
			std::scoped_lock lock(mutex);

			if (capabilities.SuperResolution)
			{
				runtime->FreeResources(sl::kFeatureDLSS, Viewport);
				dlssMode = sl::DLSSMode::eOff;
			}

			if (denoiseMode != sl::DLSSMode::eOff)
			{
				runtime->FreeResources(sl::kFeatureDLSS_RR, Viewport);
				denoiseMode = sl::DLSSMode::eOff;
			}

			if (frameGenerationLoaded)
			{
				runtime->FreeResources(sl::kFeatureDLSS_G, Viewport);
			}
		}

		bool FrameGenerationWanted() const override
		{
			std::scoped_lock lock(mutex);
			return frameGenerationWanted;
		}

		void LoadFrameGeneration(bool loaded) override
		{
			std::scoped_lock lock(mutex);

			if (!capabilities.FrameGeneration || loaded == frameGenerationLoaded)
			{
				return;
			}

			runtime->SetFeatureLoaded(sl::kFeatureDLSS_G, loaded);
			frameGenerationLoaded = loaded;
			optionsDirty = loaded;
			Logging::Write(Logging::Level::Info, std::string("[Streamline] Frame generation ") + (loaded ? "loaded" : "unloaded"));
		}

		void PresentStart() override
		{
			std::scoped_lock lock(mutex);

			if (!presents.empty())
			{
				presenting = presents.front();
				presents.pop_front();
			}

			// Options take effect at the next present; set here, on the presenting thread.
			if (frameGenerationLoaded && optionsDirty && frameGenerationSetOptions)
			{
				frameGenerationSetOptions(Viewport, wantedOptions);
				optionsDirty = false;
			}

			if (Tracking() && presenting)
			{
				pclMarker(sl::PCLMarker::ePresentStart, *presenting);
			}
		}

		void PresentEnd() override
		{
			std::scoped_lock lock(mutex);

			if (Tracking() && presenting)
			{
				pclMarker(sl::PCLMarker::ePresentEnd, *presenting);
			}

			ReadFrameGenerationState();
		}

	  protected:

		// The backend's part: a texture as Streamline describes it (in the given state), the
		// native command list, and putting back the list state Streamline's work changed.
		virtual sl::Resource ToResource(Rhi::Texture& texture, Rhi::ResourceState state) = 0;

		virtual sl::CommandBuffer* NativeList(Rhi::CommandList& commands) = 0;

		virtual void RestoreList(Rhi::CommandList& commands) = 0;

	  private:

		// Markers and the sleep only while Reflex or frame generation uses them.
		bool Tracking() const
		{
			return capabilities.LowLatency && (latencyMode != sl::ReflexMode::eOff || frameGenerationLoaded);
		}

		void ApplyLatency()
		{
			if (latencyDirty || !latencySet)
			{
				sl::ReflexOptions options{};
				options.mode = latencyMode;
				options.frameLimitUs = frameLimit;
				reflexSetOptions(options);
				latencyDirty = false;
				latencySet = true;
			}
		}

		std::shared_ptr<Runtime> runtime;
		Rhi::UpscalerCapabilities capabilities;
		mutable std::mutex mutex;

		PFun_slDLSSGetOptimalSettings* dlssOptimal = nullptr;
		PFun_slDLSSSetOptions* dlssSetOptions = nullptr;
		PFun_slDLSSDSetOptions* denoiseSetOptions = nullptr;
		PFun_slDLSSGSetOptions* frameGenerationSetOptions = nullptr;
		PFun_slDLSSGGetState* frameGenerationGetState = nullptr;
		PFun_slReflexSetOptions* reflexSetOptions = nullptr;
		PFun_slReflexSleep* reflexSleep = nullptr;
		PFun_slPCLSetMarker* pclMarker = nullptr;

		std::uint32_t frameIndex = 0;
		sl::FrameToken* token = nullptr;
		sl::FrameToken* presenting = nullptr;
		std::deque<sl::FrameToken*> presents;
		bool constantsSet = false;
		bool reportedEvaluate = false;
		bool reportedDenoise = false;
		sl::DLSSMode denoiseMode = sl::DLSSMode::eOff;

		sl::DLSSMode dlssMode = sl::DLSSMode::eOff;
		Rhi::Extent2D dlssOutput{};
		bool dlssHdr = true;

		sl::ReflexMode latencyMode = sl::ReflexMode::eOff;
		std::uint32_t frameLimit = 0;
		bool latencyDirty = false;
		bool latencySet = false;

		sl::DLSSGOptions wantedOptions{};
		bool optionsDirty = false;
		bool frameGenerationWanted = false;
		bool frameGenerationLoaded = false;
		bool uiTagged = false;
		std::string loggedState;
		Rhi::FrameGenerationStatus frameGenerationStatus;

	};

} // namespace Swim::RhiStreamline

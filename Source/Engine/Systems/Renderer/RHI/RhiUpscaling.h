#pragma once
#include "Engine/Systems/Renderer/RHI/RhiContracts.h"

#include <array>
#include <cstdint>
#include <optional>
#include <string>

namespace Swim::Rhi
{

	// Temporal upscaling, frame generation and latency reduction from a vendor runtime the backend
	// loads (Device::GetUpscaler). The renderer renders at GetRenderSize's size with jitter,
	// Evaluate writes the output-size image in place of its own temporal resolve, and frame
	// generation inserts frames at present from the tagged inputs.

	// Render size per output size, as a share of each side: Native (anti-aliasing only) 1,
	// Quality ~0.67, Balanced ~0.58, Performance 0.5, UltraPerformance ~0.33.
	enum class UpscalerQuality : std::uint8_t
	{
		Native,
		Quality,
		Balanced,
		Performance,
		UltraPerformance,
	};

	enum class FrameGenerationMode : std::uint8_t
	{
		Off,
		Fixed,	 // FrameGenerationDesc::GeneratedFrames frames after every rendered one.
		Dynamic, // As many as reach TargetFps (0: the display's refresh rate), where supported.
	};

	enum class LatencyMode : std::uint8_t
	{
		Off,
		On,	   // The CPU waits before each frame so the GPU queue stays short.
		Boost, // On, and the GPU clocks stay up when it is waited for.
	};

	// Points of a frame the latency runtime times. Every frame marks all but InputSample, in order.
	enum class LatencyMarker : std::uint8_t
	{
		SimulationStart,
		SimulationEnd,
		RenderSubmitStart,
		RenderSubmitEnd,
		InputSample,
	};

	struct UpscalerCapabilities
	{
		bool SuperResolution = false;
		bool FrameGeneration = false;
		std::uint32_t MaxGeneratedFrames = 0; // 1 doubles the frame rate.
		bool DynamicFrameGeneration = false;
		bool LowLatency = false;
		std::string Name;	// The runtime, for settings and logs.
		std::string Status; // Why a feature is missing (old driver, unsupported GPU), else empty.
	};

	struct UpscalerRenderSize
	{
		Extent2D Optimal;
		Extent2D Min; // The range it accepts when the render size changes frame to frame.
		Extent2D Max;
	};

	// Per frame, before Evaluate and before the frame is presented. Matrices are row-major
	// (row vectors times matrix, as RenderView) and without jitter.
	struct UpscalerFrameConstants
	{
		std::array<float, 16> ViewToClip{};
		std::array<float, 16> ClipToView{};
		std::array<float, 16> ClipToPreviousClip{};
		std::array<float, 16> PreviousClipToClip{};
		std::array<float, 2> JitterPixels{}; // Render pixels, the offset the frame was rendered with.
		// Multiplies the motion texture's values into "previous minus current position" in units
		// of the render size (a full screen is 1).
		std::array<float, 2> MotionScale{ 1.0f, 1.0f };
		std::array<float, 3> CameraPosition{};
		std::array<float, 3> CameraUp{};
		std::array<float, 3> CameraRight{};
		std::array<float, 3> CameraForward{};
		float Near = 0.1f;
		float Far = 1000.0f;
		float VerticalFov = 1.0f; // Radians.
		float Aspect = 1.0f;
		bool DepthInverted = true; // Reverse-Z.
		bool Reset = false;		   // No relation to the last frame (cut, teleport, size change).
	};

	// The textures in the states the pass declared for them; the backend restores them.
	struct UpscaleDispatch
	{
		Texture* Color = nullptr;	 // Jittered, render size: ShaderRead.
		Texture* Depth = nullptr;	 // Render size: ShaderRead.
		Texture* Motion = nullptr;	 // Render size: ShaderRead.
		Texture* Output = nullptr;	 // Output size: ShaderWrite.
		Texture* Exposure = nullptr; // Optional 1x1 R32Float pre-exposure: ShaderRead; else automatic.
		Extent2D RenderSize;
		Extent2D OutputSize;
		UpscalerQuality Quality = UpscalerQuality::Quality;
		bool Hdr = true; // Color is linear HDR.
	};

	// Tagged once per frame for frame generation, all output size but Depth and Motion; copied
	// at the tag, so they may be reused afterwards. States as declared by the pass (ShaderRead).
	struct FrameGenerationInputs
	{
		Texture* Depth = nullptr;
		Texture* Motion = nullptr;
		Texture* Hudless = nullptr; // The finished frame without the UI, in the presented encoding.
		Texture* Ui = nullptr;		// Optional: UI color premultiplied by its alpha, alpha 0 where none.
		Extent2D RenderSize;
		Extent2D OutputSize;
	};

	struct FrameGenerationDesc
	{
		FrameGenerationMode Mode = FrameGenerationMode::Off;
		std::uint32_t GeneratedFrames = 1;
		float TargetFps = 0.0f;
		// Off for frames that are not worth inserting frames into (menus over the screen,
		// loading): FG pauses without releasing its resources.
		bool Paused = false;
	};

	struct FrameGenerationStatus
	{
		bool Active = false;
		std::uint32_t PresentedPerFrame = 1; // Frames shown per rendered frame (generated + 1).
		std::string Error;					 // The runtime's reason for staying off, else empty.
	};

	class Upscaler
	{

	  public:

		virtual ~Upscaler() = default;

		virtual UpscalerCapabilities GetCapabilities() const = 0;

		// Empty when the quality cannot upscale to this output size.
		virtual std::optional<UpscalerRenderSize> GetRenderSize(UpscalerQuality quality, Extent2D output) = 0;

		// First of every frame, before its simulation: starts its timing and, with latency
		// reduction on, waits for the moment the frame should begin.
		virtual void BeginFrame() = 0;

		virtual void Mark(LatencyMarker marker) = 0;

		virtual void SetLatency(LatencyMode mode, std::uint32_t frameLimitMicroseconds) = 0;

		// Takes effect at the next present. True when frame generation turned on or off: the
		// swapchain is rebuilt at its next Resize (frame generation owns the presentation).
		virtual bool SetFrameGeneration(const FrameGenerationDesc& desc) = 0;

		virtual FrameGenerationStatus GetFrameGenerationStatus() = 0;

		virtual void SetConstants(const UpscalerFrameConstants& constants) = 0;

		virtual void Evaluate(CommandList& commands, const UpscaleDispatch& dispatch) = 0;

		virtual void TagFrameGeneration(CommandList& commands, const FrameGenerationInputs& inputs) = 0;

		// Frees what the features hold (after the user turns them off for good). GPU idle first.
		virtual void Release() = 0;

	};

} // namespace Swim::Rhi

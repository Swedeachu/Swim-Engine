#pragma once

#include "Engine/Systems/Renderer/GpuScene/RenderObjectFlags.h"
#include "Engine/Systems/Renderer/PostProcess/PostProcessor.h"
#include "Engine/Systems/Renderer/Resources/BindlessResourceTable.h"
#include "Engine/Systems/Renderer/Runtime/LiveViewHandle.h"

#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace Engine
{

	struct RenderServices;

	// One live view: the scene seen by a camera of its own, drawn into a texture that stays.
	struct LiveViewDesc
	{
		std::string Name = "Live view";
		std::uint32_t Width = 1024; // Of the picture; clamped to 16 .. 2048.
		std::uint32_t Height = 576;
		// The scene is drawn this many times larger each way and averaged down: the picture's
		// anti-aliasing (1 .. 3).
		std::uint32_t Supersample = 2;
		// A new picture every Interval frames at most. One view is drawn a frame, so several
		// views share the frames in turn, the longest waiting first.
		std::uint32_t Interval = 2;
		bool Enabled = true;	 // Off: it keeps its last picture and costs nothing.
		bool Shadows = true;	 // Shadow maps of its own (the main view's are fitted to its camera).
		bool Transparent = true; // Blended surfaces.
		std::uint32_t ShadowResolution = 1024; // Of a sun cascade: 512, 1024 or 2048.
		float ExposureCompensation = 0.0f;	   // EV on top of the frame's own (each view adapts by itself).
		// Objects in these view groups are left out (RenderObjectFlags::ViewGroup...).
		Swim::Render::RenderObjectFlags HiddenViewGroups = Swim::Render::RenderObjectFlags::None;
	};

	struct LiveViewCamera
	{
		std::array<float, 3> Position{ 0, 0, 0 };
		std::array<float, 3> Direction{ 0, 0, -1 }; // Any length.
		std::array<float, 3> Up{ 0, 1, 0 };
		float VerticalFov = 0.8f; // Radians.
		float Near = 0.1f;
		float Far = 400.0f; // Nothing beyond it is drawn.

		void LookAt(const std::array<float, 3>& target)
		{
			Direction = { target[0] - Position[0], target[1] - Position[1], target[2] - Position[2] };
		}
	};

	// What UiImage needs (picture in picture). Texels are linear.
	struct LiveViewImage
	{
		std::uint32_t Texture = 0;
		std::uint32_t Sampler = 0;
		std::uint32_t Width = 0;
		std::uint32_t Height = 0;
		bool Ready = false; // False until the first picture is there (Texture is the white fallback).
	};

	struct LiveViewInfo
	{
		LiveViewHandle Handle;
		std::string Name;
		std::uint32_t Width = 0;
		std::uint32_t Height = 0;
		std::uint32_t Interval = 0;
		std::uint64_t Pictures = 0; // Drawn so far.
		bool Enabled = false;
		bool Ready = false;
	};

	// Live views (docs/LiveViews.md): scene cameras whose pictures materials and the UI show.
	//
	//   auto* views = Engine::GetLiveViews(scene.GetRenderServices()); // Null without a renderer.
	//   const auto view = views->Create({ .Name = "Board" });
	//   views->SetCamera(view, camera);       // Every frame it moves.
	//   material.EmissiveView = view;          // MaterialDesc: Unlit, Emissive = brightness.
	//   views->Destroy(view);                  // When the scene exits.
	//
	// Owner thread. Every call is valid while a pipelined frame renders: the renderer takes
	// what it needs at the next extraction. A picture is drawn at the end of a frame, after
	// everything that shows it, so a screen inside its own view shows the picture before.
	// With no view nothing is allocated, recorded or checked beyond one empty list.
	class LiveViews
	{

	  public:

		static constexpr std::uint32_t MaxSize = 2048;

		LiveViews(Swim::Rhi::Device& device, Swim::Render::BindlessResourceTable& bindless, Swim::Render::PostProcessorDesc post);

		~LiveViews();

		LiveViews(const LiveViews&) = delete;

		LiveViews& operator=(const LiveViews&) = delete;

		LiveViewHandle Create(const LiveViewDesc& desc);

		// The picture stays up until nothing shows it any more. False for a stale handle.
		bool Destroy(LiveViewHandle view);

		bool IsValid(LiveViewHandle view) const { return Find(view) != nullptr; }

		// Nothing is drawn before the first call. cut: the shot changed, so the exposure
		// starts over instead of adapting, and the view is drawn as soon as its turn allows.
		void SetCamera(LiveViewHandle view, const LiveViewCamera& camera, bool cut = false);

		void SetEnabled(LiveViewHandle view, bool enabled);

		void SetInterval(LiveViewHandle view, std::uint32_t frames);

		// The old picture stays up until the first one in the new size is there.
		void Resize(LiveViewHandle view, std::uint32_t width, std::uint32_t height);

		LiveViewImage GetImage(LiveViewHandle view) const;

		std::vector<LiveViewInfo> List() const;

		// --- For the renderer ---------------------------------------------------------

		struct Target
		{
			std::unique_ptr<Swim::Rhi::Texture> Texture;
			std::unique_ptr<Swim::Rhi::TextureView> View;
			Swim::Render::BindlessTextureHandle Handle;
			std::uint32_t Width = 0;
			std::uint32_t Height = 0;
			std::uint32_t Mips = 1;
			bool Written = false; // Its contents are a committed picture.
		};

		// The view this frame draws. Owned copies: the owner may change the view meanwhile.
		struct Job
		{
			LiveViewHandle View;
			LiveViewDesc Desc;
			LiveViewCamera Camera;
			Target* Output = nullptr;
			Swim::Render::PostProcessor* Post = nullptr;
			double* LastTime = nullptr; // The renderer's clock at the view's last picture.
			bool Cut = false;
			bool ShadowsOn = false;
			bool Committed = false; // Set once the frame that drew it was submitted.
		};

		// No frame rendering: takes the last job's result, makes and retires GPU objects, and
		// picks this frame's view. shadows: the settings' own switch (path tracing turns the
		// frame's off).
		void Extract(const Swim::Rhi::TimelinePoint& lastCompletion, bool shadows);

		Job* GetJob() { return job ? &*job : nullptr; }

		// Every picture something may show this frame.
		const std::vector<Target*>& GetShown() const { return shown; }

		// The bindless index and sampler of the view's picture; 0 until there is one.
		struct Shown
		{
			std::uint32_t Texture = 0;
			std::uint32_t Sampler = 0;
		};

		Shown Resolve(LiveViewHandle view) const;

		// Changes whenever a Resolve answer may have.
		std::uint64_t GetGeneration() const { return generation; }

	  private:

		struct View;
		struct Retired;

		View* Find(LiveViewHandle view) const;

		std::unique_ptr<Target> MakeTarget(const View& view);

		void Retire(std::unique_ptr<Target> target);

		void CollectRetired(const Swim::Rhi::TimelinePoint& lastCompletion);

		Swim::Rhi::Device& device;
		Swim::Render::BindlessResourceTable& bindless;
		Swim::Render::PostProcessorDesc postDesc;
		std::vector<std::unique_ptr<View>> views; // By LiveViewHandle::Index; null where free.
		std::vector<std::unique_ptr<Retired>> retired;
		std::vector<Target*> shown;
		std::optional<Job> job;
		std::unique_ptr<Swim::Rhi::Sampler> sampler;
		Swim::Render::BindlessSamplerHandle samplerHandle;
		std::uint64_t generation = 0;
		std::uint64_t frame = 0; // Extractions.

	};

	// The renderer's live views; null without a renderer (headless tests).
	LiveViews* GetLiveViews(const RenderServices* services);

} // namespace Engine

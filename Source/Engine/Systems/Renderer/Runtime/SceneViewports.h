#pragma once

#include "Engine/Assets/AssetHandle.h"
#include "Engine/Assets/MeshAsset.h"
#include "Engine/Assets/TextureAsset.h"
#include "Engine/Systems/Renderer/RenderGraph/RenderGraph.h"
#include "Engine/Systems/Renderer/Resources/BindlessResourceTable.h"
#include "Engine/Systems/Renderer/Runtime/SceneOverlay.h"

#include <array>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace Swim::Render
{

	struct GeometryGraphResources;
	class GeometryHeap;
	class AssetResidencyService;
	class RenderGraphExecutor;

} // namespace Swim::Render

namespace Engine
{

	struct MaterialDesc;

	struct SceneViewportHandle
	{
		std::uint32_t Index = 0;
		std::uint32_t Generation = 0; // 0 is never valid.

		explicit operator bool() const { return Generation != 0; }

		bool operator==(const SceneViewportHandle&) const = default;
	};

	// One mesh of a viewport scene. Every submesh is drawn with the item's texture and tint
	// (texels with alpha below AlphaCutoff are discarded; the rest are opaque, or blended
	// when the item is Translucent).
	struct SceneViewportItem
	{
		Swim::Assets::AssetHandle<Swim::Assets::MeshAsset> Mesh;
		Swim::Assets::AssetHandle<Swim::Assets::TextureAsset> Texture; // Invalid: white.
		std::array<float, 16> Transform{ 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1 }; // Row-major world-from-local.
		std::array<float, 4> Tint{ 1, 1, 1, 1 };											// Linear.
		float AlphaCutoff = 0.5f;
		bool PointSampled = true;
		// Lit by the scene's light; false draws the texture colour as is (flat icons).
		bool Lit = true;
		// Blended over what is behind it (premultiplied, with texture alpha times tint alpha),
		// and that alpha goes into the region's alpha, so whatever the texture is shown over
		// (a UI slot) shows through a tinted fill. Drawn after the scene's opaque items, back
		// to front by origin, depth tested against them without writing depth. Only faces
		// turned towards the camera are drawn, so a closed mesh shows its front alone.
		bool Translucent = false;
	};

	// What one draw renders: a camera, one directional light and a few meshes, into a
	// pixel region of the viewport's texture (all zero: the whole texture). The region is
	// cleared to ClearColor first; the rest of the texture keeps its contents, so icons can
	// be rendered once each into cells of one atlas texture and sampled for as long as needed.
	struct SceneViewportScene
	{
		std::array<float, 16> View{ 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1 }; // Row-major.
		// Row-major, reverse-Z (near maps to 1, far to 0); perspective or orthographic.
		std::array<float, 16> Projection{ 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, -0.01f, 0.5f, 0, 0, 0, 1 };
		std::array<float, 4> ClearColor{ 0, 0, 0, 0 }; // Premultiplied linear.
		std::array<float, 3> LightDirection{ -0.4f, 0.8f, 0.45f }; // Towards the light (normalized here).
		std::array<float, 3> LightColor{ 0.8f, 0.8f, 0.8f };
		std::array<float, 3> Ambient{ 0.4f, 0.4f, 0.4f };
		std::array<std::uint32_t, 4> Region{ 0, 0, 0, 0 }; // X, Y, width, height in pixels.
		std::vector<SceneViewportItem> Items;
		// A plain preview look: every item untextured in ClayColor (keeping its tint's alpha),
		// lit with one normal per face (flat shading), whatever its texture, tint or Lit.
		bool Clay = false;
		std::array<float, 3> ClayColor{ 0.78f, 0.76f, 0.72f }; // Linear.
		// Lines, points and handles drawn over the region after its meshes, through the same
		// View and Projection (SceneOverlay: paths, keys, grids, gizmos).
		SceneOverlay Overlay;
	};

	// A viewport's texture as a UI image (UiImage::Texture / Sampler).
	struct SceneViewportImage
	{
		std::uint32_t Texture = 0;
		std::uint32_t Sampler = 0; // Point (PointFilter) or linear, clamp-to-edge.
		std::uint32_t Width = 0;
		std::uint32_t Height = 0;
	};

	struct SceneViewportDesc
	{
		std::uint32_t Width = 256;
		std::uint32_t Height = 256;
		bool PointFilter = true;
		std::string DebugName = "Scene viewport";
	};

	struct SceneViewportStats
	{
		std::uint32_t Viewports = 0;
		std::uint32_t Queued = 0;	   // Draws waiting for the next frame (or for residency).
		std::uint64_t Drawn = 0;	   // Draws committed over the object's lifetime.
		std::uint32_t LastItems = 0; // Meshes drawn in the last frame.
	};

	// Offscreen scene views for UI: persistent RGBA8 sRGB textures in the shared bindless
	// table, each drawn with its own camera and light from meshes of the GeometryHeap.
	// Draw queues a scene for the next frame (call it every frame for a live view, once for
	// a still such as an icon); a scene whose meshes or textures are not resident yet stays
	// queued until they are, so stills never bake placeholders. The frame renderer records
	// queued draws before the UI. Owner thread only; while a frame renders on another thread
	// (SetStaging) the owner's calls are staged and applied when it finishes.
	class SceneViewports
	{

	  public:

		struct Program
		{
			Swim::Rhi::GraphicsPipeline* Pipeline = nullptr;
			Swim::Rhi::PipelineLayout* Layout = nullptr;
			// TranslucentPipelineDesc; without it translucent items draw opaque.
			Swim::Rhi::GraphicsPipeline* TranslucentPipeline = nullptr;
			// OverlayPipelineDesc(false) and (true); without them overlays are not drawn (a
			// depth-tested overlay falls back to the untested pipeline).
			Swim::Rhi::GraphicsPipeline* OverlayPipeline = nullptr;
			Swim::Rhi::GraphicsPipeline* OverlayDepthPipeline = nullptr;
		};

		SceneViewports(Swim::Rhi::Device& device, Swim::Render::BindlessResourceTable& bindless);

		~SceneViewports();

		SceneViewports(const SceneViewports&) = delete;

		SceneViewports& operator=(const SceneViewports&) = delete;

		// Throws std::invalid_argument for an empty or oversized extent, std::length_error
		// when the bindless table is full and std::runtime_error when the texture fails.
		SceneViewportHandle Create(const SceneViewportDesc& desc);

		// Retires the texture after lastUse; queued draws are dropped. Without a lastUse the
		// texture and its bindless index wait for the next frame's completion (RetireAfter),
		// since frames still in flight may sample it.
		bool Destroy(SceneViewportHandle viewport, Swim::Rhi::TimelinePoint lastUse = {});

		bool IsValid(SceneViewportHandle viewport) const;

		// Throws std::invalid_argument for an invalid handle or a region outside the texture.
		void Draw(SceneViewportHandle viewport, SceneViewportScene scene);

		// The same with real materials, one for each item (their Texture, Tint and Lit are not
		// used): textures, normal maps, metal and roughness, emission, cut-outs, blending and the
		// surface kinds of MaterialDesc, lit by a photo studio that turns with the camera instead
		// of the scene's light. A ClearColor with alpha is a backdrop, brighter in the middle. For
		// thumbnails and previews of assets: nothing of it comes from the scene or shows in it.
		void DrawStudio(SceneViewportHandle viewport, SceneViewportScene scene, std::vector<MaterialDesc> materials);

		// The texture shows transparent black until the first draw completes.
		SceneViewportImage GetImage(SceneViewportHandle viewport) const;

		// True once every draw queued for the viewport has been rendered.
		bool IsIdle(SceneViewportHandle viewport) const;

		// Reads the texture back once every draw queued before this call has been rendered
		// (the copy rides along with a frame; nothing waits for the GPU on its own). Throws
		// std::invalid_argument for an invalid handle.
		void RequestReadback(SceneViewportHandle viewport);

		// The pixels of a finished readback (RGBA8 sRGB, top row first, Width x Height),
		// moved out; false while it is not done.
		bool TakeReadback(SceneViewportHandle viewport, std::vector<std::uint8_t>& rgba);

		SceneViewportStats GetStats() const;

		// Frame renderer side. Record imports every viewport (ShaderRead after the frame)
		// and draws the ready scenes; it returns the textures for the UI pass to read.
		std::vector<Swim::Render::GraphTexture> Record(Swim::Render::RenderGraph& graph, const Swim::Render::GeometryHeap& geometry,
			const Swim::Render::GeometryGraphResources& pages, const Swim::Render::AssetResidencyService& residency, const Program& program,
			Swim::Rhi::DescriptorTable& bindlessTable, std::uint32_t linearSampler, std::uint32_t pointSampler);

		void CommitFrame();

		// Every committed frame: viewports destroyed without a lastUse retire after completion.
		void RetireAfter(const Swim::Rhi::TimelinePoint& completion);

		void AbortFrame();

		// Before the next frame: copies out the readbacks the last one recorded, given the
		// executor that ran it (with several frame slots, that slot's; its results last until
		// that executor's next Execute).
		void CollectReadbacks(Swim::Render::RenderGraphExecutor& executor);

		void Collect();

		// Maps item assets to the ones to draw (MeshLibrary::Resolve: names registered again).
		struct AssetResolver
		{
			std::function<Swim::Assets::AssetHandle<Swim::Assets::MeshAsset>(Swim::Assets::AssetHandle<Swim::Assets::MeshAsset>)> Mesh;
			std::function<Swim::Assets::AssetHandle<Swim::Assets::TextureAsset>(Swim::Assets::AssetHandle<Swim::Assets::TextureAsset>)>
				Texture;
		};

		void SetAssetResolver(AssetResolver value) { resolver = std::move(value); }

		// While a frame renders on another thread, the owner's calls touch nothing the frame
		// uses: Create returns its handle at once and makes the texture and bindless index
		// when staging ends (until then GetImage is empty and IsIdle false; a failure there is
		// logged and the handle goes invalid); Draw, Destroy and RequestReadback are applied
		// then; IsIdle, GetStats and TakeReadback answer from the last finished frame. Ending
		// staging applies everything in call order.
		void SetStaging(bool value);

		bool IsStaging() const { return staging; }

		void Drain();

		static Swim::Rhi::GraphicsPipelineDesc PipelineDesc(Swim::Rhi::ShaderProgram& program, Swim::Rhi::PipelineLayout& layout);

		// Translucent items: premultiplied over, depth tested, not written.
		static Swim::Rhi::GraphicsPipelineDesc TranslucentPipelineDesc(
			Swim::Rhi::ShaderProgram& program, Swim::Rhi::PipelineLayout& layout);

		// Overlays in viewports: premultiplied over, depth tested (or not), never written.
		static Swim::Rhi::GraphicsPipelineDesc OverlayPipelineDesc(
			Swim::Rhi::ShaderProgram& program, Swim::Rhi::PipelineLayout& layout, bool depthTest);

		// Overlays over an RGBA8 UNORM target without depth (the frame renderer's main view
		// output), same program.
		static Swim::Rhi::GraphicsPipelineDesc OverlayTargetPipelineDesc(
			Swim::Rhi::ShaderProgram& program, Swim::Rhi::PipelineLayout& layout);

		// Draws overlay over an RGBA8 UNORM target (width x height pixels, loaded and kept) through
		// viewProjection, with a pipeline from OverlayTargetPipelineDesc. encodeSrgb: the target
		// is UNORM holding sRGB values. Nothing is recorded for an empty overlay.
		static void RecordOverlay(Swim::Render::RenderGraph& graph, Swim::Render::GraphTexture target, std::uint32_t width,
			std::uint32_t height, const SceneOverlay& overlay, const std::array<float, 16>& viewProjection,
			Swim::Rhi::GraphicsPipeline& pipeline, Swim::Rhi::PipelineLayout& layout, Swim::Rhi::DescriptorTable& bindlessTable,
			bool encodeSrgb);

	  private:

		AssetResolver resolver;
		struct Viewport;
		struct Retired;
		struct PendingCreate;
		struct Queued;

		void Enqueue(SceneViewportHandle viewport, Queued queued);

		Viewport* Find(SceneViewportHandle handle);

		PendingCreate* FindPending(SceneViewportHandle handle);

		std::unique_ptr<Viewport> MakeViewport(const SceneViewportDesc& desc);

		void DestroyNow(Viewport& viewport, Swim::Rhi::TimelinePoint lastUse);

		void RetireNow(const Swim::Rhi::TimelinePoint& completion);

		SceneViewportStats CountStats() const;

		void Publish();

		void ApplyStaged();

		const Viewport* Find(SceneViewportHandle handle) const;

		void RecordReadback(Swim::Render::RenderGraph& graph, Viewport& viewport, Swim::Render::GraphTexture texture);

		Swim::Rhi::Device& device;
		Swim::Render::BindlessResourceTable& bindless;
		std::unique_ptr<Swim::Rhi::Sampler> pointSampler, linearSampler;
		Swim::Render::BindlessSamplerHandle pointHandle, linearHandle;
		std::vector<std::unique_ptr<Viewport>> viewports;
		std::vector<std::unique_ptr<Retired>> retired;
		std::uint64_t drawn = 0;
		std::uint32_t lastItems = 0;
		// Staging (owner thread only; the frame never reads these).
		bool staging = false;
		std::vector<PendingCreate> pendingCreates;
		std::vector<std::pair<SceneViewportHandle, Swim::Rhi::TimelinePoint>> stagedDestroys;
		std::optional<Swim::Rhi::TimelinePoint> stagedCompletion; // RetireAfter of the frame in flight.
		SceneViewportStats publishedStats;

	};

} // namespace Engine

#include "Engine/Systems/Renderer/Runtime/SceneViewports.h"
#include "Engine/Logging/Log.h"
#include "Engine/Systems/Renderer/Geometry/GeometryHeap.h"
#include "Engine/Systems/Renderer/RenderGraph/RenderCommandContext.h"
#include "Engine/Systems/Renderer/RenderGraph/RenderGraphExecutor.h"
#include "Engine/Systems/Renderer/RenderGraph/RenderGraphTransfers.h"
#include "Engine/Systems/Renderer/Residency/AssetResidencyService.h"
#include "Engine/Systems/Renderer/Runtime/MaterialLibrary.h"
#include "Engine/Systems/Renderer/ScreenSpace/ScreenSpaceReference.h"
#include "Engine/Systems/Renderer/Visibility/RenderViewDesc.h"

#include <algorithm>
#include <cmath>
#include <iterator>
#include <optional>
#include <span>
#include <stdexcept>

namespace Engine
{

	namespace R = Swim::Render;
	namespace S = Swim::Rhi;

	namespace
	{

		constexpr std::uint32_t DrawsBinding = 0;
		constexpr std::uint32_t VerticesBinding = 1;
		constexpr std::uint32_t OverlaysBinding = 2;
		constexpr std::uint32_t StudioBinding = 3;
		constexpr std::uint32_t BindlessSpace = 1;
		constexpr S::Format ColorFormat = S::Format::RGBA8UnormSrgb;

		struct GpuDraw
		{
			std::array<float, 16> ClipFromLocal;
			std::array<float, 12> NormalFromLocal;
			std::array<float, 4> Tint;
			// Local position of the eye (w 1) or, for orthographic views, the direction towards
			// it (w 0): translucent draws keep only the faces turned towards it.
			std::array<float, 4> LocalEye;
			std::uint32_t Texture;
			std::uint32_t Sampler;
			float AlphaCutoff;
			std::uint32_t Flags;
		};

		static_assert(sizeof(GpuDraw) == 160);

		constexpr std::uint32_t DrawLit = 1u;
		constexpr std::uint32_t DrawTranslucent = 2u;
		constexpr std::uint32_t DrawFlat = 4u;
		constexpr std::uint32_t DrawStudioLit = 8u;
		constexpr std::uint32_t DrawMirrored = 16u;
		constexpr std::uint32_t OutputStudio = 2u; // GpuConstants::OutputFlags.

		// DrawStudio's items: StandardMaterialRows (StandardMaterialParameters.slang) and what
		// the lighting needs of the transform.
		struct GpuStudioDraw
		{
			std::array<float, 12> WorldFromLocal;
			std::array<float, 4> BaseColor;
			std::array<float, 3> Emissive;
			float Metallic;
			float Roughness;
			float NormalScale;
			float OcclusionStrength;
			float AlphaCutoff;
			std::uint32_t BaseColorTexture;
			std::uint32_t MetallicRoughnessTexture;
			std::uint32_t NormalTexture;
			std::uint32_t OcclusionTexture;
			std::uint32_t EmissiveTexture;
			std::uint32_t Sampler;
			std::uint32_t Flags;
			float Glint;
			std::array<float, 4> Overlay;
			std::array<float, 4> Effect;
		};

		static_assert(sizeof(GpuStudioDraw) == 160);
		constexpr std::uint32_t ModeOverlay = 2u;

		// clipFromLocal^-1 (0, 0, 1, 0): with reverse-Z, the point (or direction) every view ray
		// comes from, with the sign that points at the viewer.
		std::array<float, 4> LocalEye(const std::array<float, 16>& clipFromLocal)
		{
			const auto inverse = R::ScreenSpace::Inverse(clipFromLocal);

			if (!inverse)
			{
				return { 0.0f, 0.0f, 0.0f, 0.0f };
			}

			std::array<float, 4> eye{ (*inverse)[2], (*inverse)[6], (*inverse)[10], (*inverse)[14] };

			if (std::abs(eye[3]) > 1.0e-6f)
			{
				for (auto& value : eye)
				{
					value /= std::abs(eye[3]);
				}
			}

			return eye;
		}

		struct GpuConstants
		{
			std::array<float, 4> LightDirection;
			std::array<float, 4> LightColor;
			std::array<float, 4> Ambient;
			std::array<float, 4> ClearColor;
			std::uint32_t Mode;
			float ViewWidth;
			float ViewHeight;
			std::uint32_t OutputFlags; // Bit 0: encode sRGB in the shader.
		};

		// Rows of the inverse transpose of the upper 3x3 (cofactors; scale goes in the normalize).
		std::array<float, 12> NormalMatrix(const std::array<float, 16>& m)
		{
			const auto row = [&](int r)
			{
				return std::array<float, 3>{ m[r * 4], m[r * 4 + 1], m[r * 4 + 2] };
			};
			const auto cross = [](const std::array<float, 3>& a, const std::array<float, 3>& b)
			{
				return std::array<float, 3>{ a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0] };
			};
			const auto r0 = row(0), r1 = row(1), r2 = row(2);
			// Columns of the cofactor matrix are the row cross products; its transpose's rows are these.
			const auto c0 = cross(r1, r2), c1 = cross(r2, r0), c2 = cross(r0, r1);
			const float det = r0[0] * c0[0] + r0[1] * c0[1] + r0[2] * c0[2];
			const float s = det < 0.0f ? -1.0f : 1.0f;
			return { s * c0[0], s * c1[0], s * c2[0], 0, s * c0[1], s * c1[1], s * c2[1], 0, s * c0[2], s * c1[2], s * c2[2], 0 };
		}

		std::array<float, 4> Direction(const std::array<float, 3>& d)
		{
			const float length = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
			return length > 0.0f ? std::array<float, 4>{ d[0] / length, d[1] / length, d[2] / length, 0.0f }
								 : std::array<float, 4>{ 0.0f, 1.0f, 0.0f, 0.0f };
		}

		S::DescriptorWrite BufferWrite(R::RenderCommandContext& c, std::uint32_t binding, R::GraphBuffer buffer)
		{
			const auto range = c.GetRange(buffer);
			S::DescriptorWrite write{};
			write.Binding = binding;
			write.BufferResource = range.Buffer;
			write.BufferOffset = range.Offset;
			write.BufferRange = range.Size;
			return write;
		}

	} // namespace

	struct SceneViewports::Queued
	{
		SceneViewportScene Scene;
		std::vector<MaterialDesc> Materials; // One for each item, or none (Draw).
		bool Studio = false;
	};

	struct SceneViewports::Viewport
	{
		SceneViewportDesc Desc;
		std::uint32_t Generation = 0;
		std::unique_ptr<S::Texture> Texture;
		std::unique_ptr<S::TextureView> View;
		R::BindlessTextureHandle Handle;
		bool Initialized = false;
		std::vector<Queued> Queue;
		std::size_t Recorded = 0; // Queued scenes drawn this frame (dropped on CommitFrame).
		bool Written = false;	  // Drawn or cleared this frame.
		// Readback: wanted after this many queued scenes; recorded this frame; submitted
		// (to collect before the next execution); collected pixels.
		std::optional<std::size_t> ReadbackAfter;
		std::optional<std::size_t> ReadbackAfterBefore; // Put back when the frame aborts.
		std::optional<R::GraphReadback> Readback;
		bool ReadbackSubmitted = false;
		std::vector<std::uint8_t> Pixels;
		bool PixelsReady = false;
		// Owner side while staging: draws and a readback request to apply, a destroy already
		// staged, and what the last finished frame left (idle, finished readback pixels).
		std::vector<Queued> Staged;
		std::optional<std::size_t> StagedReadback; // After this many staged draws.
		bool DestroyStaged = false;
		bool PublishedIdle = true;
		std::vector<std::uint8_t> OwnerPixels;
		bool OwnerReady = false;
	};

	struct SceneViewports::PendingCreate
	{
		SceneViewportHandle Handle;
		SceneViewportDesc Desc;
		std::vector<Queued> Draws;
		std::optional<std::size_t> ReadbackAfter;
		bool Cancelled = false; // Destroyed before it was made: the generation is still used up.
	};

	struct SceneViewports::Retired
	{
		std::unique_ptr<S::Texture> Texture;
		std::unique_ptr<S::TextureView> View;
		S::TimelinePoint LastUse;
		R::BindlessTextureHandle Handle; // Released at RetireAfter while Pending.
		bool Pending = false;			 // Destroyed without a lastUse: waits for a frame completion.
	};

	S::GraphicsPipelineDesc SceneViewports::PipelineDesc(S::ShaderProgram& program, S::PipelineLayout& layout)
	{
		static constexpr std::array<S::Format, 1> Formats{ ColorFormat };
		static constexpr std::array<S::BlendAttachmentState, 1> Opaque{ S::BlendAttachmentState{ false, S::BlendFactor::One,
			S::BlendFactor::Zero, S::BlendOp::Add, S::BlendFactor::One, S::BlendFactor::Zero, S::BlendOp::Add, S::ColorWriteMask::All } };
		S::GraphicsPipelineDesc pipeline{};
		pipeline.Program = &program;
		pipeline.Layout = &layout;
		pipeline.ColorFormats = Formats;
		pipeline.BlendAttachments = Opaque;
		pipeline.DepthStencilFormat = S::Format::D32Float;
		pipeline.DepthStencil.DepthTest = true;
		pipeline.DepthStencil.DepthWrite = true;
		pipeline.DepthStencil.DepthCompare = S::CompareOp::GreaterEqual; // Reverse-Z; the clear triangle sits at 0.
		pipeline.Raster.Cull = S::CullMode::None;
		pipeline.DebugName = "Scene viewport";
		return pipeline;
	}

	S::GraphicsPipelineDesc SceneViewports::TranslucentPipelineDesc(S::ShaderProgram& program, S::PipelineLayout& layout)
	{
		static constexpr std::array<S::BlendAttachmentState, 1> Over{ S::BlendAttachmentState{ true, S::BlendFactor::One,
			S::BlendFactor::OneMinusSourceAlpha, S::BlendOp::Add, S::BlendFactor::One, S::BlendFactor::OneMinusSourceAlpha, S::BlendOp::Add,
			S::ColorWriteMask::All } };
		S::GraphicsPipelineDesc pipeline = PipelineDesc(program, layout);
		pipeline.BlendAttachments = Over;
		pipeline.DepthStencil.DepthWrite = false;
		pipeline.DebugName = "Scene viewport (translucent)";
		return pipeline;
	}

	S::GraphicsPipelineDesc SceneViewports::OverlayPipelineDesc(S::ShaderProgram& program, S::PipelineLayout& layout, bool depthTest)
	{
		S::GraphicsPipelineDesc pipeline = TranslucentPipelineDesc(program, layout);
		pipeline.DepthStencil.DepthTest = depthTest;
		pipeline.DepthStencil.DepthWrite = false;
		pipeline.DebugName = depthTest ? "Scene viewport overlay (depth tested)" : "Scene viewport overlay";
		return pipeline;
	}

	S::GraphicsPipelineDesc SceneViewports::OverlayTargetPipelineDesc(S::ShaderProgram& program, S::PipelineLayout& layout)
	{
		static constexpr std::array<S::Format, 1> Formats{ S::Format::RGBA8Unorm };
		S::GraphicsPipelineDesc pipeline = OverlayPipelineDesc(program, layout, false);
		pipeline.ColorFormats = Formats;
		pipeline.DepthStencilFormat = S::Format::Undefined;
		pipeline.DebugName = "Scene overlay";
		return pipeline;
	}

	SceneViewports::SceneViewports(S::Device& deviceInput, R::BindlessResourceTable& table) : device(deviceInput), bindless(table)
	{
		for (const bool point : { true, false })
		{
			S::SamplerDesc desc{};
			desc.MinFilter = desc.MagFilter = point ? S::Filter::Nearest : S::Filter::Linear;
			desc.MipFilter = S::Filter::Nearest;
			desc.AddressU = desc.AddressV = desc.AddressW = S::SamplerAddressMode::ClampToEdge;
			desc.DebugName = point ? "Scene viewport point" : "Scene viewport linear";
			auto sampler = device.CreateSampler(desc);

			if (!sampler)
			{
				throw std::runtime_error("Scene viewport sampler could not be created");
			}

			(point ? pointHandle : linearHandle) = bindless.RegisterSampler(*sampler);
			(point ? pointSampler : linearSampler) = std::move(sampler);
		}
	}

	SceneViewports::~SceneViewports()
	{
		for (auto& viewport : viewports)
		{
			if (viewport->Texture)
			{
				bindless.Release(viewport->Handle);
			}
		}

		bindless.Release(pointHandle);
		bindless.Release(linearHandle);
	}

	SceneViewports::Viewport* SceneViewports::Find(SceneViewportHandle handle)
	{
		if (!handle || handle.Index >= viewports.size())
		{
			return nullptr;
		}

		auto& viewport = *viewports[handle.Index];
		return viewport.Texture && !viewport.DestroyStaged && viewport.Generation == handle.Generation ? &viewport : nullptr;
	}

	SceneViewports::PendingCreate* SceneViewports::FindPending(SceneViewportHandle handle)
	{
		for (auto& pending : pendingCreates)
		{
			if (pending.Handle == handle && !pending.Cancelled)
			{
				return &pending;
			}
		}

		return nullptr;
	}

	const SceneViewports::Viewport* SceneViewports::Find(SceneViewportHandle handle) const
	{
		return const_cast<SceneViewports*>(this)->Find(handle);
	}

	namespace
	{

		void CheckExtent(const SceneViewportDesc& desc)
		{
			if (desc.Width == 0 || desc.Height == 0 || desc.Width > 8192 || desc.Height > 8192)
			{
				throw std::invalid_argument(desc.DebugName + ": a scene viewport needs 1 .. 8192 pixels a side");
			}
		}

		// The whole texture for an empty region; throws for one outside it.
		void FitRegion(const SceneViewportDesc& desc, SceneViewportScene& scene)
		{
			auto& region = scene.Region;

			if (region[2] == 0 || region[3] == 0)
			{
				region = { 0, 0, desc.Width, desc.Height };
			}
			else if (std::uint64_t(region[0]) + region[2] > desc.Width || std::uint64_t(region[1]) + region[3] > desc.Height)
			{
				throw std::invalid_argument(desc.DebugName + ": the region lies outside the texture");
			}
		}

	} // namespace

	std::unique_ptr<SceneViewports::Viewport> SceneViewports::MakeViewport(const SceneViewportDesc& desc)
	{
		CheckExtent(desc);
		auto viewport = std::make_unique<Viewport>();
		viewport->Desc = desc;
		S::TextureDesc textureDesc;
		textureDesc.Extent = { desc.Width, desc.Height, 1 };
		textureDesc.PixelFormat = ColorFormat;
		textureDesc.Usage = S::TextureUsage::ColorAttachment | S::TextureUsage::Sampled | S::TextureUsage::TransferSource;
		textureDesc.DebugName = viewport->Desc.DebugName;
		viewport->Texture = device.CreateTexture(textureDesc);

		if (!viewport->Texture)
		{
			throw std::runtime_error(desc.DebugName + " could not be created");
		}

		S::TextureViewDesc viewDesc;
		viewDesc.PixelFormat = ColorFormat;
		viewDesc.DebugName = viewport->Desc.DebugName;
		viewport->View = device.CreateTextureView(*viewport->Texture, viewDesc);

		if (!viewport->View)
		{
			throw std::runtime_error(desc.DebugName + " view could not be created");
		}

		const auto handle = bindless.TryRegisterTexture(*viewport->View);

		if (!handle)
		{
			throw std::length_error(desc.DebugName + ": the bindless table is full");
		}

		viewport->Handle = *handle;
		return viewport;
	}

	SceneViewportHandle SceneViewports::Create(const SceneViewportDesc& desc)
	{
		CheckExtent(desc);

		if (staging)
		{
			// The handle now; the texture when staging ends. A slot is free when it holds no
			// texture and no other staged create took it.
			const auto taken = [&](std::uint32_t index)
			{
				return std::any_of(pendingCreates.begin(), pendingCreates.end(),
					[&](const PendingCreate& pending) { return pending.Handle.Index == index; });
			};
			std::uint32_t index = 0;

			while (index < viewports.size() && (viewports[index]->Texture || taken(index)))
			{
				++index;
			}

			while (index >= viewports.size() && taken(index))
			{
				++index;
			}

			const std::uint32_t generation = index < viewports.size() ? viewports[index]->Generation + 1 : 1;
			auto& pending = pendingCreates.emplace_back();
			pending.Handle = { index, generation };
			pending.Desc = desc;
			return pending.Handle;
		}

		auto viewport = MakeViewport(desc);

		for (std::uint32_t index = 0; index < viewports.size(); ++index)
		{
			if (!viewports[index]->Texture)
			{
				viewport->Generation = viewports[index]->Generation + 1;
				viewports[index] = std::move(viewport);
				return { index, viewports[index]->Generation };
			}
		}

		viewport->Generation = 1;
		viewports.push_back(std::move(viewport));
		return { static_cast<std::uint32_t>(viewports.size() - 1), 1 };
	}

	bool SceneViewports::Destroy(SceneViewportHandle handle, S::TimelinePoint lastUse)
	{
		if (staging)
		{
			if (auto* pending = FindPending(handle))
			{
				pending->Cancelled = true;
				return true;
			}
		}

		auto* viewport = Find(handle);

		if (!viewport)
		{
			return false;
		}

		if (staging)
		{
			// The frame in flight may still draw it: destroyed when staging ends.
			viewport->DestroyStaged = true;
			stagedDestroys.emplace_back(handle, lastUse);
			return true;
		}

		DestroyNow(*viewport, lastUse);
		return true;
	}

	void SceneViewports::DestroyNow(Viewport& target, S::TimelinePoint lastUse)
	{
		auto* viewport = &target;
		const bool pending = !lastUse.Semaphore;

		if (!pending)
		{
			bindless.Release(viewport->Handle, lastUse);
		}

		retired.push_back(std::make_unique<Retired>(
			Retired{ std::move(viewport->Texture), std::move(viewport->View), lastUse, viewport->Handle, pending }));
		viewport->Queue.clear();
		viewport->Recorded = 0;
		viewport->Initialized = false;
		viewport->Staged.clear();
		viewport->StagedReadback.reset();
		viewport->DestroyStaged = false;
		viewport->ReadbackAfter.reset();
		viewport->Pixels.clear();
		viewport->PixelsReady = false;
		viewport->OwnerPixels.clear();
		viewport->OwnerReady = false;
	}

	bool SceneViewports::IsValid(SceneViewportHandle handle) const
	{
		return Find(handle) != nullptr || const_cast<SceneViewports*>(this)->FindPending(handle) != nullptr;
	}

	void SceneViewports::Draw(SceneViewportHandle handle, SceneViewportScene scene)
	{
		Enqueue(handle, { std::move(scene), {}, false });
	}

	void SceneViewports::DrawStudio(SceneViewportHandle handle, SceneViewportScene scene, std::vector<MaterialDesc> materials)
	{
		if (materials.size() != scene.Items.size())
		{
			throw std::invalid_argument("Scene viewport: a studio scene needs one material for each item");
		}

		for (std::size_t i = 0; i < materials.size(); ++i)
		{
			scene.Items[i].Translucent = materials[i].Blend == MaterialBlend::Transparent;
		}

		scene.Clay = false;
		Enqueue(handle, { std::move(scene), std::move(materials), true });
	}

	void SceneViewports::Enqueue(SceneViewportHandle handle, Queued queued)
	{
		if (auto* pending = staging ? FindPending(handle) : nullptr)
		{
			FitRegion(pending->Desc, queued.Scene);
			pending->Draws.push_back(std::move(queued));
			return;
		}

		auto* viewport = Find(handle);

		if (!viewport)
		{
			throw std::invalid_argument("Scene viewport: invalid handle");
		}

		FitRegion(viewport->Desc, queued.Scene);
		(staging ? viewport->Staged : viewport->Queue).push_back(std::move(queued));
	}

	SceneViewportImage SceneViewports::GetImage(SceneViewportHandle handle) const
	{
		const auto* viewport = Find(handle);

		if (!viewport)
		{
			return {};
		}

		return { bindless.GetIndex(viewport->Handle), bindless.GetIndex(viewport->Desc.PointFilter ? pointHandle : linearHandle),
			viewport->Desc.Width, viewport->Desc.Height };
	}

	bool SceneViewports::IsIdle(SceneViewportHandle handle) const
	{
		const auto* viewport = Find(handle);

		if (!viewport)
		{
			return false;
		}

		return staging ? viewport->PublishedIdle && viewport->Staged.empty() : viewport->Queue.empty();
	}

	void SceneViewports::RequestReadback(SceneViewportHandle handle)
	{
		if (auto* pending = staging ? FindPending(handle) : nullptr)
		{
			pending->ReadbackAfter = pending->Draws.size();
			return;
		}

		auto* viewport = Find(handle);

		if (!viewport)
		{
			throw std::invalid_argument("Scene viewport: invalid handle");
		}

		viewport->OwnerPixels.clear();
		viewport->OwnerReady = false;

		if (staging)
		{
			viewport->StagedReadback = viewport->Staged.size();
			return;
		}

		viewport->ReadbackAfter = viewport->Queue.size();
		viewport->PixelsReady = false;
	}

	bool SceneViewports::TakeReadback(SceneViewportHandle handle, std::vector<std::uint8_t>& rgba)
	{
		auto* viewport = Find(handle);

		if (!viewport)
		{
			return false;
		}

		if (!staging && viewport->PixelsReady)
		{
			rgba = std::move(viewport->Pixels);
			viewport->Pixels = {};
			viewport->PixelsReady = false;
			return true;
		}

		if (!viewport->OwnerReady)
		{
			return false;
		}

		rgba = std::move(viewport->OwnerPixels);
		viewport->OwnerPixels = {};
		viewport->OwnerReady = false;
		return true;
	}

	void SceneViewports::CollectReadbacks(R::RenderGraphExecutor& executor)
	{
		for (auto& slot : viewports)
		{
			auto& viewport = *slot;

			if (!viewport.Readback || !viewport.ReadbackSubmitted)
			{
				continue;
			}

			viewport.Pixels.resize(std::size_t(viewport.Desc.Width) * viewport.Desc.Height * 4);
			const auto destination = std::as_writable_bytes(std::span(viewport.Pixels));
			auto status = executor.TryReadback(viewport.Readback->Buffer, destination);

			if (status == S::ReadbackStatus::NotReady)
			{
				// Only while a readback is due: the CPU waits for the frame that recorded it.
				executor.Wait();
				status = executor.TryReadback(viewport.Readback->Buffer, destination);
			}

			viewport.PixelsReady = status == S::ReadbackStatus::Ready;

			if (!viewport.PixelsReady)
			{
				viewport.Pixels.clear();
				viewport.ReadbackAfter = viewport.ReadbackAfter.value_or(0); // Lost (a failed frame ran since): again.
			}

			viewport.Readback.reset();
			viewport.ReadbackSubmitted = false;
		}
	}

	SceneViewportStats SceneViewports::GetStats() const
	{
		return staging ? publishedStats : CountStats();
	}

	SceneViewportStats SceneViewports::CountStats() const
	{
		SceneViewportStats stats;

		for (const auto& viewport : viewports)
		{
			if (viewport->Texture)
			{
				++stats.Viewports;
				stats.Queued += static_cast<std::uint32_t>(viewport->Queue.size());
			}
		}

		stats.Drawn = drawn;
		stats.LastItems = lastItems;
		return stats;
	}

	namespace
	{

		struct Call
		{
			std::uint32_t IndexCount = 0;
			std::uint32_t FirstIndex = 0;
			std::int32_t VertexOffset = 0;
			std::uint32_t Draw = 0;
			std::uint32_t VertexPage = 0;
			std::uint32_t IndexPage = 0;
		};

		struct Region
		{
			std::array<std::uint32_t, 4> Rect;
			GpuConstants Constants;
			std::size_t FirstCall = 0;
			std::size_t CallCount = 0;
			std::size_t OpaqueCalls = 0; // The first calls; translucent ones follow, back to front.
			std::size_t FirstOverlay = 0;
			std::size_t OverlayCount = 0;
			bool OverlayDepth = false;
		};

		// One viewport's ready scenes this frame.
		struct ViewportBatch
		{
			std::vector<GpuDraw> Draws;
			std::vector<GpuStudioDraw> Studio; // As Draws, once a studio scene is among them.
			std::vector<Call> Calls;
			std::vector<Region> Regions;
			std::vector<OverlayRecord> Overlays;
		};

		// Where scene items' meshes and textures come from.
		struct SceneItemSource
		{
			const R::GeometryHeap& Geometry;
			const R::GeometryGraphResources& Pages;
			const R::AssetResidencyService& Residency;
			const SceneViewports::AssetResolver& Resolver;
			std::uint32_t MaterialLinear = 0;
			std::uint32_t MaterialPoint = 0;

			auto MeshOf(const SceneViewportItem& item) const { return Resolver.Mesh ? Resolver.Mesh(item.Mesh) : item.Mesh; }

			auto TextureOf(const SceneViewportItem& item) const
			{
				return Resolver.Texture && item.Texture ? Resolver.Texture(item.Texture) : item.Texture;
			}

			bool Resident(const SceneViewportItem& item) const
			{
				const auto texture = TextureOf(item);
				return Residency.GetState(MeshOf(item)) == R::AssetResidencyState::Resident &&
					(!texture || Residency.GetState(texture) == R::AssetResidencyState::Resident);
			}

			using TextureHandle = Swim::Assets::AssetHandle<Swim::Assets::TextureAsset>;

			TextureHandle Resolve(TextureHandle texture) const { return Resolver.Texture && texture ? Resolver.Texture(texture) : texture; }

			// Also when a texture failed: the material shows without it.
			bool Resident(const MaterialDesc& material) const
			{
				const std::array textures{ material.BaseColorTexture, material.MetallicRoughnessTexture, material.NormalTexture,
					material.EmissiveTexture, material.OcclusionTexture };
				return std::all_of(textures.begin(), textures.end(),
					[this](TextureHandle texture)
					{
						const auto state = texture ? Residency.GetState(Resolve(texture)) : R::AssetResidencyState::Resident;
						return state == R::AssetResidencyState::Resident || state == R::AssetResidencyState::Failed;
					});
			}

			GpuStudioDraw MakeStudioDraw(const SceneViewportItem& item, const MaterialDesc& material) const
			{
				const auto index = [this](TextureHandle texture)
				{
					return texture ? Residency.GetBindlessIndex(Resolve(texture)) : 0u;
				};
				const auto parameters = MaterialLibrary::ToParameters(material);
				GpuStudioDraw draw{};
				std::copy_n(item.Transform.begin(), 12, draw.WorldFromLocal.begin());
				draw.BaseColor = parameters.BaseColorFactor;
				draw.Emissive = { material.Emissive[0], material.Emissive[1], material.Emissive[2] };
				draw.Metallic = parameters.MetallicFactor;
				draw.Roughness = parameters.RoughnessFactor;
				draw.NormalScale = parameters.NormalScale;
				draw.OcclusionStrength = parameters.OcclusionStrength;
				draw.AlphaCutoff = parameters.AlphaCutoff;
				draw.BaseColorTexture = index(material.BaseColorTexture);
				draw.MetallicRoughnessTexture = index(material.MetallicRoughnessTexture);
				draw.NormalTexture = index(material.NormalTexture);
				draw.OcclusionTexture = index(material.OcclusionTexture);
				draw.EmissiveTexture = index(material.EmissiveTexture);
				draw.Sampler = material.PixelArt || material.PointSampled ? MaterialPoint : MaterialLinear;
				draw.Flags = parameters.Flags;
				draw.Overlay = material.Overlay;
				draw.Effect = material.CarPaint && !material.EmissiveShaded ? material.PaintEffect : material.EmissiveShade;
				return draw;
			}
		};

		// Adds a scene's region, draws and calls; the number of items drawn. Opaque items come
		// first in order, then translucent ones (when blended) from the farthest origin.
		std::uint32_t AddScene(ViewportBatch& batch, const SceneViewportScene& scene, std::span<const MaterialDesc> materials, bool studio,
			const SceneItemSource& source, bool blended)
		{
			auto& calls = batch.Calls;
			std::uint32_t items = 0;
			Region region{ scene.Region, {}, calls.size(), 0, 0 };
			region.Constants.LightDirection = Direction(scene.LightDirection);
			region.Constants.LightColor = { scene.LightColor[0], scene.LightColor[1], scene.LightColor[2], 0.0f };
			region.Constants.Ambient = { scene.Ambient[0], scene.Ambient[1], scene.Ambient[2], 0.0f };
			region.Constants.ClearColor = scene.ClearColor;
			region.Constants.ViewWidth = static_cast<float>(scene.Region[2]);
			region.Constants.ViewHeight = static_cast<float>(scene.Region[3]);
			const auto clipFromWorld = R::MultiplyRowMajor(scene.Projection, scene.View);

			if (studio)
			{
				// The studio stands around the camera: which way is right, and where the eye is.
				region.Constants.LightDirection = Direction({ scene.View[0], scene.View[1], scene.View[2] });
				region.Constants.LightColor = LocalEye(clipFromWorld);
				region.Constants.OutputFlags = OutputStudio;
			}

			// Reverse-Z depth of each translucent item's origin: the smallest is the farthest.
			std::vector<std::pair<float, const SceneViewportItem*>> order;
			order.reserve(scene.Items.size());

			for (const auto& item : scene.Items)
			{
				if (!(blended && item.Translucent))
				{
					order.emplace_back(0.0f, &item);
				}
			}

			const auto opaqueItems = order.size();

			for (const auto& item : scene.Items)
			{
				if (blended && item.Translucent)
				{
					const auto m = R::MultiplyRowMajor(clipFromWorld, item.Transform);
					const float w = m[15];
					order.emplace_back(std::abs(w) > 1.0e-12f ? m[11] / w : 0.0f, &item);
				}
			}

			std::stable_sort(order.begin() + std::ptrdiff_t(opaqueItems), order.end(),
				[](const auto& a, const auto& b)
				{
					return a.first < b.first;
				});

			for (std::size_t at = 0; at < order.size(); ++at)
			{
				if (at == opaqueItems)
				{
					region.OpaqueCalls = calls.size() - region.FirstCall;
				}

				const auto& item = *order[at].second;
				const auto mesh = source.Residency.GetGpuMesh(source.MeshOf(item));
				const auto* metadata = source.Geometry.GetMetadata(mesh);

				if (!metadata || metadata->VertexPage >= source.Pages.Pages.size() || metadata->IndexPage >= source.Pages.Pages.size() ||
					metadata->IndexCount == 0)
				{
					continue;
				}

				GpuDraw draw{};
				draw.ClipFromLocal = R::MultiplyRowMajor(clipFromWorld, item.Transform);
				draw.NormalFromLocal = NormalMatrix(item.Transform);
				const bool translucent = blended && item.Translucent;
				draw.LocalEye = translucent ? LocalEye(draw.ClipFromLocal) : std::array<float, 4>{};
				draw.Tint = item.Tint;
				draw.Texture = item.Texture ? source.Residency.GetBindlessIndex(source.TextureOf(item)) : 0u;
				draw.Sampler = item.PointSampled ? source.MaterialPoint : source.MaterialLinear;
				draw.AlphaCutoff = item.AlphaCutoff;
				draw.Flags = (item.Lit ? DrawLit : 0u) | (translucent ? DrawTranslucent : 0u);

				if (scene.Clay)
				{
					draw.Tint = { scene.ClayColor[0], scene.ClayColor[1], scene.ClayColor[2], item.Tint[3] };
					draw.Texture = 0u; // White.
					draw.Flags = DrawLit | DrawFlat | (translucent ? DrawTranslucent : 0u);
				}
				const auto drawIndex = static_cast<std::uint32_t>(batch.Draws.size());

				if (studio)
				{
					const auto& m = item.Transform;
					const float turn = m[0] * (m[5] * m[10] - m[6] * m[9]) - m[1] * (m[4] * m[10] - m[6] * m[8]) + m[2] * (m[4] * m[9] - m[5] * m[8]);
					draw.Flags = DrawStudioLit | (translucent ? DrawTranslucent : 0u) | (turn < 0.0f ? DrawMirrored : 0u);
					batch.Studio.resize(drawIndex);
					batch.Studio.push_back(source.MakeStudioDraw(item, materials[static_cast<std::size_t>(&item - scene.Items.data())]));
				}

				batch.Draws.push_back(draw);
				const auto submeshes = source.Geometry.GetSubmeshes(mesh);

				if (submeshes.empty())
				{
					calls.push_back({ metadata->IndexCount, metadata->FirstIndex, std::int32_t(metadata->VertexOffset), drawIndex,
						metadata->VertexPage, metadata->IndexPage });
				}

				for (const auto& submesh : submeshes)
				{
					calls.push_back({ submesh.IndexCount, submesh.FirstIndex, submesh.VertexOffset, drawIndex, metadata->VertexPage,
						metadata->IndexPage });
				}

				++items;
			}

			region.CallCount = calls.size() - region.FirstCall;
			region.FirstOverlay = batch.Overlays.size();
			BuildOverlayRecords(scene.Overlay, clipFromWorld, batch.Overlays);
			region.OverlayCount = batch.Overlays.size() - region.FirstOverlay;
			region.OverlayDepth = scene.Overlay.DepthTest;

			if (opaqueItems == order.size())
			{
				region.OpaqueCalls = region.CallCount;
			}

			batch.Regions.push_back(region);
			return items;
		}

		// The geometry pages a viewport's calls read.
		struct PageLookup
		{
			std::vector<std::pair<std::uint32_t, R::GraphBuffer>> Map;
			R::GraphBuffer Fallback; // Clear-only scenes read no vertices.

			R::GraphBuffer operator()(std::uint32_t page) const
			{
				for (const auto& [index, buffer] : Map)
				{
					if (index == page)
					{
						return buffer;
					}
				}

				return Fallback;
			}
		};

		PageLookup CollectPages(const std::vector<Call>& calls, const R::GeometryGraphResources& pages, R::GraphBuffer fallback)
		{
			PageLookup lookup{ {}, fallback };

			for (const auto& call : calls)
			{
				for (const auto page : { call.VertexPage, call.IndexPage })
				{
					if (std::find_if(lookup.Map.begin(), lookup.Map.end(),
							[&](const auto& entry)
							{
								return entry.first == page;
							}) == lookup.Map.end())
					{
						lookup.Map.emplace_back(page, pages.Pages[page]);
					}
				}
			}

			return lookup;
		}

		struct ViewportPass
		{
			SceneViewports::Program Program;
			std::string Name;
			R::GraphTexture Texture;
			R::GraphTexture Depth;
			R::GraphBuffer Draws;
			R::GraphBuffer Overlays;
			R::GraphBuffer Studio;
			std::vector<Region> Regions;
			std::vector<Call> Calls;
			PageLookup Pages;
			bool Load = false;
			std::uint32_t Width = 0;
			std::uint32_t Height = 0;
			S::DescriptorTable* Bindless = nullptr;
		};

		void DrawRegions(R::RenderCommandContext& c, const ViewportPass& pass)
		{
			const auto& program = pass.Program;
			const auto& calls = pass.Calls;
			S::TextureViewDesc colorView;
			colorView.PixelFormat = ColorFormat;
			std::array<S::RenderingAttachmentDesc, 1> colors{};
			colors[0].View = &c.CreateView(pass.Texture, colorView);
			colors[0].Load = pass.Load ? S::LoadOp::Load : S::LoadOp::Clear;
			colors[0].Clear.Value = { 0.0f, 0.0f, 0.0f, 0.0f };
			S::TextureViewDesc depthView;
			depthView.PixelFormat = S::Format::D32Float;
			const S::DepthStencilAttachmentDesc depthAttachment{ &c.CreateView(pass.Depth, depthView), S::LoadOp::Clear,
				S::StoreOp::Discard, 0.0f, 0 };
			auto& list = c.Commands();
			list.BeginRendering({ colors, &depthAttachment, { pass.Width, pass.Height } });
			list.BindGraphicsPipeline(*program.Pipeline);
			list.BindDescriptorTable(BindlessSpace, *pass.Bindless);
			std::uint32_t boundPage = ~0u, boundIndexPage = ~0u;
			S::DescriptorTable* vertexTable = nullptr;

			const auto bindVertices = [&](std::uint32_t page)
			{
				auto table = c.CreateDescriptorTable({ program.Layout, 0, 0, pass.Name });

				if (!table)
				{
					throw std::runtime_error(pass.Name + " descriptor table could not be created");
				}

				const std::array<S::DescriptorWrite, 4> writes{ BufferWrite(c, DrawsBinding, pass.Draws),
					BufferWrite(c, VerticesBinding, pass.Pages(page)), BufferWrite(c, OverlaysBinding, pass.Overlays),
					BufferWrite(c, StudioBinding, pass.Studio) };
				table->WriteIfChanged(writes);
				vertexTable = &static_cast<S::DescriptorTable&>(c.Retain(std::move(table)));
				list.BindDescriptorTable(0, *vertexTable);
				boundPage = page;
			};

			bindVertices(calls.empty() ? ~0u : calls.front().VertexPage);
			bool translucentBound = false;
			// Binding a pipeline unbinds the descriptor tables: bind them again for the new one.
			const auto bindPipeline = [&](S::GraphicsPipeline& pipeline)
			{
				list.BindGraphicsPipeline(pipeline);
				list.BindDescriptorTable(BindlessSpace, *pass.Bindless);
				list.BindDescriptorTable(0, *vertexTable);
			};

			for (const auto& region : pass.Regions)
			{
				if (translucentBound)
				{
					bindPipeline(*program.Pipeline);
					translucentBound = false;
				}

				const auto& r = region.Rect;
				list.SetViewport({ float(r[0]), float(r[1]), float(r[2]), float(r[3]), 0.0f, 1.0f });
				list.SetScissor({ std::int32_t(r[0]), std::int32_t(r[1]), r[2], r[3] });
				auto constants = region.Constants;
				constants.Mode = 1;

				list.PushConstants(S::ShaderStageMask::Vertex | S::ShaderStageMask::Fragment, 0, std::as_bytes(std::span(&constants, 1)));
				list.Draw(3);
				constants.Mode = 0;
				list.PushConstants(S::ShaderStageMask::Vertex | S::ShaderStageMask::Fragment, 0, std::as_bytes(std::span(&constants, 1)));

				for (std::size_t i = region.FirstCall; i < region.FirstCall + region.CallCount; ++i)
				{
					const auto& call = calls[i];

					if (!translucentBound && i >= region.FirstCall + region.OpaqueCalls)
					{
						bindPipeline(*program.TranslucentPipeline);
						list.PushConstants(
							S::ShaderStageMask::Vertex | S::ShaderStageMask::Fragment, 0, std::as_bytes(std::span(&constants, 1)));
						translucentBound = true;
					}

					if (call.VertexPage != boundPage)
					{
						bindVertices(call.VertexPage);
					}

					if (call.IndexPage != boundIndexPage)
					{
						list.BindIndexBuffer(c.Get(pass.Pages(call.IndexPage)), 0, S::IndexType::Uint32);
						boundIndexPage = call.IndexPage;
					}

					list.DrawIndexed(call.IndexCount, 1, call.FirstIndex, call.VertexOffset, call.Draw);
				}

				if (region.OverlayCount > 0 && program.OverlayPipeline)
				{
					bindPipeline(
						region.OverlayDepth && program.OverlayDepthPipeline ? *program.OverlayDepthPipeline : *program.OverlayPipeline);
					translucentBound = true; // The next region binds the opaque pipeline again.
					constants.Mode = ModeOverlay;
					list.PushConstants(
						S::ShaderStageMask::Vertex | S::ShaderStageMask::Fragment, 0, std::as_bytes(std::span(&constants, 1)));
					list.Draw(static_cast<std::uint32_t>(region.OverlayCount * 6), 1, 0, static_cast<std::uint32_t>(region.FirstOverlay));
				}
			}

			list.EndRendering();
		}

		// The viewport's pass: its draw buffer, a transient depth and the regions drawn into texture.
		void AddViewportPass(R::RenderGraph& graph, const SceneViewports::Program& program, S::DescriptorTable& bindlessTable,
			const SceneViewportDesc& desc, bool initialized, R::GraphTexture texture, const R::GeometryGraphResources& pages,
			ViewportBatch batch)
		{
			// A dummy record keeps the draw buffer non-empty for clear-only scenes.
			if (batch.Draws.empty())
			{
				batch.Draws.push_back({});
			}

			const auto name = desc.DebugName;
			const auto drawBuffer = graph.CreateUpload(std::as_bytes(std::span(batch.Draws)), name + " draws", S::BufferUsage::Storage, 16);

			if (batch.Overlays.empty())
			{
				batch.Overlays.push_back({}); // Keeps the overlay buffer non-empty.
			}

			const auto overlayBuffer =
				graph.CreateUpload(std::as_bytes(std::span(batch.Overlays)), name + " overlay", S::BufferUsage::Storage, 16);
			batch.Studio.resize(std::max<std::size_t>(batch.Studio.size(), 1));
			const auto studioBuffer = graph.CreateUpload(std::as_bytes(std::span(batch.Studio)), name + " studio", S::BufferUsage::Storage, 16);
			S::TextureDesc depthDesc;
			depthDesc.Extent = { desc.Width, desc.Height, 1 };
			depthDesc.PixelFormat = S::Format::D32Float;
			depthDesc.Usage = S::TextureUsage::DepthStencilAttachment;
			depthDesc.DebugName = "Scene viewport depth";
			const auto depth = graph.CreateTexture(depthDesc);
			const bool whole = batch.Regions.front().Rect == std::array<std::uint32_t, 4>{ 0, 0, desc.Width, desc.Height };
			const bool load = initialized && !whole;
			auto lookup = CollectPages(batch.Calls, pages, drawBuffer);
			std::vector<R::GraphBuffer> pageBuffers;

			for (const auto& [index, buffer] : lookup.Map)
			{
				pageBuffers.push_back(buffer);
			}

			ViewportPass pass{ program, name, texture, depth, drawBuffer, overlayBuffer, studioBuffer, std::move(batch.Regions), std::move(batch.Calls),
				std::move(lookup), load, desc.Width, desc.Height, &bindlessTable };
			graph.AddPass(
				name, S::QueueType::Graphics,
				[&](R::RenderGraphBuilder& b)
				{
					if (load)
					{
						b.ReadWrite(texture, S::ResourceState::ColorAttachment);
					}
					else
					{
						b.Write(texture, S::ResourceState::ColorAttachment);
					}

					b.Write(depth, S::ResourceState::DepthStencilWrite);
					b.Read(drawBuffer, S::ResourceState::ShaderRead);
					b.Read(overlayBuffer, S::ResourceState::ShaderRead);
					b.Read(studioBuffer, S::ResourceState::ShaderRead);

					for (const auto buffer : pageBuffers)
					{
						b.Read(buffer, S::ResourceState::ShaderRead);
					}
				},
				[pass = std::move(pass)](R::RenderCommandContext& c)
				{
					DrawRegions(c, pass);
				});
		}

	} // namespace

	std::vector<R::GraphTexture> SceneViewports::Record(R::RenderGraph& graph, const R::GeometryHeap& geometry,
		const R::GeometryGraphResources& pages, const R::AssetResidencyService& residency, const Program& program,
		S::DescriptorTable& bindlessTable, std::uint32_t materialLinear, std::uint32_t materialPoint)
	{
		std::vector<R::GraphTexture> textures;
		lastItems = 0;

		if (!program.Pipeline || !program.Layout)
		{
			return textures;
		}

		const SceneItemSource source{ geometry, pages, residency, resolver, materialLinear, materialPoint };
		const auto resident = [&](const SceneViewportItem& item)
		{
			return source.Resident(item);
		};

		for (auto& slot : viewports)
		{
			auto& viewport = *slot;
			viewport.Recorded = 0;
			viewport.Written = false;

			if (!viewport.Texture)
			{
				continue;
			}

			const auto texture =
				graph.ImportTexture(*viewport.Texture, viewport.Initialized ? S::ResourceState::ShaderRead : S::ResourceState::Undefined);
			graph.Export(texture, S::ResourceState::ShaderRead);
			textures.push_back(texture);
			// Scenes are drawn in order up to the first one still waiting for residency.
			ViewportBatch batch;

			for (const auto& [scene, materials, studio] : viewport.Queue)
			{
				if (!std::all_of(scene.Items.begin(), scene.Items.end(), resident) ||
					!std::all_of(materials.begin(), materials.end(), [&source](const MaterialDesc& material) { return source.Resident(material); }))
				{
					break;
				}

				lastItems += AddScene(batch, scene, materials, studio, source, program.TranslucentPipeline != nullptr);
				++viewport.Recorded;
			}

			if (batch.Regions.empty())
			{
				if (viewport.Initialized)
				{
					RecordReadback(graph, viewport, texture);
					continue;
				}

				// Never drawn: clear it so the UI samples transparent black, not undefined texels.
				batch.Regions.push_back({ { 0, 0, viewport.Desc.Width, viewport.Desc.Height }, {}, 0, 0, 0 });
			}

			viewport.Written = true;
			AddViewportPass(graph, program, bindlessTable, viewport.Desc, viewport.Initialized, texture, pages, std::move(batch));
			RecordReadback(graph, viewport, texture);
		}

		return textures;
	}

	void SceneViewports::RecordOverlay(R::RenderGraph& graph, R::GraphTexture target, std::uint32_t width, std::uint32_t height,
		const SceneOverlay& overlay, const std::array<float, 16>& viewProjection, S::GraphicsPipeline& pipeline, S::PipelineLayout& layout,
		S::DescriptorTable& bindlessTable, bool encodeSrgb)
	{
		std::vector<OverlayRecord> records;
		BuildOverlayRecords(overlay, viewProjection, records);

		if (records.empty() || width == 0 || height == 0)
		{
			return;
		}

		const auto count = static_cast<std::uint32_t>(records.size());
		const auto buffer = graph.CreateUpload(std::as_bytes(std::span(records)), "Scene overlay", S::BufferUsage::Storage, 16);
		GpuConstants constants{};
		constants.Mode = ModeOverlay;
		constants.ViewWidth = static_cast<float>(width);
		constants.ViewHeight = static_cast<float>(height);
		constants.OutputFlags = encodeSrgb ? 1u : 0u;
		graph.AddPass(
			"Scene overlay", S::QueueType::Graphics,
			[&](R::RenderGraphBuilder& b)
			{
				b.ReadWrite(target, S::ResourceState::ColorAttachment);
				b.Read(buffer, S::ResourceState::ShaderRead);
			},
			[=, &pipeline, &layout, &bindlessTable](R::RenderCommandContext& c)
			{
				S::TextureViewDesc colorView;
				colorView.PixelFormat = S::Format::RGBA8Unorm;
				std::array<S::RenderingAttachmentDesc, 1> colors{};
				colors[0].View = &c.CreateView(target, colorView);
				colors[0].Load = S::LoadOp::Load;
				auto& list = c.Commands();
				list.BeginRendering({ colors, nullptr, { width, height } });
				list.BindGraphicsPipeline(pipeline);
				list.BindDescriptorTable(BindlessSpace, bindlessTable);
				auto table = c.CreateDescriptorTable({ &layout, 0, 0, "Scene overlay" });

				if (!table)
				{
					throw std::runtime_error("Scene overlay descriptor table could not be created");
				}

				// The mesh bindings are unused in overlay mode; the records fill them.
				const std::array<S::DescriptorWrite, 4> writes{ BufferWrite(c, DrawsBinding, buffer),
					BufferWrite(c, VerticesBinding, buffer), BufferWrite(c, OverlaysBinding, buffer), BufferWrite(c, StudioBinding, buffer) };
				table->WriteIfChanged(writes);
				list.BindDescriptorTable(0, static_cast<S::DescriptorTable&>(c.Retain(std::move(table))));
				list.SetViewport({ 0.0f, 0.0f, float(width), float(height), 0.0f, 1.0f });
				list.SetScissor({ 0, 0, width, height });
				list.PushConstants(S::ShaderStageMask::Vertex | S::ShaderStageMask::Fragment, 0, std::as_bytes(std::span(&constants, 1)));
				list.Draw(count * 6);
				list.EndRendering();
			});
	}

	void SceneViewports::RecordReadback(R::RenderGraph& graph, Viewport& viewport, R::GraphTexture texture)
	{
		if (!viewport.ReadbackAfter || viewport.Recorded < *viewport.ReadbackAfter || viewport.Readback ||
			!(viewport.Initialized || viewport.Written))
		{
			return;
		}

		viewport.Readback = R::AddTextureReadback(
			graph, viewport.Desc.DebugName + " readback", texture, { 0, {}, {}, { viewport.Desc.Width, viewport.Desc.Height, 1 } });
		viewport.ReadbackAfterBefore = viewport.ReadbackAfter;
		viewport.ReadbackAfter.reset();
	}

	void SceneViewports::CommitFrame()
	{
		for (auto& viewport : viewports)
		{
			if (viewport->ReadbackAfter)
			{
				*viewport->ReadbackAfter -= std::min(*viewport->ReadbackAfter, viewport->Recorded);
			}

			viewport->ReadbackSubmitted = viewport->Readback.has_value();
			viewport->ReadbackAfterBefore.reset();
			drawn += viewport->Recorded;
			viewport->Queue.erase(viewport->Queue.begin(), viewport->Queue.begin() + std::ptrdiff_t(viewport->Recorded));
			viewport->Initialized = viewport->Initialized || viewport->Written;
			viewport->Recorded = 0;
			viewport->Written = false;
		}
	}

	void SceneViewports::RetireAfter(const S::TimelinePoint& completion)
	{
		if (staging)
		{
			// The bindless table is the owner's: released when staging ends.
			stagedCompletion = completion;
			return;
		}

		RetireNow(completion);
	}

	void SceneViewports::RetireNow(const S::TimelinePoint& completion)
	{
		for (auto& entry : retired)
		{
			if (entry->Pending)
			{
				entry->LastUse = completion;
				entry->Pending = false;
				bindless.Release(entry->Handle, completion);
			}
		}
	}

	void SceneViewports::AbortFrame()
	{
		for (auto& viewport : viewports)
		{
			if (viewport->Readback && !viewport->ReadbackSubmitted)
			{
				viewport->Readback.reset();
				viewport->ReadbackAfter = viewport->ReadbackAfterBefore;
			}

			viewport->ReadbackAfterBefore.reset();
			viewport->Recorded = 0;
			viewport->Written = false;
		}
	}

	void SceneViewports::Collect()
	{
		if (staging)
		{
			return;
		}

		std::erase_if(retired,
			[](const std::unique_ptr<Retired>& entry)
			{
				return !entry->Pending &&
					(!entry->LastUse.Semaphore || entry->LastUse.Semaphore->GetCompletedValue() >= entry->LastUse.Value);
			});
	}

	void SceneViewports::SetStaging(bool value)
	{
		if (value == staging)
		{
			return;
		}

		if (value)
		{
			Publish();
			staging = true;
			return;
		}

		staging = false;
		ApplyStaged();
	}

	void SceneViewports::Publish()
	{
		for (auto& viewport : viewports)
		{
			viewport->PublishedIdle = viewport->Queue.empty();
		}

		publishedStats = CountStats();
	}

	void SceneViewports::ApplyStaged()
	{
		if (stagedCompletion)
		{
			RetireNow(*stagedCompletion);
			stagedCompletion.reset();
		}

		for (auto& viewport : viewports)
		{
			if (viewport->StagedReadback)
			{
				// Asked again meanwhile: what the frame read back is stale.
				viewport->Pixels.clear();
				viewport->PixelsReady = false;
				viewport->ReadbackAfter = viewport->Queue.size() + *viewport->StagedReadback;
				viewport->StagedReadback.reset();
			}
			else if (viewport->PixelsReady)
			{
				viewport->OwnerPixels = std::move(viewport->Pixels);
				viewport->Pixels = {};
				viewport->OwnerReady = true;
				viewport->PixelsReady = false;
			}

			std::move(viewport->Staged.begin(), viewport->Staged.end(), std::back_inserter(viewport->Queue));
			viewport->Staged.clear();
		}

		for (const auto& [handle, lastUse] : stagedDestroys)
		{
			auto& viewport = *viewports[handle.Index];

			if (viewport.Texture && viewport.Generation == handle.Generation)
			{
				DestroyNow(viewport, lastUse);
			}
		}

		stagedDestroys.clear();
		auto creates = std::move(pendingCreates);
		pendingCreates.clear();

		for (auto& pending : creates)
		{
			while (viewports.size() <= pending.Handle.Index)
			{
				viewports.push_back(std::make_unique<Viewport>());
			}

			auto& slot = viewports[pending.Handle.Index];
			slot->Generation = pending.Handle.Generation; // Used up even when it fails or was cancelled.

			if (pending.Cancelled)
			{
				continue;
			}

			try
			{
				auto viewport = MakeViewport(pending.Desc);
				viewport->Generation = pending.Handle.Generation;
				viewport->Queue = std::move(pending.Draws);
				viewport->ReadbackAfter = pending.ReadbackAfter;
				slot = std::move(viewport);
			}
			catch (const std::exception& error)
			{
				Logging::Write(Logging::Level::Error, std::string("[Render] Scene viewport created during a frame failed: ") + error.what());
			}
		}

		Publish();
	}

	void SceneViewports::Drain()
	{
		if (staging)
		{
			staging = false;
			ApplyStaged();
		}

		for (const auto& entry : retired)
		{
			if (entry->Pending)
			{
				// Draining follows a device idle: nothing in flight uses it any more.
				entry->Pending = false;
				bindless.Release(entry->Handle);
			}
			else if (entry->LastUse.Semaphore)
			{
				entry->LastUse.Semaphore->Wait(entry->LastUse.Value);
			}
		}

		Collect();
	}

} // namespace Engine

#include "Engine/Systems/Renderer/Runtime/FrameRendererImpl.h"

namespace Engine
{

	using namespace FrameRendererDetail;

	namespace
	{

		using Vector = std::array<float, 3>;

		Vector Cross(const Vector& a, const Vector& b)
		{
			return { a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0] };
		}

		float Dot(const Vector& a, const Vector& b)
		{
			return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
		}

		Vector Scaled(const Vector& v, float scale)
		{
			return { v[0] * scale, v[1] * scale, v[2] * scale };
		}

		// The view of a live camera, as the renderer's own cameras describe theirs.
		RenderCamera ToRenderCamera(const LiveViewCamera& camera, float aspect)
		{
			RenderCamera view;
			const Vector forward = camera.Direction;
			Vector right = Cross(forward, camera.Up);

			if (Dot(right, right) < 1.0e-8f)
			{
				// Straight along Up: any side will do.
				right = Cross(forward, std::abs(forward[1]) < 0.9f ? Vector{ 0, 1, 0 } : Vector{ 0, 0, -1 });
			}

			right = Scaled(right, 1.0f / std::sqrt(Dot(right, right)));
			const Vector up = Cross(right, forward);
			const Vector& p = camera.Position;
			view.View = { right[0], right[1], right[2], -Dot(right, p), up[0], up[1], up[2], -Dot(up, p), -forward[0], -forward[1], -forward[2],
				Dot(forward, p), 0, 0, 0, 1 };
			const float f = 1.0f / std::tan(camera.VerticalFov * 0.5f);
			view.Projection = { f / aspect, 0, 0, 0, 0, f, 0, 0, 0, 0, 0, camera.Near, 0, 0, -1, 0 };
			view.Position = p;
			view.Forward = forward;
			view.Right = right;
			view.Up = up;
			view.VerticalFov = camera.VerticalFov;
			view.Aspect = aspect;
			view.Near = camera.Near;
			view.Far = camera.Far;
			return view;
		}

		// LiveViewResolve.slang.
		struct ResolveConstants
		{
			std::uint32_t SourceSize[2];
			std::uint32_t OutputSize[2];
			std::uint32_t Factor;
			std::uint32_t Decode;
		};

		// The frame's shadow settings for a small extra view: fewer maps in a smaller atlas.
		R::ShadowSettings LiveShadowSettings(const R::ShadowSettings& frame, std::uint32_t resolution)
		{
			R::ShadowSettings settings = frame;
			settings.CascadeResolution = resolution;
			settings.AtlasSize = resolution * 2;
			settings.MinTile = 128;
			settings.Cascades.Count = std::min(settings.Cascades.Count, 3u);
			settings.SpotResolution = std::max(resolution / 4, 128u);
			settings.PointResolution = 128;
			settings.MaxSpotShadows = std::min(settings.MaxSpotShadows, 4u);
			settings.MaxPointShadows = std::min(settings.MaxPointShadows, 1u);
			return settings;
		}

	} // namespace

	void FrameRenderer::Impl::ImportLiveViews(R::RenderGraph& graph)
	{
		frameLiveTextures.clear();
		frameLiveSource.reset();

		for (auto* picture : liveViews->GetShown())
		{
			frameLiveTextures.push_back(graph.ImportTexture(*picture->Texture, ResourceState::ShaderRead));
		}
	}

	void FrameRenderer::Impl::EnsureLiveVisibility()
	{
		if (liveVisibility)
		{
			return;
		}

		R::GpuVisibilityDesc visibilityDesc;
		visibilityDesc.CullPipeline = visibilityProgram.Pipeline.get();
		visibilityDesc.Layout = visibilityProgram.Layout.get();
		visibilityDesc.Space = visibilityProgram.Space;
		visibilityDesc.MaxObjects = desc.MaxObjects;
		visibilityDesc.MaxMaterialSets = desc.MaxMaterials;
		visibilityDesc.MaterialBinCapacities = R::ForwardPlusRenderer::VisibilityBinCapacities(desc.MaxObjects, 4096);
		visibilityDesc.IndexPageSlots = visibilitySlots;
		visibilityDesc.DebugName = "Live view visibility";
		auto view = std::make_unique<R::GpuVisibility>(device, visibilityDesc);
		visibilityDesc.MaterialBinCapacities = R::ShadowRenderer::VisibilityBinCapacities(desc.MaxObjects, 4096);
		visibilityDesc.DebugName = "Live view shadow visibility";
		auto shadow = std::make_unique<R::GpuVisibility>(device, visibilityDesc);

		for (const auto& [set, parameters] : routes)
		{
			R::ForwardPlusRenderer::RouteMaterial(*view, set, parameters);
			R::ShadowRenderer::RouteMaterial(*shadow, set, parameters);
		}

		liveVisibility = std::move(view);
		liveShadowVisibility = std::move(shadow);
	}

	bool FrameRenderer::Impl::RecordLiveView(const SceneInputs& in)
	{
		auto& graph = in.Graph;
		const auto& settings = in.Settings;
		auto& job = *liveViews->GetJob();
		auto& output = *job.Output;
		const std::uint32_t width = output.Width * job.Desc.Supersample;
		const std::uint32_t height = output.Height * job.Desc.Supersample;
		const RenderCamera camera = ToRenderCamera(job.Camera, float(output.Width) / float(output.Height));
		const auto viewProjection = R::MultiplyRowMajor(camera.Projection, camera.View);
		EnsureLiveVisibility();

		// Shadow maps of its own: the main view's cascades are fitted to its camera, and a path
		// traced frame has none.
		std::optional<R::ShadowGraphResources> shadowMaps;

		if (job.ShadowsOn && !in.Input.ShadowCasters.empty())
		{
			const auto shadowSettings = LiveShadowSettings(settings.Shadow, job.Desc.ShadowResolution);

			if (!liveAtlas || liveAtlas->GetAtlasSize() != shadowSettings.AtlasSize)
			{
				liveAtlas = std::make_unique<R::ShadowAtlasAllocator>(shadowSettings.AtlasSize, shadowSettings.MinTile);
			}

			std::vector<R::ShadowCasterDesc> casters(in.Input.ShadowCasters.begin(), in.Input.ShadowCasters.end());

			for (auto& caster : casters)
			{
				caster.Resolution = 0; // A light's own resolution is meant for the main atlas.
			}

			R::Shadows::ShadowCamera shadowCamera;
			shadowCamera.View = camera.View;
			shadowCamera.VerticalFov = camera.VerticalFov;
			shadowCamera.Aspect = camera.Aspect;
			shadowCamera.Near = camera.Near;
			auto plan = R::PlanShadows(shadowSettings, shadowCamera, casters, *liveAtlas);

			if (!plan.Draws.empty())
			{
				for (auto& draw : plan.Draws)
				{
					draw.Visibility.Flags |= std::uint32_t(R::GpuViewFlags::ResetLodHistory); // The views take turns.
				}

				R::ShadowFrame shadowFrame;
				shadowFrame.Scene = &in.Scene;
				shadowFrame.Geometry = &in.Geometry;
				shadowFrame.Visibility = liveShadowVisibility.get();
				shadowFrame.PageSlots = in.ShadowSlots;
				shadowFrame.Materials = &in.Materials;
				shadowFrame.Bindless = &bindless->GetTable();
				shadowFrame.Plan = &plan;
				shadowFrame.ZeroUnusedCommands = R::NeedsZeroedCommands(drawPath);
				shadowMaps = shadows->Record(graph, shadowFrame);
			}
		}

		auto targets = CreateForwardTargets(graph, width, height, "Live view ");
		targets.Outputs = R::ForwardPlusOutputs::Color;

		if (!forward->SupportsLean(targets.Outputs))
		{
			targets.Outputs = R::ForwardPlusOutputs::All;
		}

		const auto [rayRight, rayUp] = SkyRays(camera);
		RecordSky(graph, settings, targets, rayRight, rayUp, camera.Forward, width, height, "Live view sky");

		R::RenderViewDesc viewDesc;
		viewDesc.ViewProjection = viewProjection;
		viewDesc.CameraPosition = camera.Position;
		viewDesc.LodScale = LodScale(camera, output.Height); // The picture's texels, not the samples in them.
		viewDesc.Flags = std::uint32_t(R::GpuViewFlags::ResetLodHistory);
		R::VisibilityFrameDesc visibilityFrame;
		visibilityFrame.View = R::BuildGpuViewRecord(viewDesc);
		visibilityFrame.View.Flags |= R::ExcludeViewGroups(job.Desc.HiddenViewGroups);
		const auto& f = camera.Forward;
		const std::array<float, 4> farPlane{ -f[0], -f[1], -f[2], Dot(f, camera.Position) + camera.Far };

		for (int c = 0; c < 4; ++c)
		{
			visibilityFrame.View.FrustumPlanes[4 * 4 + c] = farPlane[static_cast<std::size_t>(c)];
		}

		visibilityFrame.IndexPages = in.IndexPages;
		visibilityFrame.ReadStats = false;
		visibilityFrame.ZeroUnusedCommands = R::NeedsZeroedCommands(drawPath);
		visibilityFrame.Empty = scene->GetStats().LiveObjects == 0;
		const auto visible = liveVisibility->Record(graph, in.Scene, in.Geometry, visibilityFrame);

		R::ClusterGridDesc grid = frameLiveSource->Grid;
		grid.ViewportWidth = width;
		grid.ViewportHeight = height;
		grid.Near = camera.Near;
		grid.Far = std::max(settings.ClusterFar, camera.Near * 2.0f);
		R::ClusterView clusterView;
		clusterView.View = camera.View;
		clusterView.Projection = camera.Projection;
		const auto viewClusters = in.Lights.LocalCount == 0 ? clusters->RecordEmpty(graph, in.Lights, grid, clusterView)
															: clusters->Record(graph, in.Lights, grid, clusterView);

		R::ForwardPlusFrame frame = frameLiveSource->Forward;
		// Feature geometry is culled for the main view, except what views through portals draw too.
		std::erase_if(frame.External,
			[](const R::ExternalGeometryDraws& draws)
			{
				return !draws.InPortals;
			});

		for (auto& draws : frame.External)
		{
			draws.Passes &= RenderGeometryPassBit(RenderGeometryPass::Opaque) | RenderGeometryPassBit(RenderGeometryPass::Transparent);
		}

		// The main view's features and occlusion (its camera, depth and history).
		frame.BeforeOpaque = {};
		frame.AfterOpaque = {};
		frame.BeforeTransparent = {};
		frame.BeforeTransparentLayers = {};
		frame.LateVisibility = {};
		frame.TransparentVisibility = nullptr;
		frame.Visibility = &visible;
		frame.Clusters = &viewClusters;
		frame.Shadows = shadowMaps ? &*shadowMaps : nullptr;
		frame.View.ViewProjection = viewProjection;
		frame.View.PreviousViewProjection = viewProjection;
		frame.View.Jitter = { 0.0f, 0.0f };
		frame.View.CameraPosition = camera.Position;
		frame.View.CameraForward = camera.Forward;
		frame.View.DebugMode = R::ForwardPlusDebugMode::None;
		frame.Opaque = true;
		frame.Transparent = settings.Transparent && job.Desc.Transparent;
		frame.DepthPrepass = frame.External.empty();
		frame.DeferLocalLights = false;
		frame.Scissor.reset();
		frame.DebugName = "Live view Forward+";
		forward->Record(graph, frame, targets);

		// Exposure (the view's own, adapting over the time since its last picture), bloom, grading
		// and tone mapping: what a broadcast camera sends.
		const auto encoded = CreateTarget(graph, width, height, "Live view ", S::Format::RGBA8Unorm,
			S::TextureUsage::Storage | S::TextureUsage::ColorAttachment | S::TextureUsage::Sampled, "frame");

		if (job.Cut || *job.LastTime < 0.0)
		{
			job.Post->ResetExposureHistory();
		}

		R::PostProcessFrame postFrame;
		postFrame.Source = targets.Color;
		postFrame.Output = encoded;
		postFrame.Settings = settings.Post;
		postFrame.Settings.Exposure.Compensation += job.Desc.ExposureCompensation;
		postFrame.Settings.Output.Encoding = R::OutputEncoding::Srgb;
		postFrame.Settings.Output.Dither = true; // Averaged out by the resolve, and with it the 8 bits' steps.
		postFrame.DeltaTime = *job.LastTime < 0.0 ? 0.0f : static_cast<float>(std::clamp(featureTime - *job.LastTime, 0.0, 1.0));
		job.Post->Record(graph, postFrame);
		*job.LastTime = featureTime;
		graph.OnAbandoned(
			[post = job.Post, last = job.LastTime]
			{
				post->ResetExposureHistory(); // It may never have been written.
				*last = -1.0;
			});

		// The picture and its mips.
		RenderFeatureContext context(
			graph, RenderFeatureStage::AfterPostProcess, in.FeatureView, settings, encoded, targets.Depth, FeatureServices());
		std::vector<R::GraphTexture> mips;
		auto source = encoded;
		std::uint32_t sourceWidth = width;
		std::uint32_t sourceHeight = height;

		for (std::uint32_t mip = 0; mip < output.Mips; ++mip)
		{
			const std::uint32_t mipWidth = std::max(output.Width >> mip, 1u);
			const std::uint32_t mipHeight = std::max(output.Height >> mip, 1u);
			const auto level = CreateTarget(graph, mipWidth, mipHeight, "Live view ", S::Format::RGBA16Float,
				S::TextureUsage::Storage | S::TextureUsage::Sampled | S::TextureUsage::TransferSource, "picture");
			ResolveConstants constants{ { sourceWidth, sourceHeight }, { mipWidth, mipHeight }, mip == 0 ? job.Desc.Supersample : 2u,
				mip == 0 ? 1u : 0u };
			context.Compute("LiveViewResolve").Texture("Source", source).Storage("Output", level).Constants(constants).Dispatch(mipWidth, mipHeight);
			mips.push_back(level);
			source = level;
			sourceWidth = mipWidth;
			sourceHeight = mipHeight;
		}

		// Written over in one copy at the very end: everything before read the last picture.
		R::GraphTexture picture{};
		bool imported = false;

		for (std::size_t i = 0; i < liveViews->GetShown().size(); ++i)
		{
			if (liveViews->GetShown()[i] == &output)
			{
				picture = frameLiveTextures[i];
				imported = true;
			}
		}

		if (!imported)
		{
			picture = graph.ImportTexture(*output.Texture, output.Written ? ResourceState::ShaderRead : ResourceState::Undefined);
		}

		graph.AddPass(
			"Live view picture", S::QueueType::Graphics,
			[&](R::RenderGraphBuilder& b)
			{
				for (const auto level : mips)
				{
					b.Read(level, ResourceState::CopySource);
				}

				b.Write(picture, ResourceState::CopyDestination);
			},
			[mips, picture, size = std::array<std::uint32_t, 2>{ output.Width, output.Height }](R::RenderCommandContext& c)
			{
				for (std::uint32_t mip = 0; mip < mips.size(); ++mip)
				{
					S::TextureCopyRegion region;
					region.Destination.MipLevel = mip;
					region.Extent = { std::max(size[0] >> mip, 1u), std::max(size[1] >> mip, 1u), 1 };
					c.Commands().CopyTexture(c.Get(mips[mip]), c.Get(picture), region);
				}
			});
		graph.Export(picture, ResourceState::ShaderRead);
		in.Stats.LiveViews = 1;
		return true;
	}

} // namespace Engine

#include "Engine/Systems/Renderer/Runtime/FrameRendererImpl.h"

namespace Engine
{

	using namespace FrameRendererDetail;

	namespace
	{

		// Features that draw into the geometry passes prepare once per frame, after the
		// shadow plan (they cull against its tiles) and before any geometry pass.
		struct GeometryShared
		{
			RenderFeatureView View;
			RenderFeatureContext::Services Services;
		};

		bool OccludesGeometry(const std::shared_ptr<RenderFeature>& feature)
		{
			return feature && feature->Enabled && (feature->GetGeometryPasses() & RenderGeometryAllPasses) != 0 && feature->UsesOcclusion();
		}

		bool CopiesScene(const R::ExternalGeometryDraws& draws)
		{
			return draws.SceneCopy && (draws.Passes & RenderGeometryPassBit(RenderGeometryPass::Transparent)) != 0;
		}

	} // namespace

	RenderFeatureContext::Services FrameRenderer::Impl::FeatureServices()
	{
		RenderFeatureContext::Services services;
		services.Tables = &featureTableCache;
		services.LoadCompute = [this](std::string_view name) -> const RuntimeComputeProgram&
		{
			auto& slot = featurePrograms[std::string(name)];

			if (!slot)
			{
				slot = std::make_unique<RuntimeComputeProgram>(shaders.LoadCompute(name));
			}

			return *slot;
		};
		services.GetSampler = [this](std::string_view kind) -> S::Sampler&
		{
			if (kind == "LinearRepeat")
			{
				return *linearRepeat;
			}

			if (kind == "PointClamp")
			{
				return *presentSampler;
			}

			return *linearClamp;
		};
		services.Device = &device;
		services.GetGeometryPipeline = [this](std::string_view name, RenderGeometryPass pass, bool prepassed,
										   const RenderGeometryState& state, S::SampleCount samples, R::ForwardPlusOutputs outputs, bool defer)
		{
			return GetGeometryPipeline(name, pass, prepassed, state, samples, outputs, defer);
		};
		services.OverrideConstants = overrideConstants;
		return services;
	}

	void FrameRenderer::Impl::PrepareFeatureGeometry(const SceneInputs& in, FeatureGeometry& geometry)
	{
		using Clock = std::chrono::steady_clock;
		auto& graph = in.Graph;
		const auto& settings = in.Settings;
		const auto& featureView = in.FeatureView;
		auto& stats = in.Stats;
		const auto& features = in.Features;
		geometry.Prepared = true;
		auto services = FeatureServices();
		services.ShadowViews = geometry.ShadowViews;
		RenderFeatureContext context(graph, RenderFeatureStage::BeforeTemporal, featureView, settings, {}, {}, services);
		services.ShadowViews = {};
		const auto shared = std::make_shared<const GeometryShared>(GeometryShared{ featureView, std::move(services) });

		for (const auto& feature : features)
		{
			const auto passes = feature && feature->Enabled ? feature->GetGeometryPasses() & RenderGeometryAllPasses : 0u;

			if (passes == 0)
			{
				continue;
			}

			try
			{
				const auto featureStart = Clock::now();
				auto resources = feature->PrepareGeometry(context);
				stats.FeaturePhases.push_back({ std::string(feature->GetName()) + ": geometry",
					std::chrono::duration<double, std::milli>(Clock::now() - featureStart).count() });
				R::ExternalGeometryDraws draws;
				draws.Passes = passes;
				draws.Buffers = std::move(resources.Buffers);
				draws.IndirectBuffers = std::move(resources.IndirectBuffers);
				draws.IndexBuffers = std::move(resources.IndexBuffers);
				draws.Textures = std::move(resources.Textures);
				draws.SceneCopy = resources.SceneCopy;
				draws.StaticShadow = resources.StaticShadow;
				draws.ShadowGeneration = resources.ShadowGeneration;
				draws.ShadowBounds = resources.ShadowBounds;
				draws.InPortals = feature->DrawsInPortals();
				draws.Draw = [feature, shared, passes](R::ExternalDrawContext& draw)
				{
					if (!feature->Enabled)
					{
						return;
					}

					// Only depth this feature wrote itself counts as prepassed.
					auto local = draw;
					local.DepthPrepassed = draw.DepthPrepassed && (passes & RenderGeometryPassBit(RenderGeometryPass::DepthPrepass)) != 0;
					RenderFeatureDrawContext drawContext(local, shared->View, shared->Services);

					try
					{
						feature->DrawGeometry(drawContext);
					}
					catch (const std::exception& error)
					{
						feature->Enabled = false;
						std::cerr << "[Render] Feature '" << feature->GetName() << "' disabled: " << error.what() << '\n';
					}
				};
				geometry.Draws.push_back(std::move(draws));
			}
			catch (const std::exception& error)
			{
				feature->Enabled = false;
				std::cerr << "[Render] Feature '" << feature->GetName() << "' disabled: " << error.what() << '\n';
			}
		}
	}

	void FrameRenderer::Impl::RecordShadows(const SceneInputs& in, FeatureGeometry& geometry, ScenePasses& out)
	{
		auto& I = *this;
		auto& graph = in.Graph;
		const auto& settings = in.Settings;
		const auto& input = in.Input;
		const auto& camera = input.Camera;
		auto& stats = in.Stats;

		if (settings.Shadows && !input.ShadowCasters.empty())
		{
			if (!I.atlas || I.atlasSize != settings.Shadow.AtlasSize || I.atlasMinTile != settings.Shadow.MinTile)
			{
				I.atlas = std::make_unique<R::ShadowAtlasAllocator>(settings.Shadow.AtlasSize, settings.Shadow.MinTile);
				I.atlasSize = settings.Shadow.AtlasSize;
				I.atlasMinTile = settings.Shadow.MinTile;
			}

			R::Shadows::ShadowCamera shadowCamera;
			shadowCamera.View = camera.View;
			shadowCamera.VerticalFov = camera.VerticalFov;
			shadowCamera.Aspect = camera.Aspect;
			shadowCamera.Near = camera.Near;
			const auto plan = std::make_shared<R::ShadowPlan>(R::PlanShadows(settings.Shadow, shadowCamera, input.ShadowCasters, *I.atlas));

			if (!plan->Draws.empty())
			{
				R::ShadowFrame shadowFrame;
				shadowFrame.Scene = &in.Scene;
				shadowFrame.Geometry = &in.Geometry;
				shadowFrame.Visibility = I.shadowVisibility.get();
				shadowFrame.PageSlots = in.ShadowSlots;
				shadowFrame.Materials = &in.Materials;
				shadowFrame.Bindless = &I.bindless->GetTable();
				shadowFrame.Plan = plan.get();
				shadowFrame.ZeroUnusedCommands = R::NeedsZeroedCommands(I.drawPath);
				std::optional<R::GraphTexture> cachedAtlas;

				if (settings.ShadowCascadeCache && I.shadows->SupportsPersistentAtlas())
				{
					cachedAtlas = I.PlanShadowCache(graph, *plan, shadowFrame, camera, input.ShadowCasters, settings);
				}
				else
				{
					I.shadowCache.clear();
				}

				for (std::size_t v = 0; v < plan->Draws.size(); ++v)
				{
					RenderFeatureShadowView view;
					view.Index = static_cast<std::uint32_t>(v);
					std::copy(std::begin(plan->Draws[v].View.ViewProjection), std::end(plan->Draws[v].View.ViewProjection),
						view.ViewProjection.begin());
					view.Rendered = shadowFrame.Render.empty() || shadowFrame.Render[v] != 0;
					geometry.ShadowViews.push_back(view);
				}

				PrepareFeatureGeometry(in, geometry);
				shadowFrame.External = geometry.Draws;
				I.DeferredDraws(shadowFrame.External, settings);
				I.FinishShadowRects(*plan, shadowFrame, geometry.Draws);
				I.NoteStaticShadowDraws(geometry.Draws);

				out.Shadows = I.shadows->Record(graph, shadowFrame);

				if (cachedAtlas)
				{
					graph.Export(*cachedAtlas, ResourceState::ShaderRead);
				}

				if (shadowFrame.StaticAtlas)
				{
					graph.Export(*shadowFrame.StaticAtlas, ResourceState::ShaderRead);
				}

				stats.ShadowViews = plan->Stats.Views;
				stats.ShadowViewsRendered =
					static_cast<std::uint32_t>(std::count_if(geometry.ShadowViews.begin(), geometry.ShadowViews.end(),
						[](const auto& view)
						{
							return view.Rendered;
						}));
			}
		}
	}

	R::HzbBuilder& FrameRenderer::Impl::SceneHzbBuilder()
	{
		if (!sceneHzbBuilder)
		{
			if (!hzbProgram.Pipeline)
			{
				hzbProgram = shaders.LoadCompute("HzbReduce");
			}

			R::HzbBuilderDesc hzbDesc;
			hzbDesc.ReducePipeline = hzbProgram.Pipeline.get();
			hzbDesc.Layout = hzbProgram.Layout.get();
			hzbDesc.Space = hzbProgram.Space;
			hzbDesc.DebugName = "Scene HZB";
			sceneHzbBuilder = std::make_unique<R::HzbBuilder>(hzbDesc);
		}

		return *sceneHzbBuilder;
	}

	void FrameRenderer::Impl::RecordVisibility(const SceneInputs& in, ScenePasses& out)
	{
		const auto& settings = in.Settings;
		const auto& camera = in.Input.Camera;
		R::VisibilityFrameDesc visibilityFrame;
		visibilityFrame.View = R::BuildGpuViewRecord(in.ViewDesc);
		visibilityFrame.View.Flags |= R::ExcludeViewGroups(settings.HiddenViewGroups);
		visibilityFrame.IndexPages = in.IndexPages;
		visibilityFrame.ReadStats = false;
		visibilityFrame.ZeroUnusedCommands = R::NeedsZeroedCommands(drawPath);
		visibilityFrame.Empty = scene->GetStats().LiveObjects == 0; // Nothing to cull: zeroed results.
		// Two-phase Hi-Z occlusion: the early phase here, the late one once the early set's depth
		// is down (RecordForward), and a Single cull for the transparent bin.
		// With no engine objects there is nothing to occlude: one cull, no HZB or late passes.
		out.TwoPhase = settings.Occlusion && settings.DepthPrepass && !in.MsaaTargets && scene->GetStats().LiveObjects > 0 &&
			forward->SupportsTwoPhaseOcclusion(in.Graph, in.Targets);

		// Blended materials exist (the rows already hold this frame's imports): else no transparent cull.
		out.EngineTransparent = materialTable->CountRowsWithFlags("Flags", R::StandardPbr::FlagAlphaBlend) > 0;

		if (out.TwoPhase && out.EngineTransparent && settings.Transparent)
		{
			auto transparentFrame = visibilityFrame;
			out.TransparentVisible = transparentVisibility->Record(in.Graph, in.Scene, in.Geometry, transparentFrame);
			visibilityFrame.Phase = R::VisibilityPhase::Early;
		}

		out.Visible = visibility->Record(in.Graph, in.Scene, in.Geometry, visibilityFrame);

		if (out.TwoPhase)
		{
			out.Forward.LateVisibility = [this, &in, &out, visibilityFrame](R::RenderGraph& g, R::GraphTexture depth) mutable
			{
				out.SceneHzb = SceneHzbBuilder().Record(g, depth);
				visibilityFrame.Phase = R::VisibilityPhase::Late;
				visibilityFrame.Hzb = &*out.SceneHzb;
				out.LateVisible = visibility->Record(g, in.Scene, in.Geometry, visibilityFrame);
				return &*out.LateVisible;
			};
			out.Forward.TransparentVisibility = out.TransparentVisible ? &*out.TransparentVisible : nullptr;
		}
		else
		{
			out.Forward.LateVisibility = {};
			out.Forward.TransparentVisibility = nullptr;
		}

		auto& grid = out.Grid;
		grid.ViewportWidth = in.Width;
		grid.ViewportHeight = in.Height;
		grid.TileSize = settings.ClusterTileSize;
		grid.SliceCount = settings.ClusterSlices;
		grid.Near = camera.Near;
		grid.Far = std::max(settings.ClusterFar, camera.Near * 2.0f);
		grid.MaxLightsPerCluster = settings.MaxLightsPerCluster;
		// Per-cluster bitmasks over every local light (never truncated): the masks
		// address the frame's local lights, rounded up so the size changes rarely.
		grid.LightCapacity = std::max(32u, (in.Lights.LocalCount + 255u) / 256u * 256u);
		R::ClusterView clusterView;
		clusterView.View = camera.View;
		clusterView.Projection = camera.Projection;
		out.Clusters = (in.Lights.LocalCount == 0 ? clusters->RecordEmpty(in.Graph, in.Lights, grid, clusterView) : clusters->Record(in.Graph, in.Lights, grid, clusterView));
	}

	std::optional<R::ForwardPlusGraphResources> FrameRenderer::Impl::RecordForward(
		const SceneInputs& in, const FeatureGeometry& geometry, ScenePasses& out)
	{
		auto& I = *this;
		const auto& settings = in.Settings;
		const auto& camera = in.Input.Camera;
		auto& forwardFrame = out.Forward;
		forwardFrame.Scene = &in.Scene;
		forwardFrame.Geometry = &in.Geometry;
		forwardFrame.Visibility = &*out.Visible;
		forwardFrame.PageSlots = in.ForwardSlots;
		forwardFrame.Materials = &in.Materials;
		forwardFrame.Bindless = &I.bindless->GetTable();
		forwardFrame.Lights = &in.Lights;
		forwardFrame.Clusters = &*out.Clusters;
		forwardFrame.Environment = in.Environment ? &*in.Environment : nullptr;
		forwardFrame.BrdfLut = in.Lut;
		forwardFrame.Shadows = out.Shadows ? &*out.Shadows : nullptr;
		forwardFrame.View.ViewProjection = in.ViewProjection;
		forwardFrame.View.PreviousViewProjection = I.previousViewProjection;
		forwardFrame.View.Jitter = in.Jitter;
		forwardFrame.View.CameraPosition = camera.Position;
		forwardFrame.View.CameraForward = camera.Forward;
		forwardFrame.View.Ambient = settings.Ambient;
		forwardFrame.View.MinimumLight = settings.MinimumLight;

		for (std::size_t i = 0; i < 4; ++i)
		{
			forwardFrame.View.Glint[i] = in.Glint.ColorA[i];
			forwardFrame.View.Glint[4 + i] = in.Glint.ColorB[i];
			forwardFrame.View.Glint[8 + i] = in.Glint.Motion[i];
			forwardFrame.View.Glint[12 + i] = in.Glint.Extra[i];
		}

		forwardFrame.View.GlintSource = in.Glint.Source;
		forwardFrame.View.Rain = { settings.Rain.Wetness, settings.Rain.Rate, in.Glint.Motion[3], settings.Rain.Puddles };

		// RenderSettings::SurfaceFog (off: all zero, the shaders skip it).
		{
			const auto fog = PackDistanceFog(settings.SurfaceFog);

			for (std::size_t i = 0; i < 4; ++i)
			{
				forwardFrame.View.SurfaceFog[i] = fog.ColorOpacity[i];
				forwardFrame.View.SurfaceFog[4 + i] = fog.Range[i];
			}

			forwardFrame.View.SurfaceFogCurve = fog.Curve;
			forwardFrame.View.SurfaceFogSky.reset();

			// Into the sky: the procedural background exactly as RecordSky packs it (a cube map sky
			// cannot be evaluated here, so the fog keeps its colour).
			if (settings.SurfaceFog.Enabled && settings.SurfaceFogIntoSky && settings.SkyBackground && I.skyCubeFaces.empty())
			{
				const auto& sky = settings.Sky;
				const auto sun = Normalized(sky.SunDirection);
				const auto& ground = settings.SkyBackgroundGround ? *settings.SkyBackgroundGround : sky.GroundColor;
				std::array<float, 20> rows{};

				for (std::size_t c = 0; c < 3; ++c)
				{
					rows[c] = sky.ZenithColor[c];
					rows[4 + c] = sky.HorizonColor[c];
					rows[8 + c] = ground[c];
					rows[12 + c] = sky.SunColor[c];
					rows[16 + c] = sun[c];
				}

				rows[3] = sky.Intensity * settings.EnvironmentIntensity;
				rows[7] = settings.EnvironmentRotation;
				rows[11] = sky.GroundFalloff;
				rows[15] = std::max(sky.SunSharpness, 1.0f);
				forwardFrame.View.SurfaceFogSky = rows;
			}
		}

		forwardFrame.View.EnvironmentIntensity = settings.EnvironmentIntensity;
		forwardFrame.View.EnvironmentRotation = settings.EnvironmentRotation;
		forwardFrame.View.DebugMode = settings.Debug;

		if (settings.Overlay.FieldOfView > 0.0f)
		{
			const float overlayFov = std::clamp(settings.Overlay.FieldOfView, 1.0f, 170.0f) * 0.0174532925f;
			forwardFrame.View.OverlayFovScale = std::tan(camera.VerticalFov * 0.5f) / std::tan(overlayFov * 0.5f);
		}

		forwardFrame.View.OverlayNear = std::max(settings.Overlay.Near, 1.0e-4f);
		forwardFrame.Transparent = settings.Transparent;
		forwardFrame.DepthPrepass = settings.DepthPrepass;
		forwardFrame.EngineTransparent = out.EngineTransparent;
		// With no local lights the deferred pass would add nothing (the forward loop over an empty
		// cluster gives the same result without the extra target and compute pass).
		forwardFrame.DeferLocalLights = settings.DeferredLocalLights && settings.LocalLights && I.lights->GetStats().LocalLights > 0;
		forwardFrame.External = geometry.Draws;
		I.DeferredDraws(forwardFrame.External, settings);

		// RenderSettings::Occlusion off: features cull against the frustum only (no feature HZB,
		// no late cull; IndirectCuller draws every item in the frustum early).
		if (settings.Occlusion && settings.DepthPrepass && std::any_of(in.Features.begin(), in.Features.end(), OccludesGeometry))
		{
			forwardFrame.BeforeOpaque = [this, &in, &out](R::RenderGraph& g, std::optional<R::GraphTexture> depth)
			{
				const auto& viewProjection = in.ViewProjection;
				const auto width = in.Width;
				const auto height = in.Height;
				const auto& featureView = in.FeatureView;
				const auto& features = in.Features;
				RenderFeatureOcclusion occlusion;
				occlusion.ViewProjection = viewProjection;
				occlusion.Width = width;
				occlusion.Height = height;

				// A multisampled prepass with an older shader set (no MsaaDepthFarthest): no HZB,
				// nothing occluded.
				if (depth && g.GetDesc(*depth).Samples != S::SampleCount::X1 && !shaders.Contains("MsaaDepthFarthest"))
				{
					depth.reset();
				}

				if (depth && out.SceneHzb)
				{
					// The scene's two-phase occlusion built a pyramid from this depth already (before
					// the late prepass, so it misses only the few late-visible objects: still
					// conservative). Features test against it instead of building a second one.
					occlusion.Pyramid = out.SceneHzb->Pyramid;
					occlusion.Width = out.SceneHzb->Width;
					occlusion.Height = out.SceneHzb->Height;
					occlusion.MipCount = out.SceneHzb->MipCount;
				}
				else if (depth)
				{
					if (!hzbBuilder)
					{
						if (!hzbProgram.Pipeline)
						{
							hzbProgram = shaders.LoadCompute("HzbReduce");
						}

						R::HzbBuilderDesc hzbDesc;
						hzbDesc.ReducePipeline = hzbProgram.Pipeline.get();
						hzbDesc.Layout = hzbProgram.Layout.get();
						hzbDesc.Space = hzbProgram.Space;
						hzbDesc.DebugName = "Feature HZB";
						hzbBuilder = std::make_unique<R::HzbBuilder>(hzbDesc);
					}

					auto source = *depth;

					// A multisampled prepass: first one sample per pixel, the farthest, so the
					// pyramid stays conservative and features still cull (MsaaDepthFarthest.slang).
					if (g.GetDesc(source).Samples != S::SampleCount::X1)
					{
						const auto extent = g.GetDesc(source).Extent;
						RenderFeatureContext reduce(g, RenderFeatureStage::BeforeTemporal, featureView, in.Settings, {}, {}, FeatureServices());
						const auto single = reduce.CreateTexture(S::Format::R32Float, extent.Width, extent.Height, "MSAA occlusion depth");
						const std::array<std::uint32_t, 2> constants{ extent.Width, extent.Height };
						reduce.Compute("MsaaDepthFarthest")
							.Texture("Depth", source)
							.Storage("Output", single)
							.Constants(constants)
							.Dispatch(extent.Width, extent.Height);
						source = single;
					}

					const auto hzb = hzbBuilder->Record(g, source);
					occlusion.Pyramid = hzb.Pyramid;
					occlusion.Width = hzb.Width;
					occlusion.Height = hzb.Height;
					occlusion.MipCount = hzb.MipCount;
				}
				else
				{
					S::TextureDesc standIn;
					standIn.Extent = { 1, 1, 1 };
					standIn.PixelFormat = S::Format::R32Float;
					standIn.Usage = S::TextureUsage::Sampled | S::TextureUsage::TransferDestination;
					standIn.DebugName = "No HZB";
					occlusion.Pyramid = g.CreateTexture(standIn);
					constexpr float nothing = 0.0f;
					R::AddTextureUpload(g, "No HZB", std::as_bytes(std::span(&nothing, 1)), occlusion.Pyramid, { 0, {}, {}, { 1, 1, 1 } });
				}

				auto services = FeatureServices();
				RenderFeatureContext context(g, RenderFeatureStage::BeforeTemporal, featureView, in.Settings, {}, {}, services);

				for (const auto& feature : features)
				{
					if (!OccludesGeometry(feature))
					{
						continue;
					}

					try
					{
						feature->CullGeometry(context, occlusion);
					}
					catch (const std::exception& error)
					{
						feature->Enabled = false;
						std::cerr << "[Render] Feature '" << feature->GetName() << "' disabled: " << error.what() << '\n';
					}
				}
			};
		}

		if (std::any_of(geometry.Draws.begin(), geometry.Draws.end(), CopiesScene))
		{
			forwardFrame.BeforeTransparent = [this, &in](R::RenderGraph& g, R::GraphTexture color, R::GraphTexture depth)
			{
				const auto width = in.Width;
				const auto height = in.Height;
				const auto& featureView = in.FeatureView;
				auto services = FeatureServices();
				RenderFeatureContext context(g, RenderFeatureStage::BeforeTemporal, featureView, in.Settings, color, depth, services);
				R::ExternalSceneCopy scene;
				scene.Color = context.CreateTexture(S::Format::RGBA16Float, width, height, "Scene colour copy");
				scene.Depth = context.CreateTexture(S::Format::R32Float, width, height, "Scene depth copy");
				context.Compute("SceneCopy")
					.Texture("Color", color)
					.Texture("Depth", depth)
					.Storage("ColorCopy", *scene.Color)
					.Storage("DepthCopy", *scene.Depth)
					.Dispatch(width, height);
				return scene;
			};
		}

		const bool layers = std::any_of(in.Features.begin(), in.Features.end(),
			[](const std::shared_ptr<RenderFeature>& feature)
			{
				return feature && feature->Enabled && feature->GetStage() == RenderFeatureStage::BeforeTransparent;
			});

		if (layers)
		{
			forwardFrame.BeforeTransparentLayers = [this, &in](R::RenderGraph& g, R::GraphTexture color, R::GraphTexture)
			{
				const auto result = RunFeatures(in, RenderFeatureStage::BeforeTransparent, color);

				if (result.Index != color.Index || result.Graph != color.Graph)
				{
					// The transparent pass draws into the scene colour: the features' result goes back into it.
					const auto& desc = g.GetDesc(color);
					g.AddPass(
						"Before-transparent features copy", S::QueueType::Graphics,
						[&](R::RenderGraphBuilder& b)
						{
							b.Read(result, S::ResourceState::CopySource);
							b.ReadWrite(color, S::ResourceState::CopyDestination);
						},
						[result, color, width = desc.Extent.Width, height = desc.Extent.Height](R::RenderCommandContext& c)
						{
							S::TextureCopyRegion region{};
							region.Extent = { width, height, 1 };
							c.Commands().CopyTexture(c.Get(result), c.Get(color), region);
						});
				}
			};
		}

		RecordPortals(in, out);

		// The main view's sky goes behind the opaque scene (the targets clear to
		// SkyClearOnly): shaded only where no geometry is. Set on the frame recorded here only,
		// as probes, mirrors and portals copy out.Forward and draw their own sky first.
		auto mainFrame = forwardFrame;

		if (settings.SkyAfterOpaque)
		{
			mainFrame.AfterOpaque = [this, &in](R::RenderGraph& g, R::GraphTexture color, R::GraphTexture depth)
			{
				const auto& camera = in.Input.Camera;
				const auto [right, up] = SkyRays(camera);
				R::ForwardPlusTargets set = in.MsaaTargets ? *in.MsaaTargets : in.Targets;
				set.Color = color;
				set.Depth = depth;
				RecordSky(g, in.Settings, set, right, up, camera.Forward, in.Width, in.Height, "Sky background", true);
			};
		}

		if (settings.Lighting == R::LightingTier::PathTraced)
		{
			in.Stats.PathTracingError = !device.GetRayTracing() ? "the device has no inline ray queries"
				: !pathTracing.Error.empty()					 ? pathTracing.Error
				: in.MsaaTargets								 ? "multisampling is on"
																 : "";
		}

		// Path traced: the opaque result is replaced where the ray tracing scene covers it, after
		// the sky (so kept raster pixels and the sky behind them stay).
		if (I.PathTracingActive(settings) && !in.MsaaTargets)
		{
			mainFrame.AfterOpaque = [this, &in, sky = std::move(mainFrame.AfterOpaque)](
										R::RenderGraph& g, R::GraphTexture color, R::GraphTexture depth)
			{
				if (sky)
				{
					sky(g, color, depth);
				}

				RecordPathTracing(in, color, depth);
			};
		}

		if (in.MsaaTargets)
		{
			// Multisampled: the opaque geometry into the multisampled targets, the resolve, then
			// the back depth and the transparent layers at one sample over the resolved result.
			auto opaqueFrame = mainFrame;
			opaqueFrame.Transparent = false;
			opaqueFrame.DeferLocalLights = false;
			opaqueFrame.BeforeTransparent = {};
			opaqueFrame.BeforeTransparentLayers = {};
			auto& msaa = I.msaaPasses.at(static_cast<std::uint32_t>(in.MsaaTargets->Samples));
			(in.MsaaTargets->Outputs == R::ForwardPlusOutputs::CompactColor ? msaa.ForwardCompact : msaa.Forward)
				->Record(in.Graph, opaqueFrame, *in.MsaaTargets);
			I.RecordMsaaResolve(in.Graph, *in.MsaaTargets, in.Targets, in.Width, in.Height);
			auto layerFrame = forwardFrame;
			layerFrame.Opaque = false;
			layerFrame.BeforeOpaque = {};
			return forward->Record(in.Graph, layerFrame, in.Targets);
		}

		return forward->Record(in.Graph, mainFrame, in.Targets);
	}

} // namespace Engine

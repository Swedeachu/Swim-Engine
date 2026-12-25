#include "Engine/Systems/Renderer/Runtime/FrameRenderer.h"
#include "Engine/Systems/Renderer/Runtime/PipelineCheck.h"
#include "Engine/Systems/Renderer/Runtime/FrameRendererImpl.h"

#include "Engine/Jobs/JobSystem.h"
#include "Engine/Logging/Log.h"

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <cstdio>
#include <functional>
#include <string>

namespace Engine
{

	using namespace FrameRendererDetail;

	static_assert(
		sizeof(R::GpuReflectionProbeRecord) == R::ScreenSpaceProbeRecordBytes && R::MaxReflectionProbes == R::ScreenSpaceMaxProbes);

	void FrameRenderer::BeginLatencyFrame()
	{
		if (auto* upscaler = device.GetUpscaler())
		{
			upscaler->BeginFrame();
		}
	}

	void FrameRenderer::BeginFrame()
	{
		// No GPU wait here: the previous frame keeps running on the GPU while the engine
		// updates UI, gameplay, physics and render extraction for the next one. Every
		// Collect/Update below only checks completion values (non-blocking); Render waits
		// for the previous submission right before it acquires and records (GatherTimings).

		impl->scene->Collect();
		impl->materialTable->Collect();
		impl->particles->Collect();
		impl->skinning->Collect();
		impl->atlasTextures->Collect();
		impl->viewports->Collect();
		impl->bindless->Collect(); // Also done by the UI owners; the scene's textures must not depend on them.
		impl->CollectPrograms();
		impl->meshes->FlushReleases(lastCompletion);
		impl->residency->Update();
		impl->materials->Update();
	}

	namespace
	{

		// Why the camera cannot render, or nullptr when it can: a view or projection with a
		// non-finite entry or that cannot be inverted (the same check BuildScreenSpaceParams
		// makes), or a non-finite position, basis, field of view, aspect or near plane. Far is
		// not checked: nothing reads it, and an infinite far plane is legitimate.
		const char* CameraProblem(const RenderCamera& camera)
		{
			if (const char* problem = R::ScreenSpace::ViewProjectionProblem(camera.View, camera.Projection))
			{
				return problem;
			}

			const auto finite = [](const auto& values)
			{
				return std::all_of(values.begin(), values.end(),
					[](float value)
					{
						return std::isfinite(value);
					});
			};

			if (!finite(camera.Position))
			{
				return "the position is not finite";
			}

			if (!finite(camera.Forward) || !finite(camera.Right) || !finite(camera.Up))
			{
				return "the forward, right or up direction is not finite";
			}

			const auto& f = camera.Forward;

			if (!(f[0] * f[0] + f[1] * f[1] + f[2] * f[2] > 1.0e-12f))
			{
				return "the forward direction has no length";
			}

			if (!std::isfinite(camera.VerticalFov) || !std::isfinite(camera.Aspect) || !std::isfinite(camera.Near))
			{
				return "the field of view, aspect or near plane is not finite";
			}

			return nullptr;
		}

		// The rejected camera's values for the warning (failure path only).
		std::string DescribeCamera(const RenderCamera& camera)
		{
			std::string text;
			const auto append = [&](const char* name, const float* values, std::size_t count)
			{
				text += ' ';
				text += name;
				text += " [";

				for (std::size_t i = 0; i < count; ++i)
				{
					char number[32];
					std::snprintf(number, sizeof(number), i ? " %.9g" : "%.9g", double(values[i]));
					text += number;
				}

				text += ']';
			};
			append("view", camera.View.data(), camera.View.size());
			append("projection", camera.Projection.data(), camera.Projection.size());
			append("position", camera.Position.data(), camera.Position.size());
			append("forward", camera.Forward.data(), camera.Forward.size());
			const std::array<float, 4> lens{ camera.VerticalFov, camera.Aspect, camera.Near, camera.Far };
			append("fov/aspect/near/far", lens.data(), lens.size());
			return text;
		}

		R::GraphTexture CreateBackDepth(R::RenderGraph& graph, std::uint32_t width, std::uint32_t height)
		{
			S::TextureDesc backDesc;
			backDesc.Extent = { width, height, 1 };
			backDesc.PixelFormat = R::CanonicalDepthFormat;
			backDesc.Usage = S::TextureUsage::DepthStencilAttachment | S::TextureUsage::Sampled;
			backDesc.DebugName = "Back-face depth";
			return graph.CreateTexture(backDesc);
		}

		void ResetSceneStats(RenderStats& stats, const RenderFrameInput& input, bool draw3D, std::size_t pageSlots)
		{
			stats.ShadowViews = 0;
			stats.ShadowViewsRendered = 0;
			stats.ShadowCasters = static_cast<std::uint32_t>(input.ShadowCasters.size());
			stats.Rendered3D = draw3D;
			stats.PageSlots = static_cast<std::uint32_t>(pageSlots);
			stats.ReflectionProbes = 0;
			stats.ReflectionProbeFaces = 0;
			stats.LiveViews = 0;
			stats.PlanarReflections = 0;
			stats.PlanarCaptures = 0;
			stats.PlanarCandidates = 0;
		}

		struct PageSlotLists
		{
			std::vector<R::ForwardPlusPageSlot> Forward;
			std::vector<R::ShadowPageSlot> Shadow;
			std::vector<std::uint32_t> Index;
		};

		PageSlotLists SplitPageSlots(const std::vector<MeshLibrary::PageSlot>& pageSlots)
		{
			PageSlotLists lists;

			for (const auto& slot : pageSlots)
			{
				lists.Forward.push_back({ slot.IndexPage, slot.VertexPage });
				lists.Shadow.push_back({ slot.IndexPage, slot.VertexPage });
				lists.Index.push_back(slot.IndexPage);
			}

			return lists;
		}

		// Lists recorded at once by job workers: a parallel for on the job system (the calling
		// thread joins in).
		void SetRecordingLists(R::RenderGraphExecutor& executor, Swim::Jobs::JobSystem* jobs, std::uint32_t lists, float listMilliseconds)
		{
			R::RenderGraphParallelRecording parallel;
			parallel.MaxLists = std::max(lists, 1u);
			parallel.MinListMilliseconds = listMilliseconds;

			if (jobs && jobs->IsRunning() && parallel.MaxLists > 1)
			{
				parallel.Run = [jobs](std::uint32_t count, const std::function<void(std::uint32_t)>& task)
				{
					jobs->ParallelFor(count, 1,
						[&task](std::size_t begin, std::size_t end, std::uint32_t)
						{
							for (std::size_t i = begin; i < end; ++i)
							{
								task(static_cast<std::uint32_t>(i));
							}
						});
				};
			}

			executor.SetParallelRecording(std::move(parallel));
		}

		R::CompiledRenderGraph CompileGraph(R::RenderGraph& graph, R::RenderGraphCompileCache& cache)
		{
			// SWIM_GRAPH_CACHE=off compiles every frame (diagnostics: compare the two).
			static const bool cacheGraphs = []
			{
				const char* mode = std::getenv("SWIM_GRAPH_CACHE");
				return mode == nullptr || std::string_view(mode) != "off";
			}();
			return cacheGraphs ? graph.Compile(cache) : graph.Compile();
		}

		void CopyExecuteTimings(RenderStats& stats, const R::RenderGraphExecutor::ExecuteTimings& t)
		{
			stats.RecordPhases = { { "Executor: wait", t.Wait }, { "Executor: reset and recycle tables", t.Reset },
				{ "Executor: allocate transients", t.Allocate }, { "Executor: stage uploads", t.Stage },
				{ "Executor: query pool", t.Queries }, { "Executor: record passes", t.Record },
				{ "Executor: barriers (in record)", t.Barriers }, { "Executor: submit", t.Submit } };
			stats.RecordPasses.clear();

			for (const auto& pass : t.Passes)
			{
				stats.RecordPasses.push_back({ pass.Name, pass.Nanoseconds.value_or(0.0) * 1.0e-6 });
			}
		}

		// Waits for the frame and copies its pixels into capture (cleared when not ready).
		bool ReadCapture(R::RenderGraphExecutor& executor, const R::GraphReadback& readback, std::uint32_t width, std::uint32_t height,
			std::vector<std::uint8_t>& capture)
		{
			executor.Wait();
			capture.resize(std::size_t(width) * height * 4);

			if (executor.TryReadback(readback.Buffer, std::as_writable_bytes(std::span(capture))) == S::ReadbackStatus::Ready)
			{
				return true;
			}

			capture.clear();
			return false;
		}
	} // namespace

	std::uint32_t FrameRenderer::Impl::GlintIndex()
	{
		if (glintTexture)
		{
			return bindless->GetIndex(*glintTexture);
		}

		return glintAsset.IsValid() ? residency->GetBindlessIndex(glintAsset) : 0u;
	}

	void FrameRenderer::Impl::ResetHistories(bool cameraCut, bool temporalOn)
	{
		if (cameraCut)
		{
			reflectionHistoryValid = false;
			ssrColorValid = false;
			temporal->ResetHistory();
			post->ResetExposureHistory();
			previousViewProjection.reset();
		}

		if (!temporalOn)
		{
			temporal->ResetHistory();
		}
	}

	void FrameRenderer::Impl::RecordScene(const SceneInputs& in, FeatureGeometry& geometry, CpuLaps& lap,
		std::optional<R::ScreenSpaceFrame::ProbeInputs>& probeInputs, std::optional<R::ScreenSpaceFrame::PlanarInputs>& planarInputs)
	{
		lap("Build: Sky and scene setup");
		ScenePasses scenePasses;
		RecordShadows(in, geometry, scenePasses);

		// Shadows off: nothing above ran; the time below is the features' own geometry.
		lap("Build: Shadows");

		if (!geometry.Prepared)
		{
			PrepareFeatureGeometry(in, geometry);
			lap("Build: Feature geometry (PrepareGeometry)");
		}

		RecordVisibility(in, scenePasses);
		lap("Build: Visibility and clusters");
		scenePasses.Forward.BindlessTextures = frameLiveTextures;
		RecordForward(in, geometry, scenePasses);
		lap("Build: Forward+");

		if (liveViews->GetJob())
		{
			frameLiveSource = LiveSource{ scenePasses.Forward, scenePasses.Grid };
		}

		const CaptureInputs captures{ in.Graph, in.Settings, in.Input, in.Stats, in.IndexPages, in.Geometry, in.Scene, in.Lights,
			in.Environment, in.Targets, scenePasses.Grid, scenePasses.Forward };
		RecordReflectionProbes(captures, probeInputs);
		RecordPlanarReflections(captures, in.Width, in.Height, in.ViewProjection, probeInputs, planarInputs);
	}

	std::optional<R::ParticleGraphResources> FrameRenderer::Impl::SimulateParticles(const FrameBuildInputs& in, FramePending& pending)
	{
		in.Stats.ParticleEmitters = particles->GetStats().LiveEmitters;

		if (!in.Settings.Particles || in.Stats.ParticleEmitters == 0)
		{
			return std::nullopt;
		}

		const auto& camera = in.Input.Camera;
		R::ParticleView particleView;
		particleView.View = camera.View;
		particleView.Projection = camera.Projection;
		particleView.Jitter = in.Jitter;
		const float delta = in.Settings.ParticleDeltaTime.value_or(in.Input.SimulationDeltaTime);
		const float dt = std::clamp(std::isfinite(delta) ? delta : 0.0f, 0.0f, 0.1f);
		auto simulated = particles->Simulate(in.Graph, particleView, dt);
		pending.Particles = true;
		return simulated;
	}

	S::TimelinePoint FrameRenderer::Impl::BuildAndExecute(const FrameBuildInputs& in, FrameBuildOutputs& out)
	{
		auto& graph = in.Graph;
		const auto& settings = in.Settings;
		auto& lap = in.Lap;

		// Which GeometryHeap pages this frame's draws come from.
		const auto& pageSlots = framePageSlots; // Taken at extraction.
		const bool draw3D = !pageSlots.empty();
		const auto slots = SplitPageSlots(pageSlots);

		if (draw3D)
		{
			EnsureVisibility(static_cast<std::uint32_t>(pageSlots.size()));
		}

		// --- Uploads and persistent imports ---------------------------------------
		auto imports = ImportFrame(graph, out.Pending, in.Settings);
		ImportLiveViews(graph);
		// Local lights off: the frame clusters, assigns and shades none, even if some are still uploaded.
		if (!settings.LocalLights)
		{
			imports.Lights.LocalCount = 0;
		}

		// The view render features see (the features themselves run further down; the
		// environment below also asks them for their contribution).
		const RenderFeatureView featureView =
			BuildFeatureView(in.Input, settings, in.ViewProjection, in.Jitter, in.Cut, in.Temporal, in.Width, in.Height);
		FeatureGeometry featureGeometry;

		lap("Build: Uploads and imports");
		std::optional<R::EnvironmentGraphResources> environment;
		std::optional<R::GraphTexture> lut;
		RecordEnvironment({ graph, settings, featureView, in.Features, draw3D },
			{ environment, lut, out.EnvironmentRebuilt, out.EnvironmentWithFeatures });

		lap("Build: Environment");
		// --- Frame targets ----------------------------------------------------------
		R::ForwardPlusTargets targets = CreateForwardTargets(graph, in.Width, in.Height, "");
		// Targets nothing reads this frame are neither attached nor allocated.
		// Frame generation reads the motion vectors too.
		targets.Outputs = ForwardOutputs(settings, in.Input, in.Features, draw3D, in.Temporal || (in.Upscale && in.Upscale->FrameGeneration));
		// Multisampled scene geometry (RenderSettings::MsaaSamples): the sky and the opaque passes
		// draw into these, resolved into targets before anything else reads them.
		std::optional<R::ForwardPlusTargets> msaaTargets;
		const auto msaaSamples = draw3D ? MsaaSampleCount(settings) : S::SampleCount::X1;

		if (msaaSamples != S::SampleCount::X1)
		{
			// Without the lean resolve variant for the set, keep every target.
			if (!msaaResolvePipelines[static_cast<std::uint32_t>(targets.Outputs)])
			{
				targets.Outputs = R::ForwardPlusOutputs::All;
			}

			const bool compact = settings.CompactMultisampledColor && targets.Outputs == R::ForwardPlusOutputs::Color;
			msaaTargets = CreateMsaaTargets(graph, in.Width, in.Height, msaaSamples,
				compact ? R::ForwardPlusRenderer::CompactColorFormat : R::ForwardPlusRenderer::ColorFormat);
			msaaTargets->Outputs = compact ? R::ForwardPlusOutputs::CompactColor : targets.Outputs;
		}

		if (draw3D && settings.ScreenSpace.Reflections.Enabled && settings.ScreenSpace.Reflections.BackFaces &&
			forward->SupportsBackDepth())
		{
			targets.BackDepth = CreateBackDepth(graph, in.Width, in.Height);
		}

		lap("Build: Frame targets");
		const auto& camera = in.Input.Camera;

		if (draw3D && settings.SkyAfterOpaque)
		{
			// The opaque pass clears colour and depth itself; the sky follows it (RecordForward).
			auto& skyTargets = msaaTargets ? *msaaTargets : targets;
			skyTargets.Clear = true;
			skyTargets.ClearColor = SkyClearOnly(settings).value_or(std::array<float, 4>{ 0.0f, 0.0f, 0.0f, 0.0f });
		}
		else
		{
			const auto [right, up] = SkyRays(camera);
			RecordSky(graph, settings, msaaTargets ? *msaaTargets : targets, right, up, camera.Forward, in.Width, in.Height);
		}

		R::RenderViewDesc viewDesc;
		viewDesc.ViewProjection = in.ViewProjection;
		viewDesc.CameraPosition = camera.Position;
		viewDesc.LodScale = LodScale(camera, in.Height);
		viewDesc.Flags = (camera.Cut ? std::uint32_t(R::GpuViewFlags::CameraCut) : 0u) | std::uint32_t(R::GpuViewFlags::Overlay);
		ResetSceneStats(in.Stats, in.Input, draw3D, pageSlots.size());
		in.Stats.MsaaSamples = static_cast<std::uint32_t>(msaaSamples);
		in.Stats.ForwardTargets = R::ForwardPlusOpaqueTargetCount(targets.Outputs);
		std::optional<R::ScreenSpaceFrame::ProbeInputs> probeInputs;
		std::optional<R::ScreenSpaceFrame::PlanarInputs> planarInputs;

		const SceneInputs sceneInputs{ graph, settings, in.Input, in.Stats, in.Features, featureView, in.Width, in.Height,
			in.ViewProjection, in.Jitter, in.Glint, viewDesc, slots.Forward, slots.Shadow, slots.Index, imports.Residency.Geometry,
			imports.Materials, imports.Scene, imports.Lights, environment, lut, targets, draw3D, in.Temporal,
			msaaTargets ? &*msaaTargets : nullptr, in.Upscale };

		if (draw3D)
		{
			RecordScene(sceneInputs, featureGeometry, lap, probeInputs, planarInputs);
		}

		in.Stats.SkyCubemap = skyCubeImport && skyCubeImportGraph == &graph && skyCubeImportFrame == frameIndex;

		lap("Build: Reflection probes");
		// --- Particles (simulation; drawn after the composite, below) ---------------
		const auto simulatedParticles = SimulateParticles(in, out.Pending);

		lap("Build: Particles");
		// --- Screen-space effects, TAA and post -------------------------------------
		const bool beforeTemporalFeatures = std::any_of(in.Features.begin(), in.Features.end(),
			[](const std::shared_ptr<RenderFeature>& feature)
			{
				return feature && feature->Enabled && feature->GetStage() == RenderFeatureStage::BeforeTemporal;
			});
		const auto screen = RecordScreenSpace({ graph, settings, camera, in.Width, in.Height, in.Jitter, in.Temporal, draw3D, targets,
			probeInputs, planarInputs, in.Temporal && !simulatedParticles && !beforeTemporalFeatures });

		// After an upscaler every later pass works at the frame's size, on the guides brought to it.
		const bool upscaled = draw3D && in.Upscale && in.Upscale->Active;
		std::optional<R::ForwardPlusTargets> displayTargets;
		std::optional<RenderFeatureView> displayView;
		std::optional<SceneInputs> displayInputs;
		static constexpr std::array<float, 2> NoJitter{ 0.0f, 0.0f };

		if (upscaled)
		{
			displayTargets = RecordUpscaleGuides(graph, *in.Upscale, targets);
			displayView = featureView;
			displayView->Width = in.Upscale->OutputWidth;
			displayView->Height = in.Upscale->OutputHeight;
			displayView->Jitter = NoJitter;
			displayInputs.emplace(SceneInputs{ graph, settings, in.Input, in.Stats, in.Features, *displayView, in.Upscale->OutputWidth,
				in.Upscale->OutputHeight, in.ViewProjection, NoJitter, in.Glint, viewDesc, slots.Forward, slots.Shadow, slots.Index,
				imports.Residency.Geometry, imports.Materials, imports.Scene, imports.Lights, environment, lut, *displayTargets, draw3D,
				in.Temporal, nullptr, in.Upscale });
		}

		const SceneInputs& display = displayInputs ? *displayInputs : sceneInputs;
		directFrame.reset();

		{
			static const bool directAllowed = []
			{
				const char* value = std::getenv("SWIM_DIRECT_FRAME");
				return !value || std::strcmp(value, "0") != 0;
			}();
			const bool generating = draw3D && in.Upscale && in.Upscale->FrameGeneration;
			auto* image = in.Frame.Target;

			// The UI draws on the image; a feature after it needs a frame it can read.
			const bool afterUi = std::any_of(in.Features.begin(), in.Features.end(),
				[](const auto& feature)
				{
					return feature && feature->Enabled && feature->GetStage() == RenderFeatureStage::AfterUi;
				});

			if (directAllowed && !afterUi && image && !in.LateAcquire && !in.Viewport && !generating && !in.Input.Capture && !in.DryRun && overlay.Empty() &&
				image->GetDesc().PixelFormat == S::Format::RGBA8Unorm &&
				postCompositeRasterPipeline &&
				image->GetDesc().Extent.Width == display.Width && image->GetDesc().Extent.Height == display.Height)
			{
				directFrame = graph.ImportTexture(*image, in.Frame.Presented ? ResourceState::Present : ResourceState::Undefined);
			}
		}

		auto postOutput = RecordPost(sceneInputs, display, screen.Output, simulatedParticles);

		if (!overlay.Empty() && sceneOverlayPipeline)
		{
			SceneViewports::RecordOverlay(graph, postOutput, display.Width, display.Height, overlay, in.ViewProjection,
				*sceneOverlayPipeline, *sceneViewport.Layout, bindless->GetTable(), true);
		}

		lap("Build: Screen space, TAA, features and post");
		std::uint32_t frameWidth = display.Width;
		std::uint32_t frameHeight = display.Height;
		// Frame generation: the frame before its UI, and the UI layer once it is drawn.
		const bool generate = draw3D && in.Upscale && in.Upscale->FrameGeneration && !in.Viewport && !in.DryRun;
		std::optional<R::GraphTexture> hudless;

		if (in.Input.Capture && in.Input.CaptureScene)
		{
			out.Capture = R::AddTextureReadback(graph, "Scene capture", postOutput, { 0, {}, {}, { frameWidth, frameHeight, 1 } });
		}

		if (in.Viewport)
		{
			// A main viewport: world panels go on the scene, the scene is scaled into its rect of a
			// window-sized frame (black around it), and the screen UI covers the whole window.
			postOutput = RecordUi(display, postOutput, in.LastCompletion, out.Pending.Atlas, out.Pending.Viewports, UiPass::World);
			frameWidth = in.WindowWidth;
			frameHeight = in.WindowHeight;
			const auto window = CreateTarget(graph, frameWidth, frameHeight, "", S::Format::RGBA8Unorm,
				S::TextureUsage::Storage | S::TextureUsage::ColorAttachment | S::TextureUsage::Sampled | S::TextureUsage::TransferSource,
				"Window frame");
			AddPresentPass(graph, postOutput, window, GetPresentPipeline(S::Format::RGBA8Unorm), *present.Layout, *presentSampler, false,
				frameWidth, frameHeight, &*in.Viewport);
			const RenderFeatureView windowView =
				BuildFeatureView(in.Input, settings, in.ViewProjection, in.Jitter, in.Cut, in.Temporal, frameWidth, frameHeight);
			postOutput =
				RecordUi(display, window, in.LastCompletion, out.Pending.Atlas, out.Pending.Viewports, UiPass::Screen, &windowView);
			postOutput = RunFeatures(display, RenderFeatureStage::AfterUi, postOutput, &windowView);
		}
		else
		{
			if (generate)
			{
				hudless = RecordHudless(graph, postOutput, frameWidth, frameHeight);
			}

			postOutput = RecordUi(display, postOutput, in.LastCompletion, out.Pending.Atlas, out.Pending.Viewports);
			postOutput = RunFeatures(display, RenderFeatureStage::AfterUi, postOutput);

			if (hudless)
			{
				RecordFrameGenerationInputs(graph, *in.Upscale, targets, *hudless, postOutput, frameWidth, frameHeight);
			}
		}

		lap("Build: UI");
		// --- Capture and presentation -------------------------------------------------
		if (in.Input.Capture && !in.Input.CaptureScene)
		{
			out.Capture = R::AddTextureReadback(graph, "Frame capture", postOutput, { 0, {}, {}, { frameWidth, frameHeight, 1 } });
		}

		RecordPresentation(graph, in.Frame, in.LateAcquire, postOutput, frameWidth, frameHeight);
		directFrame.reset();

		lap("Build: capture and presentation");

		if (frameLiveSource && !in.DryRun)
		{
			out.Pending.LiveView = RecordLiveView(sceneInputs);
			lap("Build: Live view");
		}

		const auto hitsBefore = graphCache.GetHits();
		const auto missesBefore = graphCache.GetMisses();
		const bool explain = Logging::GetDebugLevel() >= 2;
		graphCache.SetExplainMisses(explain);
		const auto compiled = CompileGraph(graph, graphCache);
		lap("Graph compile");

		if (explain && graphCache.GetMisses() != missesBefore)
		{
			Logging::Write(Logging::Level::Debug, "[Render] Frame graph compiled again: " + graphCache.GetLastMissReason());
		}

		in.Stats.Barriers = static_cast<std::uint32_t>(compiled.GetFinalBarriers().size());
		in.Stats.BarrierPoints = compiled.GetFinalBarriers().empty() ? 0u : 1u;

		for (const auto& scheduled : compiled.GetSchedule())
		{
			in.Stats.Barriers += static_cast<std::uint32_t>(scheduled.Barriers.size());
			in.Stats.BarrierPoints += scheduled.Barriers.empty() ? 0u : 1u;
		}

		in.Stats.GraphCompileReused = graphCache.GetHits() != hitsBefore;
		in.Stats.GraphCompileHits = graphCache.GetHits();
		in.Stats.GraphCompileMisses = graphCache.GetMisses();
		if (in.DryRun)
		{
			for (std::uint32_t slot = 0; slot < in.Device.GetFramesInFlight(); ++slot)
			{
				out.Reserved += in.Device.GetExecutor(slot).Reserve(compiled);
			}

			return {};
		}

		auto& executor = in.Device.GetExecutor();
		if (const auto& current = executor.GetParallelRecording(); current.MaxLists != std::max(in.Settings.RecordingLists, 1u) ||
			current.MinListMilliseconds != double(in.Settings.RecordingListMilliseconds))
		{
			SetRecordingLists(executor, jobs, in.Settings.RecordingLists, in.Settings.RecordingListMilliseconds);
		}

		executor.SetTimestampInterval(in.Settings.GpuTimingInterval);
		// SWIM_ASYNC_COMPUTE=off runs every pass on the graphics queue (diagnostics: compare the
		// two; read every frame, so a test can alternate them).
		const char* asyncValue = std::getenv("SWIM_ASYNC_COMPUTE");
		const bool asyncAllowed = !asyncValue || std::string_view(asyncValue) != "off";
		executor.SetAsyncCompute(in.Settings.AsyncCompute && asyncAllowed);
		const auto completion = executor.Execute(compiled, in.Device.GetSubmit(in.Frame));
		out.Submitted = completion;
		lap("Record and submit");
		CopyExecuteTimings(in.Stats, executor.GetLastExecuteTimings());
		in.Stats.RecordingLists = executor.GetLastExecuteTimings().Lists;
		in.Stats.AsyncPasses = executor.GetLastExecuteTimings().AsyncPasses;
		in.Stats.AsyncRuns = executor.GetLastExecuteTimings().AsyncRuns;
		in.Stats.AsyncOverlapped = executor.GetLastExecuteTimings().Overlapped;
		return completion;
	}

	S::TimelinePoint FrameRenderer::Impl::AcquireAndCopy(RenderDevice& device, RenderDevice::Frame& frame, S::TimelinePoint completion,
		std::uint32_t width, std::uint32_t height, CpuLaps& lap)
	{
		frame = device.Acquire(true);
		lap("Acquire (waits for the previous present)");

		if (!frame.Target)
		{
			return completion;
		}

		const auto copied = PresentHeldFrame(frame, width, height);
		lap("Present copy (record and submit)");
		return copied;
	}

	void FrameRenderer::Impl::FinishFrame(
		const RenderSettings& settings, const FrameBuildOutputs& built, const std::array<float, 16>& viewProjection)
	{
		whiteUploaded = true;
		lutBuilt = true;

		if (settings.Environment)
		{
			builtSky = settings.Sky;
			environmentValid = true;

			if (built.EnvironmentRebuilt)
			{
				environmentBuiltTime = featureTime;
				environmentHadFeatures = built.EnvironmentWithFeatures;
			}
		}

		previousViewProjection = viewProjection;
		++frameIndex;
	}

	std::uint32_t FrameRenderer::GetSupportedMsaaSamples() const
	{
		return (device.GetCapabilities().SampleCounts & 0x1Fu) | 1u;
	}

	bool FrameRenderer::RenderExtracted(const RenderFrameInput& requested)
	{
		if (auto* upscaler = device.GetUpscaler())
		{
			upscaler->Mark(S::LatencyMarker::SimulationEnd);
		}

		using Clock = std::chrono::steady_clock;
		const auto cpuStart = Clock::now();
		auto& I = *impl;
		// The camera is checked here, at the boundary: a non-finite or singular one (a broken
		// input upstream) is replaced by the last valid camera, logged once per run of them.
		RenderFrameInput repaired;
		const RenderFrameInput* checked = &requested;

		if (const char* problem = CameraProblem(requested.Camera); !problem)
		{
			I.lastValidCamera = requested.Camera;
			I.cameraRejected = false;
		}
		else
		{
			if (!I.cameraRejected)
			{
				Logging::Write(Logging::Level::Warning,
					std::string("[Render] Unusable camera (") + problem + "); " +
						(I.lastValidCamera ? "keeping the last valid camera:" : "skipping frames until a valid one arrives:") +
						DescribeCamera(requested.Camera));
				I.cameraRejected = true;
			}

			if (!I.lastValidCamera)
			{
				++stats.SkippedFrames;
				stats.Presented = false;
				return false;
			}

			repaired = requested;
			repaired.Camera = *I.lastValidCamera;
			repaired.Camera.Cut = requested.Camera.Cut;
			checked = &repaired;
		}

		const RenderFrameInput& input = *checked;
		// Offscreen viewport readbacks of the last frame, through the last frame's executor (each
		// frame slot has its own; the readbacks' handles belong to the graph it executed).
		// This frame's slot: its previous frame (FramesInFlight frames ago) must be complete
		// before the slot's executor, staging and acquire semaphore are reused (GatherTimings
		// waits for it). With two slots the GPU still renders the last frame while this one
		// is built and recorded. WaitForFrameSlot may have done this already.
		const bool prepared = std::exchange(slotPrepared, false);

		if (!prepared)
		{
			I.viewports->CollectReadbacks(device.GetExecutor());
			device.AdvanceFrameSlot();
		}

		const float glintTime = std::chrono::duration<float>(Clock::now() - I.glintEpoch).count();
		const auto glint = Engine::PackGlint(frameSettings.Glint, glintTime, I.GlintIndex(), I.materialSampler);
		stats.CpuPhases.clear();
		stats.FeaturePhases.clear();
		Impl::CpuLaps lap{ stats.CpuPhases, cpuStart };
		if (prepared)
		{
			stats.CpuPhases.push_back({ "Wait for the previous frame (GPU, before the render)", slotWaitMilliseconds });
		}
		else
		{
			GatherTimings();
			lap("Wait for the previous frame (GPU)");
		}

		if (!impl->pendingPrograms.empty())
		{
			impl->ApplyPrograms(lastCompletion);
		}

		// With async present the image is acquired after the frame is built (the acquire waits
		// for the previous present, which then overlaps the update and the build).
		const bool lateAcquire = device.CanAcquireLate();
		RenderDevice::Frame frame;

		if (!lateAcquire)
		{
			frame = device.Acquire();
			lap("Acquire");
		}

		const auto extent = device.GetExtent();

		if ((!lateAcquire && !frame.Valid) || extent.Width == 0 || extent.Height == 0)
		{
			++stats.SkippedFrames;
			stats.Presented = false;
			return false;
		}

		const std::uint32_t width = extent.Width;
		const std::uint32_t height = extent.Height;
		// The scene's own size: the window, or under a main viewport its rect's (held steady
		// while the rect is resized, see ViewportSizer).
		std::optional<PixelRect> viewport;
		std::uint32_t sceneWidth = width;
		std::uint32_t sceneHeight = height;

		const auto fixedSize = input.SceneSize ? input.SceneSize : sceneSize;

		if (fixedSize && (*fixedSize)[0] > 0 && (*fixedSize)[1] > 0)
		{
			// A fixed size, fitted inside the viewport.
			sceneWidth = (*fixedSize)[0];
			sceneHeight = (*fixedSize)[1];
			const PixelRect area = input.Viewport.ToPixels(width, height);
			const double scale = std::min(double(area.Width) / sceneWidth, double(area.Height) / sceneHeight);
			PixelRect fitted;
			fitted.Width = std::clamp(static_cast<std::uint32_t>(std::lround(sceneWidth * scale)), 1u, area.Width);
			fitted.Height = std::clamp(static_cast<std::uint32_t>(std::lround(sceneHeight * scale)), 1u, area.Height);
			fitted.X = area.X + (area.Width - fitted.Width) / 2;
			fitted.Y = area.Y + (area.Height - fitted.Height) / 2;
			viewport = fitted;
			I.viewportSizer.Reset();
		}
		else if (!input.Viewport.IsFull(width, height))
		{
			viewport = input.Viewport.ToPixels(width, height);
			const auto size = I.viewportSizer.Update(viewport->Width, viewport->Height);
			sceneWidth = size[0];
			sceneHeight = size[1];
		}
		else
		{
			I.viewportSizer.Reset();
		}

		const auto& camera = input.Camera;
		// Upscaling renders the scene smaller (and adjusts frameSettings for it); the rest of the
		// frame keeps the scene's size.
		const auto upscale = I.PlanUpscale(frameSettings, input, stats, sceneWidth, sceneHeight, viewport.has_value(), !I.framePageSlots.empty());
		const std::uint32_t renderWidth = upscale.Active ? upscale.RenderWidth : sceneWidth;
		const std::uint32_t renderHeight = upscale.Active ? upscale.RenderHeight : sceneHeight;
		stats.Upscaler = upscale.Active ? upscale.Upscaler->GetCapabilities().Name : std::string();
		stats.RenderSize = { renderWidth, renderHeight };
		stats.PresentedPerFrame = 1;
		stats.FrameGenerationError.clear();

		if (upscale.FrameGenerationResting > 0.0f)
		{
			stats.FrameGenerationError =
				"resting, the game already renders above the " + std::to_string(static_cast<int>(upscale.FrameGenerationResting + 0.5f)) + " Hz refresh rate";
		}

		if (upscale.FrameGeneration)
		{
			const auto status = upscale.Upscaler->GetFrameGenerationStatus();
			stats.PresentedPerFrame = status.Active ? status.PresentedPerFrame : 1;
			stats.FrameGenerationError = status.Error;

			if (!status.Error.empty() && status.Error != I.frameGenerationErrorLogged)
			{
				Logging::Write(Logging::Level::Warning, "[Render] Frame generation is off: " + status.Error);
			}

			I.frameGenerationErrorLogged = status.Error;
		}

		if (upscale.Upscaler && Logging::GetDebugLevel() >= 2)
		{
			const std::string summary = (upscale.Active ? "upscaling " + std::to_string(renderWidth) + "x" + std::to_string(renderHeight) +
															  " to " + std::to_string(sceneWidth) + "x" + std::to_string(sceneHeight)
														: std::string("no upscaling")) +
										", " + std::to_string(stats.PresentedPerFrame) + " frames presented per rendered frame";

			if (summary != I.upscaleFrameLogged)
			{
				I.upscaleFrameLogged = summary;
				Logging::Write(Logging::Level::Debug, "[Render] " + summary);
			}
		}
		// After a failed frame no history can be trusted (it may never have been written): the
		// next frame starts like a camera cut.
		const bool historyBroken = std::exchange(I.historyBroken, false);
		const bool cut = camera.Cut || historyBroken || !I.previousViewProjection;
		const bool temporalOn = frameSettings.TemporalAntiAliasing && frameSettings.AntiAliasing == AntiAliasingMode::Taa;
		I.ResetHistories(camera.Cut || historyBroken, temporalOn && !upscale.Active);
		I.ApplyCameraWarp();
		const std::array<float, 2> jitter = temporalOn ? I.temporal->GetJitterNdc(frameSettings.Temporal, renderWidth, renderHeight)
													   : std::array<float, 2>{ 0.0f, 0.0f };
		const auto viewProjection = R::MultiplyRowMajor(camera.Projection, camera.View);

		if (upscale.Upscaler && (upscale.Active || upscale.FrameGeneration))
		{
			const auto pixels = temporalOn ? I.temporal->GetJitterPixels(frameSettings.Temporal) : std::array<float, 2>{ 0.0f, 0.0f };
			I.SetUpscaleConstants(upscale, input, viewProjection, pixels, cut || upscale.Reset);
		}
		R::RenderGraph graph;
		Impl::FrameBuildOutputs built;
		S::TimelinePoint completion{};

		try
		{
			Impl::FrameBuildInputs buildInputs{ graph, device, frame, frameSettings, input, stats, frameFeatures, renderWidth, renderHeight,
				viewProjection, jitter, glint, lastCompletion, lap, lateAcquire, cut, temporalOn, width, height, viewport };
			buildInputs.Upscale = upscale.Upscaler ? &upscale : nullptr;

			if (upscale.Upscaler)
			{
				upscale.Upscaler->Mark(S::LatencyMarker::RenderSubmitStart);
			}

			completion = I.BuildAndExecute(buildInputs, built);

			if (upscale.Upscaler)
			{
				upscale.Upscaler->Mark(S::LatencyMarker::RenderSubmitEnd);
			}
		}
		catch (...)
		{
			if (built.Submitted)
			{
				// It failed after its submission: the frame runs, so it counts and is presented.
				lastCompletion = *built.Submitted;
				device.SetLastCompletion(*built.Submitted);
				I.CommitFrame(built.Pending, *built.Submitted);
				I.FinishFrame(frameSettings, built, viewProjection);

				if (!lateAcquire)
				{
					device.Present(frame);
				}
			}
			else
			{
				// Nothing ran: importers put back what they counted as done, uploads go back to
				// their queues, histories start over, and an acquired image is still returned.
				graph.Abandon();
				I.AbortFrame(built.Pending);
				I.historyBroken = true;

				if (!lateAcquire)
				{
					I.ReturnImage(frame, width, height);
				}
			}

			throw;
		}

		auto deviceCompletion = completion;

		if (lateAcquire)
		{
			try
			{
				deviceCompletion = I.AcquireAndCopy(device, frame, completion, width, height, lap);
			}
			catch (...)
			{
				// The frame ran; only drawing it into the late image failed.
				lastCompletion = completion;
				device.SetLastCompletion(completion);
				I.CommitFrame(built.Pending, completion);
				I.FinishFrame(frameSettings, built, viewProjection);
				I.ReturnImage(frame, width, height);
				throw;
			}
		}

		lastCompletion = completion;
		device.SetLastCompletion(deviceCompletion);
		I.CommitFrame(built.Pending, completion);
		I.FinishFrame(frameSettings, built, viewProjection);

		lap("Commit uploads");
		stats.Presented = device.Present(frame) && frame.Valid;
		stats.SkippedFrames += frame.Valid ? 0 : 1;
		lap("Present");

		const std::uint32_t readWidth = input.CaptureScene ? sceneWidth : width;
		const std::uint32_t readHeight = input.CaptureScene ? sceneHeight : height;

		if (built.Capture && ReadCapture(device.GetExecutor(), *built.Capture, readWidth, readHeight, capture))
		{
			captureWidth = readWidth;
			captureHeight = readHeight;
		}

		I.FillFrameStats(stats, width, height);
		stats.CpuMilliseconds = std::chrono::duration<double, std::milli>(Clock::now() - cpuStart).count();
		return true;
	}

	bool FrameRenderer::SupportsPathTracing() const
	{
		return impl->device.GetRayTracing() != nullptr && impl->shaders.Contains("PathTrace");
	}

	std::optional<std::size_t> FrameRenderer::Prewarm(const RenderSettings& target)
	{
		auto& I = *impl;
		const auto extent = device.GetExtent();

		if (renderInFlight || !I.lastValidCamera || extent.Width == 0 || extent.Height == 0)
		{
			return std::nullopt;
		}

		RenderSettings warm = target;
		warm.Sanitize();
		RenderFrameInput input;
		input.Camera = *I.lastValidCamera;
		input.Camera.Cut = true;
		RenderStats scratch;
		Impl::CpuLaps lap{ scratch.CpuPhases, std::chrono::steady_clock::now() };
		const RenderDevice::Frame frame{};
		const bool temporalOn = warm.TemporalAntiAliasing && warm.AntiAliasing == AntiAliasingMode::Taa;
		const std::array<float, 2> jitter{ 0.0f, 0.0f };
		const auto glint = Engine::PackGlint(warm.Glint, 0.0f, I.GlintIndex(), I.materialSampler);
		const auto viewProjection = R::MultiplyRowMajor(input.Camera.Projection, input.Camera.View);
		R::RenderGraph graph;
		Impl::FrameBuildOutputs built;
		Impl::FrameBuildInputs in{ graph, device, frame, warm, input, scratch, frameFeatures, extent.Width, extent.Height,
			viewProjection, jitter, glint, lastCompletion, lap, device.CanAcquireLate(), true, temporalOn, extent.Width, extent.Height,
			std::nullopt };
		in.DryRun = true;

		// Whatever the recording changed is put back as for a frame that never ran; the next frame
		// starts its histories over, like after a camera cut.
		const auto undo = [&]
		{
			graph.Abandon();
			I.AbortFrame(built.Pending);
			I.historyBroken = true;
		};

		try
		{
			I.BuildAndExecute(in, built);
		}
		catch (...)
		{
			undo();
			throw;
		}

		undo();
		return built.Reserved;
	}

	void FrameRenderer::AddFeature(std::shared_ptr<RenderFeature> feature)
	{
		if (feature && std::find(features.begin(), features.end(), feature) == features.end())
		{
			features.push_back(std::move(feature));
		}
	}

	void FrameRenderer::ExtractFeatures()
	{
		settings.Sanitize();
		frameSettings = settings;

		// Path traced: the traces replace shadow maps, screen-space AO and reflections, probes and
		// planar reflections; the integrator needs single-sample targets.
		if (impl->PathTracingActive(frameSettings))
		{
			frameSettings.MsaaSamples = 1;
			frameSettings.Shadows = false;
			frameSettings.ScreenSpace.AmbientOcclusion.Enabled = false;
			frameSettings.ScreenSpace.Reflections.Enabled = false;
			frameSettings.ReflectionProbes.Enabled = false;
			frameSettings.PlanarReflections.Enabled = false;
		}

		for (const auto* removed : impl->removedFeatures)
		{
			impl->environmentFeatureFailures.erase(removed);
		}

		impl->removedFeatures.clear();
		frameFeatures.clear();

		for (const auto& feature : features)
		{
			if (!feature->Enabled)
			{
				continue;
			}

			try
			{
				feature->Extract();
				frameFeatures.push_back(feature);
			}
			catch (const std::exception& error)
			{
				// Like a failing Record: the feature is turned off, the frame goes on.
				feature->Enabled = false;
				Logging::Write(Logging::Level::Warning,
					"[Render] Feature '" + std::string(feature->GetName()) + "' failed to extract and was disabled: " + error.what());
			}
		}

		impl->liveViews->Extract(lastCompletion, settings.Shadows);
		impl->ExtractLibraries();
		extracted = true;
	}

	void FrameRenderer::SetRenderInFlight(bool inFlight)
	{
		if (inFlight == renderInFlight)
		{
			return;
		}

		renderInFlight = inFlight;
		impl->materials->SetStaging(inFlight);
		impl->meshes->SetStaging(inFlight);
		impl->viewports->SetStaging(inFlight);

		if (!inFlight)
		{
			// The latest glint, sky and overlay set meanwhile.
			for (auto* staged : { &impl->stagedGlint, &impl->stagedSky, &impl->stagedOverlay })
			{
				if (auto apply = std::exchange(*staged, {}))
				{
					apply();
				}
			}

			impl->stagedSkyOn.reset();
			publishedStats = stats;
		}
	}

	std::mutex& FrameRenderer::GetGlyphAtlasMutex()
	{
		return impl->atlasMutex;
	}

	void FrameRenderer::WaitForFrameSlot()
	{
		if (slotPrepared || renderInFlight)
		{
			return;
		}

		const auto start = std::chrono::steady_clock::now();
		// The last frame's viewport readbacks go through its executor, before the slot moves on.
		impl->viewports->CollectReadbacks(device.GetExecutor());
		device.AdvanceFrameSlot();
		GatherTimings();
		slotWaitMilliseconds = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
		slotPrepared = true;
	}

	bool FrameRenderer::Render(const RenderFrameInput& input)
	{
		if (!extracted)
		{
			ExtractFeatures();
		}

		extracted = false;

		try
		{
			const bool rendered = RenderExtracted(input);

			if (!renderInFlight)
			{
				publishedStats = stats;
			}

			return rendered;
		}
		catch (...)
		{
			if (!renderInFlight)
			{
				publishedStats = stats;
			}

			throw;
		}
	}

	bool FrameRenderer::RemoveFeature(const RenderFeature* feature)
	{
		const auto found = std::find_if(features.begin(), features.end(),
			[&](const auto& entry)
			{
				return entry.get() == feature;
			});

		if (found == features.end())
		{
			return false;
		}

		impl->removedFeatures.push_back(feature); // Forgotten at the next extraction.
		features.erase(found);
		return true;
	}

} // namespace Engine

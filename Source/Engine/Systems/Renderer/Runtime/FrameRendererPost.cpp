#include "Engine/Systems/Renderer/Runtime/FrameRendererImpl.h"
#include "Engine/Jobs/JobSystem.h"
#include "Engine/Logging/Log.h"

#include <deque>
#include <cstdlib>
#include <type_traits>

namespace Engine
{
	R::ForwardPlusOutputs FrameRenderer::Impl::ForwardOutputs(const RenderSettings& settings, const RenderFrameInput& input,
		std::span<const std::shared_ptr<RenderFeature>> features, bool draw3D, bool temporal) const
	{
		// SWIM_FORWARD_OUTPUTS=all keeps every target (for comparisons).
		static const bool keepAll = []
		{
			const char* value = std::getenv("SWIM_FORWARD_OUTPUTS");
			return value && std::string_view(value) == "all";
		}();
		const auto& ss = settings.ScreenSpace;

		if (keepAll || !draw3D || ss.AmbientOcclusion.Enabled || ss.Reflections.Enabled || ss.Fog.Enabled ||
			settings.Debug != R::ForwardPlusDebugMode::None ||
			(settings.ReflectionProbes.Enabled && !input.ReflectionProbes.empty()) ||
			(settings.PlanarReflections.Enabled && !input.PlanarReflectors.empty()))
		{
			return R::ForwardPlusOutputs::All;
		}

		const bool screenAa = settings.AntiAliasing == AntiAliasingMode::Fxaa || settings.AntiAliasing == AntiAliasingMode::Smaa1x;
		const bool masks = std::any_of(features.begin(), features.end(),
			[](const std::shared_ptr<RenderFeature>& feature)
			{
				return feature && feature->Enabled && feature->UsesRenderMask();
			});

		// The path tracer reprojects its history with the raster velocity.
		if (temporal || settings.Lighting == R::LightingTier::PathTraced || settings.MotionBlur.Active() || (screenAa && settings.CrispAntiAliasing) || masks ||
			(ScreenLooks::Active(settings) && looksEnabled))
		{
			return R::ForwardPlusOutputs::ColorAndNormal;
		}

		return R::ForwardPlusOutputs::Color;
	}


	using namespace FrameRendererDetail;

	// SSAO, SSR and their composite, with the reflection histories they read and keep.
	R::ScreenSpaceGraphResources FrameRenderer::Impl::RecordScreenSpace(const ScreenSpaceInputs& in)
	{
		auto& I = *this;
		auto& graph = in.Graph;
		const auto& settings = in.Settings;
		const auto& camera = in.Camera;
		const auto width = in.Width;
		const auto height = in.Height;
		const auto& jitter = in.Jitter;
		const bool temporalOn = in.Temporal;
		const bool draw3D = in.Draw3D;
		const auto& targets = in.Targets;
		const auto& probeInputs = in.Probes;
		const auto& planarInputs = in.Planar;
		R::ScreenSpaceFrame ssFrame;
		ssFrame.Color = targets.Color;
		ssFrame.Depth = targets.Depth;
		ssFrame.Normal = *targets.Normal;
		ssFrame.Indirect = *targets.Indirect;
		ssFrame.Reflectance = targets.Reflectance;
		ssFrame.Specular = targets.Specular;
		ssFrame.View.View = camera.View;
		ssFrame.View.Projection = camera.Projection;
		ssFrame.View.Jitter = jitter;
		ssFrame.Settings = settings.ScreenSpace;

		if (!draw3D)
		{
			ssFrame.Settings.AmbientOcclusion.Enabled = false;
			ssFrame.Settings.Reflections.Enabled = false;
		}

		// Without a temporal resolve a moving noise pattern only crawls: hold it still.
		ssFrame.NoiseFrame = temporalOn ? static_cast<std::uint32_t>(I.frameIndex) : 0u;
		ssFrame.BackDepth = targets.BackDepth;
		ssFrame.Probes = probeInputs;
		ssFrame.Planar = planarInputs;
		// Reflections of reflections: rays read last frame's finished screen-space colour
		// (which holds its reflections, before TAA) at the hit's reprojected position.
		const bool ssrColorHistory =
			ssFrame.Settings.Reflections.Enabled && ssFrame.Settings.Reflections.History && targets.Velocity.has_value();

		for (auto& texture : I.ssrColorHistory)
		{
			if (ssrColorHistory && (!texture || texture->GetDesc().Extent.Width != width || texture->GetDesc().Extent.Height != height))
			{
				S::TextureDesc historyDesc;
				historyDesc.Extent = { width, height, 1 };
				historyDesc.PixelFormat = S::Format::RGBA16Float;
				// The screen-space output's usage: it may be written as that output (OutputUntouched).
				historyDesc.Usage = R::ScreenSpaceEffects::OutputDesc(width, height).Usage | S::TextureUsage::TransferDestination;
				historyDesc.DebugName = "Reflection colour history";
				texture = I.device.CreateTexture(historyDesc);
				I.ssrColorValid = false;
			}
		}

		if (ssrColorHistory && I.ssrColorValid)
		{
			ssFrame.History = graph.ImportTexture(*I.ssrColorHistory[I.ssrColorLatest], ResourceState::ShaderRead);
			ssFrame.Velocity = *targets.Velocity;
		}

		if (targets.Velocity)
		{
			ssFrame.Velocity = *targets.Velocity;
		}

		// The temporal reflection filter: this frame writes one history texture while the
		// other holds last frame's.
		std::optional<R::GraphTexture> reflectionHistoryNext;
		const bool reflectionTemporal = ssFrame.Settings.Reflections.Temporal && targets.Velocity &&
			(ssFrame.Settings.Reflections.Enabled || probeInputs.has_value() || planarInputs.has_value());

		if (reflectionTemporal)
		{
			for (auto& texture : I.reflectionHistory)
			{
				if (!texture || texture->GetDesc().Extent.Width != width || texture->GetDesc().Extent.Height != height)
				{
					S::TextureDesc historyDesc;
					historyDesc.Extent = { width, height, 1 };
					historyDesc.PixelFormat = S::Format::RGBA16Float;
					historyDesc.Usage = S::TextureUsage::Sampled | S::TextureUsage::Storage;
					historyDesc.DebugName = "Reflection history";
					texture = I.device.CreateTexture(historyDesc);
					I.reflectionHistoryValid = false;
				}
			}

			if (I.reflectionHistory[0] && I.reflectionHistory[1])
			{
				R::ScreenSpaceFrame::ReflectionHistoryInputs history;
				const auto next = 1u - I.reflectionHistoryLatest;

				if (I.reflectionHistoryValid)
				{
					history.Previous = graph.ImportTexture(*I.reflectionHistory[I.reflectionHistoryLatest], ResourceState::ShaderRead);
				}

				history.Next = graph.ImportTexture(*I.reflectionHistory[next], ResourceState::Undefined);
				history.Blend = ssFrame.Settings.Reflections.TemporalBlend;
				ssFrame.ReflectionTemporal = history;
				reflectionHistoryNext = history.Next;
			}
		}

		// Nothing changes the output once it is finished: it goes straight into next frame's
		// reflection colour history instead of being copied there.
		std::optional<R::GraphTexture> directHistory;

		if (ssrColorHistory && in.OutputUntouched && I.ssrColorHistory[0] && I.ssrColorHistory[1])
		{
			directHistory = graph.ImportTexture(*I.ssrColorHistory[1u - I.ssrColorLatest], ResourceState::Undefined);
			ssFrame.Output = directHistory;
		}

		auto screen = I.screenSpace->Record(graph, ssFrame);

		if (reflectionHistoryNext && !screen.Passthrough)
		{
			graph.Export(*reflectionHistoryNext, ResourceState::ShaderRead);
			I.reflectionHistoryLatest = 1u - I.reflectionHistoryLatest;
			I.reflectionHistoryValid = true;
		}
		else
		{
			I.reflectionHistoryValid = false;
		}

		// Keep this frame's finished screen-space colour for next frame's reflections.
		if (directHistory && !screen.Passthrough && screen.Output.Index == directHistory->Index &&
			screen.Output.Graph == directHistory->Graph)
		{
			graph.Export(*directHistory, ResourceState::ShaderRead);
			I.ssrColorLatest = 1u - I.ssrColorLatest;
			I.ssrColorValid = true;
		}
		else if (ssrColorHistory && I.ssrColorHistory[0] && I.ssrColorHistory[1] &&
			graph.GetDesc(screen.Output).PixelFormat == S::Format::RGBA16Float)
		{
			const auto next = 1u - I.ssrColorLatest;
			const auto source = screen.Output;
			const auto destination = graph.ImportTexture(*I.ssrColorHistory[next], ResourceState::Undefined);
			graph.AddPass(
				"Reflection colour history", S::QueueType::Graphics,
				[&](R::RenderGraphBuilder& b)
				{
					b.Read(source, ResourceState::CopySource);
					b.Write(destination, ResourceState::CopyDestination);
				},
				[source, destination, width, height](R::RenderCommandContext& c)
				{
					S::TextureCopyRegion region;
					region.Extent = { width, height, 1 };
					c.Commands().CopyTexture(c.Get(source), c.Get(destination), region);
				});
			graph.Export(destination, ResourceState::ShaderRead);
			I.ssrColorLatest = next;
			I.ssrColorValid = true;
		}
		else
		{
			I.ssrColorValid = false;
		}
		return screen;
	}

	// Render features (gameplay-added passes) run at several stages of the frame.
	R::GraphTexture FrameRenderer::Impl::RunFeatures(
		const SceneInputs& in, RenderFeatureStage stage, R::GraphTexture color, const RenderFeatureView* screenView)
	{
		using Clock = std::chrono::steady_clock;
		auto& I = *this;
		const auto& settings = in.Settings;
		const auto& features = in.Features;
		auto& stats = in.Stats;
		std::vector<RenderFeature*> ordered;

		for (const auto& feature : features)
		{
			if (feature && feature->Enabled && feature->GetStage() == stage && (settings.CinematicEffects || !feature->IsCinematic()))
			{
				ordered.push_back(feature.get());
			}
		}

		if (ordered.empty() || (!in.Draw3D && stage != RenderFeatureStage::AfterUi))
		{
			return color;
		}

		std::stable_sort(ordered.begin(), ordered.end(),
			[](const RenderFeature* a, const RenderFeature* b)
			{
				return a->GetOrder() < b->GetOrder();
			});
		RenderFeatureContext context(in.Graph, stage, screenView ? *screenView : in.FeatureView, settings, color, in.Targets.Depth, I.FeatureServices());

		// The render mask for the features that read it, at the BeforePostProcess and
		// AfterPostProcess stages (ScreenLooks::RecordMask).
		if (stage != RenderFeatureStage::BeforeTemporal && std::any_of(ordered.begin(), ordered.end(),
																  [](const RenderFeature* f)
																  {
																	  return f->UsesRenderMask();
																  }))
		{
			ScreenLookInputs maskInputs;
			maskInputs.ObjectId = in.Targets.ObjectId;
			maskInputs.Instances = in.Scene.Instances;
			maskInputs.InstanceRows = in.Scene.RowCount;
			context.SetMask(ScreenLooks::RecordMask(context, maskInputs));
		}

		for (auto* feature : ordered)
		{
			// A broken feature (missing program, wrong bindings) is switched off with a
			// log line instead of failing every frame.
			try
			{
				const auto featureStart = Clock::now();
				feature->Record(context);
				stats.FeaturePhases.push_back({ std::string(feature->GetName()) + ": record",
					std::chrono::duration<double, std::milli>(Clock::now() - featureStart).count() });
			}
			catch (const std::exception& error)
			{
				feature->Enabled = false;
				std::cerr << "[Render] Feature '" << feature->GetName() << "' disabled: " << error.what() << '\n';
			}
		}

		return context.Color();
	}

	// Features, particles, TAA, post, screen anti-aliasing and the display-referred features.
	R::GraphTexture FrameRenderer::Impl::RecordPost(const SceneInputs& in, const SceneInputs& display, R::GraphTexture sceneOutput,
		const std::optional<R::ParticleGraphResources>& particles)
	{
		auto& I = *this;
		auto& graph = in.Graph;
		const auto& settings = in.Settings;
		const auto& targets = in.Targets;
		const bool temporalOn = in.Temporal;
		R::GraphTexture sceneColor = RunFeatures(in, RenderFeatureStage::BeforeTemporal, sceneOutput);
		// Particles blend over the finished scene: drawn into the Forward+ color, the
		// screen-space composite re-fogged them with the depth behind them and the clouds
		// were composited over them wherever the sky showed through, so near the horizon
		// (thick fog, long cloud paths) whole bands of a fountain vanished. They still
		// depth-test against the scene and are resolved by TAA like everything else.
		if (particles)
		{
			const R::ParticleRenderProgram program{ I.particleAdditive.get(), I.particleAlpha.get(), I.particleRender.Layout.get() };
			I.particles->Draw(graph, *particles, program, { sceneColor, targets.Depth }, I.bindless->GetTable());
		}

		R::GraphTexture resolved = sceneColor;

		if (in.Upscale && in.Upscale->Active)
		{
			// The upscaler resolves the jittered frame in place of TAA, at the frame's size.
			resolved = I.RecordUpscale(graph, *in.Upscale, sceneColor, targets, in.Input.Camera);
			resolved = I.RecordTexelDetail(graph, resolved, display.Targets.Depth, in.Upscale->OutputWidth, in.Upscale->OutputHeight, in.Upscale->RenderWidth);
		}
		else if (temporalOn)
		{
			R::TemporalFrame temporalFrame;
			temporalFrame.Color = sceneColor;
			temporalFrame.Depth = targets.Depth;
			temporalFrame.Velocity = *targets.Velocity;
			temporalFrame.Settings = settings.Temporal;
			resolved = I.temporal->Record(graph, temporalFrame).Output;
		}

		return RecordPostDisplay(display, resolved);
	}

	// Motion blur, subframes, post, screen anti-aliasing, looks and the display-referred
	// features, at the frame's size.
	R::GraphTexture FrameRenderer::Impl::RecordPostDisplay(const SceneInputs& in, R::GraphTexture resolved)
	{
		auto& I = *this;
		auto& graph = in.Graph;
		const auto& settings = in.Settings;
		const auto& input = in.Input;
		const auto& featureView = in.FeatureView;
		const auto& targets = in.Targets;
		const bool draw3D = in.Draw3D;

		if (draw3D && targets.Velocity)
		{
			resolved = RecordMotionBlur(graph, featureView, settings, resolved, targets.Depth, *targets.Velocity, I.FeatureServices());
		}

		resolved = I.subframes.Record(graph, featureView, settings, resolved, I.FeatureServices());
		resolved = RunFeatures(in, RenderFeatureStage::BeforePostProcess, resolved);

		// Into the acquired image itself when nothing after the composite samples the frame (screen
		// anti-aliasing, looks, display-referred features, blur, screen effects): the UI draws on
		// it and no present pass copies it.
		const bool screenAntiAliasing = draw3D && (settings.AntiAliasing == AntiAliasingMode::Fxaa ||
													  settings.AntiAliasing == AntiAliasingMode::Smaa1x || settings.Sharpening > 0.0f);
		const bool afterPostFeatures = draw3D && std::any_of(in.Features.begin(), in.Features.end(),
													 [&](const auto& feature)
													 {
														 return feature && feature->Enabled && feature->GetStage() == RenderFeatureStage::AfterPostProcess &&
																(settings.CinematicEffects || !feature->IsCinematic());
													 });
		const bool direct = I.directFrame && !screenAntiAliasing && !afterPostFeatures && !(draw3D && ScreenLooks::Active(settings) && I.looksEnabled) &&
							ScreenBlurLevels(settings, featureView.Height) == 0 && !ScreenEffectsActive(settings);
		auto postOutput = direct ? *I.directFrame
								 : CreateTarget(graph, in.Width, in.Height, "", S::Format::RGBA8Unorm,
									   S::TextureUsage::Storage | S::TextureUsage::ColorAttachment | S::TextureUsage::Sampled |
										   S::TextureUsage::TransferSource,
									   "Frame");
		R::PostProcessFrame postFrame;
		postFrame.Source = resolved;
		postFrame.Output = postOutput;
		postFrame.Settings = settings.Post;

		postFrame.Settings.Output.Encoding = R::OutputEncoding::Srgb;
		postFrame.DeltaTime = std::clamp(std::isfinite(input.DeltaTime) ? input.DeltaTime : 0.0f, 0.0f, 1.0f);
		I.post->Record(graph, postFrame);

		if (draw3D &&
			(settings.AntiAliasing == AntiAliasingMode::Fxaa || settings.AntiAliasing == AntiAliasingMode::Smaa1x ||
				settings.Sharpening > 0.0f))
		{
			// Only crisp anti-aliasing looks at the normals; without it nothing may have written them
			// this frame (ForwardOutputs).
			postOutput = RecordScreenAntiAliasing(graph, featureView, settings, postOutput, targets.Depth,
				settings.CrispAntiAliasing ? targets.Normal : std::nullopt, I.FeatureServices());
		}

		// Editing looks (RenderSettings::Looks and the edit's deep glow, Effects.Glow) on the
		// display-referred frame, before the display-referred features and transitions.
		if (draw3D && ScreenLooks::Active(settings) && I.looksEnabled)
		{
			RenderFeatureContext context(graph, RenderFeatureStage::AfterPostProcess, featureView, settings, postOutput, targets.Depth,
				I.FeatureServices());
			ScreenLookInputs looksInputs;
			looksInputs.ObjectId = targets.ObjectId;
			looksInputs.Instances = in.Scene.Instances;
			looksInputs.InstanceRows = in.Scene.RowCount;
			looksInputs.Velocity = targets.Velocity;

			try
			{
				I.looks.Record(context, looksInputs);
				postOutput = context.Color();
			}
			catch (const std::exception& error)
			{
				// A broken program is switched off with a log line instead of failing every frame.
				I.looksEnabled = false;
				Logging::Write(Logging::Level::Error, std::string("[Render] Screen looks disabled: ") + error.what());
			}
		}

		{
			// Display-referred features write their own RGBA8 target; the UI and the
			// presentation then use it (it keeps the Frame target's usages).
			const auto finalColor = RunFeatures(in, RenderFeatureStage::AfterPostProcess, postOutput);

			if (finalColor != postOutput)
			{
				postOutput = finalColor;
			}
		}

		// The screen blur (menu backdrops) last, so it blurs everything the UI is drawn over
		// (or RecordUi runs it between UI layers).
		in.Stats.BlurLevels = ScreenBlurLevels(settings, featureView.Height);

		if (in.Stats.BlurLevels > 0 && !settings.Blur.AfterUiLayer)
		{
			postOutput = RecordScreenBlur(graph, featureView, settings, postOutput, I.FeatureServices());
		}

		// Edit effects (fades, flashes, letterbox) cover the blurred frame, under the UI.
		in.Stats.ScreenEffects = ScreenEffectsActive(settings);
		postOutput = RecordScreenEffects(graph, featureView, settings, postOutput, I.FeatureServices());
		return postOutput;
	}

	// Scene viewports (UI images) and the UI documents, drawn over target.
	R::GraphTexture FrameRenderer::Impl::RecordUi(const SceneInputs& in, R::GraphTexture target, const S::TimelinePoint& lastCompletion,
		bool& atlasPending, bool& viewportsPending, UiPass pass, const RenderFeatureView* windowView)
	{
		auto& I = *this;
		const RenderFeatureView& blurView = windowView ? *windowView : in.FeatureView;
		auto& graph = in.Graph;
		const auto& settings = in.Settings;
		const auto& input = in.Input;
		const auto& targets = in.Targets;
		const auto& glint = in.Glint;
		auto& stats = in.Stats;
		std::vector<R::GraphTexture> viewportTextures;

		if (pass != UiPass::World && I.viewports->GetStats().Viewports > 0)
		{
			viewportTextures = I.viewports->Record(graph, *I.geometry, in.Geometry, *I.residency,
				{ I.sceneViewportPipeline.get(), I.sceneViewport.Layout.get(), I.sceneViewportTranslucentPipeline.get(),
					I.sceneViewportOverlayPipeline.get(), I.sceneViewportOverlayDepthPipeline.get() },
				I.bindless->GetTable(), I.materialSampler, I.pointMaterialSampler);
			viewportsPending = true;
		}

		// Pictures in picture (LiveViews::GetImage).
		viewportTextures.insert(viewportTextures.end(), I.frameLiveTextures.begin(), I.frameLiveTextures.end());
		stats.UiQuads = 0;
		// The screen blur between UI layers (RecordPost ran it already when AfterUiLayer is unset).
		bool blurPending = stats.BlurLevels > 0 && settings.Blur.AfterUiLayer.has_value() && pass != UiPass::World;
		const auto blurBefore = [&](std::int32_t layer)
		{
			if (blurPending && layer > *settings.Blur.AfterUiLayer)
			{
				target = RecordScreenBlur(graph, blurView, settings, target, I.FeatureServices());
				blurPending = false;
			}
		};

		if (settings.Ui && !input.Ui.empty() && input.GlyphAtlas)
		{
			// Once per frame: a second UI pass (main viewport) reuses the first one's upload,
			// since the atlas allows one pending frame until CommitFrame or AbortFrame.
			if (!atlasPending)
			{
				if (I.attachedAtlas && I.attachedAtlas != input.GlyphAtlas)
				{
					I.atlasTextures->Release(lastCompletion);
				}

				I.attachedAtlas = input.GlyphAtlas;
				// Nothing may throw between Update and the flag, or AbortFrame would skip the atlas.
				static_assert(std::is_nothrow_move_assignable_v<R::UiAtlasFrame>);
				{
					std::scoped_lock atlasLock(I.atlasMutex);
					I.uiAtlasFrame = I.atlasTextures->Update(graph, *input.GlyphAtlas);
				}
				atlasPending = true;
			}

			const R::UiAtlasFrame& atlasFrame = I.uiAtlasFrame;
			const R::UiRenderProgram program{ I.uiPipeline.get(), I.uiQuad.Layout.get(), I.uiDepthPipeline.get(), I.uiInvertPipeline.get(),
				I.uiInvertDepthPipeline.get() };

			// Layer of a quad: its item's UiDrawItem::Layer plus the node's UiStyle::Layer. Layers
			// draw in ascending order, items in list order within a layer.
			struct Painted
			{
				const UiDrawItem* Item = nullptr;
				std::span<const Swim::UI::UiPaintQuad> Paint;
				bool Layered = false; // Some quad has a node layer.
			};

			std::vector<Painted> painted;
			std::vector<std::int32_t> layers;

			for (const auto& item : input.Ui)
			{
				if ((!item.Document && !item.Painted) || item.Opacity <= 0.0f)
				{
					continue;
				}

				// World panels belong to the scene (its depth and rect), overlays to the window.
				if ((pass == UiPass::World && !item.ClipFromCanvas) || (pass == UiPass::Screen && item.ClipFromCanvas))
				{
					continue;
				}

				Painted entry{ &item, {} };

				if (item.Painted)
				{
					entry.Paint = *item.Painted;
				}
				else
				{
					auto& document = *item.Document;
					document.EnsureLayout();
					entry.Paint = document.Paint(*input.GlyphAtlas,
						!I.jobs || !I.jobs->IsRunning() ? Swim::Text::GlyphAtlas::ParallelFor{}
														: [&I](std::size_t count, const std::function<void(std::size_t)>& body)
						{
							I.jobs->ParallelFor(count, 1,
								[&](std::size_t begin, std::size_t end, std::uint32_t)
								{
									for (std::size_t i = begin; i < end; ++i)
									{
										body(i);
									}
								});
						});
				}

				layers.push_back(item.Layer);

				for (const auto& quad : entry.Paint)
				{
					if (quad.Layer != 0)
					{
						entry.Layered = true;
						layers.push_back(item.Layer + quad.Layer);
					}
				}

				painted.push_back(entry);
			}

			std::sort(layers.begin(), layers.end());
			layers.erase(std::unique(layers.begin(), layers.end()), layers.end());
			// Consecutive items draw in one pass (one barrier on the target, not one per document);
			// a blur between layers or a change of depth starts the next.
			std::deque<std::vector<Swim::UI::UiPaintQuad>> subsets;
			std::vector<R::UiRenderFrame> batch;
			const auto flush = [&]
			{
				if (batch.empty())
				{
					return;
				}

				if (I.ui->RecordBatch(graph, batch, program, I.bindless->GetTable()))
				{
					stats.UiQuads += I.ui->GetStats().Quads;
				}

				batch.clear();
				subsets.clear();
			};

			for (const auto layer : layers)
			{
				if (blurPending && layer > *settings.Blur.AfterUiLayer)
				{
					flush();
				}

				blurBefore(layer);

				for (const auto& entry : painted)
				{
					const auto& item = *entry.Item;
					auto paint = entry.Paint;

					if (entry.Layered)
					{
						auto& subset = subsets.emplace_back();

						for (const auto& quad : entry.Paint)
						{
							if (item.Layer + quad.Layer == layer)
							{
								subset.push_back(quad);
							}
						}

						paint = subset;
					}
					else if (item.Layer != layer)
					{
						continue;
					}

					if (paint.empty())
					{
						continue;
					}

					R::UiRenderFrame uiFrame;
					uiFrame.Paint = paint;
					uiFrame.PaintRevision = entry.Layered || !item.Painted ? 0 : item.PaintRevision;
					uiFrame.Target = target;
					uiFrame.DpiScale = item.DpiScale;
					uiFrame.OffsetX = item.ClipFromCanvas ? 0.0f : item.OffsetX;
					uiFrame.OffsetY = item.ClipFromCanvas ? 0.0f : item.OffsetY;
					uiFrame.ClipFromCanvas = item.ClipFromCanvas;

					if (item.ClipFromCanvas && item.DepthTest)
					{
						uiFrame.Depth = targets.Depth;
					}

					uiFrame.Opacity = std::clamp(item.Opacity, 0.0f, 1.0f);
					uiFrame.Atlas = &atlasFrame;
					uiFrame.Images = viewportTextures;
					uiFrame.Composition.Encoding = R::UiOutputEncoding::Srgb;
					uiFrame.Glint.Mode = glint.Source[0];
					uiFrame.Glint.Color = glint.ColorA;
					uiFrame.Glint.Texture = glint.Source[1];
					uiFrame.Glint.Sampler = glint.Source[2];
					uiFrame.Glint.Time = glint.Motion[3] * glint.Extra[3];

					if (!batch.empty() && batch.front().Depth != uiFrame.Depth)
					{
						flush();
					}

					batch.push_back(uiFrame);
				}
			}

			flush();
		}

		if (blurPending)
		{
			target = RecordScreenBlur(graph, blurView, settings, target, I.FeatureServices());
		}

		return target;
	}

	// The frame into the swapchain image, or the slot's held copy when the image is acquired late.
	void FrameRenderer::Impl::RecordPresentation(R::RenderGraph& graph, const RenderDevice::Frame& frame, bool lateAcquire,
		R::GraphTexture postOutput, std::uint32_t width, std::uint32_t height)
	{
		if (lateAcquire)
		{
			// Built before the image is acquired: the frame goes to this slot's held copy,
			// and a second, small submission draws it into the image once acquired (the
			// acquire waits for the previous present, which can block until its GPU work
			// is done; meanwhile this frame's GPU work already runs).
			auto& held = HeldFrame(renderDevice.GetFrameSlot(), width, height);
			const auto target = graph.ImportTexture(*held.Texture, held.State);
			AddPresentPass(graph, postOutput, target, GetPresentPipeline(S::Format::RGBA8Unorm), *present.Layout, *presentSampler, false,
				width, height);
			graph.Export(target, ResourceState::ShaderRead);
			graph.OnAbandoned(
				[this, slot = renderDevice.GetFrameSlot(), state = held.State]
				{
					heldFrames[slot].State = state;
				});
			held.State = ResourceState::ShaderRead;
		}
		else if (frame.Target)
		{
			const auto surface =
				directFrame ? *directFrame : graph.ImportTexture(*frame.Target, frame.Presented ? ResourceState::Present : ResourceState::Undefined);

			if (postOutput != surface)
			{
				const auto format = renderDevice.GetSwapchainFormat();
				AddPresentPass(graph, postOutput, surface, GetPresentPipeline(format), *present.Layout, *presentSampler, IsSrgbFormat(format),
					width, height);
			}

			graph.Export(surface, ResourceState::Present);
		}
		else
		{
			// Headless: keep the frame alive to the end of the graph.
			graph.Export(postOutput, ResourceState::ShaderRead);
		}
	}

	// An acquired image whose frame failed goes back to the swapchain cleared: every acquired
	// image must be presented before the swapchain can be replaced.
	void FrameRenderer::Impl::ReturnImage(const RenderDevice::Frame& frame, std::uint32_t width, std::uint32_t height)
	{
		if (!frame.Valid || !frame.Target)
		{
			return;
		}

		// Called while a failed frame is handled: a second failure here must not replace the first.
		try
		{
		R::RenderGraph graph;
		const auto surface = graph.ImportTexture(*frame.Target, frame.Presented ? ResourceState::Present : ResourceState::Undefined);
		graph.AddPass(
			"Present (failed frame)", S::QueueType::Graphics,
			[&](R::RenderGraphBuilder& b)
			{
				b.Write(surface, ResourceState::ColorAttachment);
			},
			[surface, width, height](R::RenderCommandContext& c)
			{
				S::RenderingAttachmentDesc attachment{};
				attachment.View = &c.CreateView(surface);
				attachment.Load = S::LoadOp::Clear;
				auto& list = c.Commands();
				list.BeginRendering({ { &attachment, 1 }, nullptr, { width, height } });
				list.EndRendering();
			});
		graph.Export(surface, ResourceState::Present);
		renderDevice.SetLastCompletion(renderDevice.GetExecutor().Execute(graph.Compile(), renderDevice.GetSubmit(frame)));
		renderDevice.Present(frame);
		}
		catch (const std::exception& error)
		{
			Logging::Write(Logging::Level::Error, std::string("[Render] Could not return a failed frame's image: ") + error.what());
		}
	}

	// The held frame into the acquired image (a second, small submission).
	S::TimelinePoint FrameRenderer::Impl::PresentHeldFrame(const RenderDevice::Frame& frame, std::uint32_t width, std::uint32_t height)
	{
		auto& held = heldFrames[renderDevice.GetFrameSlot()];
		R::RenderGraph presentGraph;
		const auto source = presentGraph.ImportTexture(*held.Texture, held.State);
		const auto surface = presentGraph.ImportTexture(*frame.Target, frame.Presented ? ResourceState::Present : ResourceState::Undefined);
		const auto format = renderDevice.GetSwapchainFormat();
		AddPresentPass(presentGraph, source, surface, GetPresentPipeline(format), *present.Layout, *presentSampler, IsSrgbFormat(format),
			width, height);
		presentGraph.Export(surface, ResourceState::Present);
		presentGraph.Export(source, ResourceState::ShaderRead);
		return renderDevice.GetPresentExecutor().Execute(presentGraph.Compile(presentGraphCache), renderDevice.GetSubmit(frame));
	}

} // namespace Engine

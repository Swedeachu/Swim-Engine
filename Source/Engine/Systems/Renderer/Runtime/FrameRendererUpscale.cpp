#include "Engine/Systems/Renderer/Runtime/FrameRendererImpl.h"
#include "Engine/Logging/Log.h"

#include <glm/gtc/type_ptr.hpp>

#include <cmath>
#include <cstring>

// Upscaling, frame generation and low latency (RenderSettings::Upscaling, FrameGeneration and
// LowLatency) through the device's upscaler (Rhi::Upscaler): the render size, the upscaler's
// pass in place of TAA, the output-size guides for the passes after it, and the frame
// generator's inputs.
namespace Engine
{

	using namespace FrameRendererDetail;

	namespace
	{
		S::UpscalerQuality ToQuality(UpscalingMode mode, std::uint32_t height)
		{
			switch (mode)
			{
			case UpscalingMode::Native:
				return S::UpscalerQuality::Native;
			case UpscalingMode::Quality:
				return S::UpscalerQuality::Quality;
			case UpscalingMode::Balanced:
				return S::UpscalerQuality::Balanced;
			case UpscalingMode::Performance:
				return S::UpscalerQuality::Performance;
			case UpscalingMode::UltraPerformance:
				return S::UpscalerQuality::UltraPerformance;
			case UpscalingMode::Auto:
			case UpscalingMode::Off:
				break;
			}

			// NVIDIA's recommendation by output resolution.
			return height <= 1080 ? S::UpscalerQuality::Quality
				 : height <= 1440 ? S::UpscalerQuality::Balanced
				 : height <= 2160 ? S::UpscalerQuality::Performance
								  : S::UpscalerQuality::UltraPerformance;
		}

		glm::mat4 FromRowMajor(const std::array<float, 16>& m)
		{
			return glm::transpose(glm::make_mat4(m.data()));
		}

		// Row-major with row vectors (Rhi::UpscalerFrameConstants) from a glm matrix.
		std::array<float, 16> ToRowVector(const glm::mat4& matrix)
		{
			std::array<float, 16> result{};
			std::memcpy(result.data(), glm::value_ptr(matrix), sizeof(result));
			return result;
		}

		constexpr std::array<S::Format, 3> GuideFormats{ R::ForwardPlusRenderer::ObjectIdFormat, R::ForwardPlusRenderer::VelocityFormat,
			R::ForwardPlusRenderer::NormalFormat };
		constexpr std::array<S::BlendAttachmentState, 3> GuideBlends{};
		constexpr std::array<S::Format, 1> UiFormats{ S::Format::RGBA8Unorm };
		constexpr std::array<S::BlendAttachmentState, 1> UiBlends{};

		struct GuideConstants
		{
			std::uint32_t Source[2];
			std::uint32_t Output[2];
		};
	} // namespace

	Swim::Rhi::UpscalerCapabilities FrameRenderer::GetUpscalerCapabilities() const
	{
		auto* upscaler = device.GetUpscaler();
		return upscaler ? upscaler->GetCapabilities() : Swim::Rhi::UpscalerCapabilities{};
	}

	bool FrameRenderer::Impl::LoadUpscalePrograms()
	{
		if (upscaleGuidesPipeline)
		{
			return true;
		}

		if (upscaleFailed)
		{
			return false;
		}

		try
		{
			if (!shaders.Contains("UpscaleGuides") || !shaders.Contains("UpscaleUi"))
			{
				throw std::runtime_error("the UpscaleGuides and UpscaleUi shaders are missing");
			}

			upscaleGuides = LoadDrawProgram("UpscaleGuides", nullptr);
			S::GraphicsPipelineDesc guides{};
			guides.Program = upscaleGuides.Program.get();
			guides.Layout = upscaleGuides.Layout.get();
			guides.ColorFormats = GuideFormats;
			guides.BlendAttachments = GuideBlends;
			guides.DepthStencilFormat = R::CanonicalDepthFormat;
			guides.DepthStencil.DepthTest = true; // Always passes; on for the depth write.
			guides.DepthStencil.DepthWrite = true;
			guides.DepthStencil.DepthCompare = S::CompareOp::Always;
			guides.Raster.Cull = S::CullMode::None;
			guides.DebugName = "Upscale guides";
			auto guidesPipeline = Require(device.CreateGraphicsPipeline(guides), "upscale guides");

			upscaleUi = LoadDrawProgram("UpscaleUi", nullptr);
			S::GraphicsPipelineDesc ui{};
			ui.Program = upscaleUi.Program.get();
			ui.Layout = upscaleUi.Layout.get();
			ui.ColorFormats = UiFormats;
			ui.BlendAttachments = UiBlends;
			ui.DepthStencil.DepthTest = false;
			ui.DepthStencil.DepthWrite = false;
			ui.Raster.Cull = S::CullMode::None;
			ui.DebugName = "Frame generation UI";
			upscaleUiPipeline = Require(device.CreateGraphicsPipeline(ui), "frame generation UI");
			upscaleGuidesPipeline = std::move(guidesPipeline);
			return true;
		}
		catch (const std::exception& error)
		{
			upscaleFailed = true;
			Logging::Write(Logging::Level::Warning, std::string("[Render] Upscaling is unavailable: ") + error.what());
			return false;
		}
	}

	// The upscaler's pass costs about the same whatever the scene, so a light frame is faster
	// without it. Measured from the sampled GPU timings, with a hold after each switch (its
	// history restarts) so it does not flicker between the two.
	bool FrameRenderer::Impl::AutoUpscale(const RenderStats& stats, double pixelRatio, std::uint32_t width, std::uint32_t height)
	{
		if (autoUpscaleHold > 0)
		{
			--autoUpscaleHold;
			return autoUpscaleOn;
		}

		if (!stats.GpuTimingsAvailable || stats.GpuSamples == autoUpscaleSample || stats.GpuMilliseconds <= 0.0)
		{
			return autoUpscaleOn;
		}

		autoUpscaleSample = stats.GpuSamples;
		double pass = 0.0;

		for (const auto& timing : stats.GpuPasses)
		{
			if (timing.Name == "Upscale")
			{
				pass = timing.Milliseconds;
			}
		}

		if (autoUpscaleOn && pass > 0.0)
		{
			upscalePassMilliseconds = pass;
		}

		// Before a measurement: about 0.9 ms per output megapixel (DLSS on a laptop RTX 4070).
		const double cost = upscalePassMilliseconds > 0.0 ? upscalePassMilliseconds : 0.9 * double(width) * double(height) / 1.0e6;
		// Most of a frame's GPU time scales with its pixels; count 70% of it.
		const double scale = 0.3 + 0.7 / std::max(pixelRatio, 1.0);
		bool wanted = autoUpscaleOn;

		if (autoUpscaleOn)
		{
			const double scene = std::max(stats.GpuMilliseconds - (pass > 0.0 ? pass : cost), 0.0);
			wanted = scene / scale - stats.GpuMilliseconds > 0.5;
		}
		else
		{
			wanted = stats.GpuMilliseconds - (stats.GpuMilliseconds * scale + cost) > 1.0;
		}

		if (wanted != autoUpscaleOn)
		{
			autoUpscaleOn = wanted;
			autoUpscaleHold = 240;
		}

		return autoUpscaleOn;
	}

	FrameRenderer::Impl::UpscalePlan FrameRenderer::Impl::PlanUpscale(RenderSettings& settings, const RenderFrameInput& input,
		const RenderStats& stats, std::uint32_t width, std::uint32_t height, bool viewport, bool draw3D)
	{
		UpscalePlan plan;
		plan.Upscaler = renderDevice.GetUpscaler();
		plan.OutputWidth = width;
		plan.OutputHeight = height;

		if (!plan.Upscaler)
		{
			return plan;
		}

		auto& upscaler = *plan.Upscaler;
		const auto capabilities = upscaler.GetCapabilities();

		if (!capabilities.Status.empty() && capabilities.Status != upscaleStatusLogged)
		{
			upscaleStatusLogged = capabilities.Status;
			Logging::Write(Logging::Level::Info, "[Render] " + capabilities.Name + ": " + capabilities.Status);
		}

		// Frame generation needs the latency markers and their low-latency queue.
		const bool generate = capabilities.FrameGeneration && settings.FrameGeneration.Mode != FrameGenerationSetting::Off;
		auto latency = settings.LowLatency;

		if (generate && latency == LowLatencyMode::Off)
		{
			latency = LowLatencyMode::On;
		}

		if (capabilities.LowLatency)
		{
			upscaler.SetLatency(latency == LowLatencyMode::Boost ? S::LatencyMode::Boost
								: latency == LowLatencyMode::On	 ? S::LatencyMode::On
																 : S::LatencyMode::Off,
				0);
		}

		if (capabilities.FrameGeneration)
		{
			S::FrameGenerationDesc frameGeneration;
			frameGeneration.Mode = !generate ? S::FrameGenerationMode::Off
								 : settings.FrameGeneration.Mode == FrameGenerationSetting::Dynamic ? S::FrameGenerationMode::Dynamic
																									: S::FrameGenerationMode::Fixed;
			frameGeneration.GeneratedFrames = settings.FrameGeneration.Frames;
			frameGeneration.TargetFps = settings.FrameGeneration.TargetFps;
			// At or above the refresh rate the screen cannot show generated frames, and their cost
			// only lowers the real frame rate: frame generation rests until the game renders below
			// 90% of it. Switches at most once a second.
			const auto now = std::chrono::steady_clock::now();

			if (renderedFrameLast != std::chrono::steady_clock::time_point{})
			{
				const double seconds = std::chrono::duration<double>(now - renderedFrameLast).count();
				renderedFrameSeconds = renderedFrameSeconds == 0.0 || seconds > 0.25 ? seconds : renderedFrameSeconds * 0.9 + seconds * 0.1;
			}

			renderedFrameLast = now;
			const double refresh = input.DisplayRefreshRate;
			const double rendered = renderedFrameSeconds > 0.0 ? 1.0 / renderedFrameSeconds : 0.0;
			const bool settled = now - frameGenerationSwitched > std::chrono::seconds(1);

			if (!generate || refresh <= 0.0)
			{
				frameGenerationResting = false;
			}
			else if (settled && !frameGenerationResting && rendered >= refresh)
			{
				frameGenerationResting = true;
				frameGenerationSwitched = now;
			}
			else if (settled && frameGenerationResting && rendered < refresh * 0.9)
			{
				frameGenerationResting = false;
				frameGenerationSwitched = now;
			}

			// A main viewport has no full-window guides, and a frame without the 3D scene has no motion.
			frameGeneration.Paused = settings.FrameGeneration.Paused || viewport || !draw3D || input.SceneSize.has_value() || frameGenerationResting;
			plan.FrameGenerationResting = generate && frameGenerationResting ? static_cast<float>(refresh) : 0.0f;

			if (upscaler.SetFrameGeneration(frameGeneration))
			{
				renderDevice.RebuildSwapchain();
			}

			plan.FrameGeneration = generate && !frameGeneration.Paused;
		}

		if (settings.Upscaling == UpscalingMode::Off || !capabilities.SuperResolution || !draw3D || !LoadUpscalePrograms())
		{
			upscaleWasActive = false;
			return plan;
		}

		// A path traced frame is denoised by ray reconstruction, which runs as the upscaler: Auto keeps it on.
		const bool denoise = settings.Lighting == R::LightingTier::PathTraced && settings.PathTracing.RayReconstruction &&
			capabilities.RayReconstruction;
		plan.Quality = ToQuality(settings.Upscaling, height);

		// One sample per pixel leaves the denoiser little to rebuild from: Auto renders one step
		// closer to full size (Quality at 1440p) for a sharp, steady picture.
		if (denoise && settings.Upscaling == UpscalingMode::Auto)
		{
			plan.Quality = plan.Quality == S::UpscalerQuality::UltraPerformance ? S::UpscalerQuality::Performance
				: plan.Quality == S::UpscalerQuality::Performance				 ? S::UpscalerQuality::Balanced
																				 : S::UpscalerQuality::Quality;
		}

		const auto size = upscaler.GetRenderSize(plan.Quality, { width, height });

		if (!size)
		{
			upscaleWasActive = false;
			return plan;
		}

		if (settings.Upscaling == UpscalingMode::Auto && !denoise &&
			!AutoUpscale(stats, double(width) * double(height) / (double(size->Optimal.Width) * double(size->Optimal.Height)), width, height))
		{
			upscaleWasActive = false;
			return plan;
		}

		plan.Active = true;
		plan.RenderWidth = std::clamp(size->Optimal.Width, 1u, width);
		plan.RenderHeight = std::clamp(size->Optimal.Height, 1u, height);
		const std::array<std::uint32_t, 2> renderSize{ plan.RenderWidth, plan.RenderHeight };
		plan.Reset = !upscaleWasActive || renderSize != upscaleRenderSize;
		upscaleRenderSize = renderSize;
		upscaleWasActive = true;

		// The upscaler is the frame's anti-aliasing: jittered, with motion vectors, no screen
		// anti-aliasing on its output. Its jitter sequence covers every output pixel's
		// sub-positions: at least 8 phases per render pixel's share of output pixels.
		settings.AntiAliasing = AntiAliasingMode::Taa;
		settings.TemporalAntiAliasing = true;
		settings.MsaaSamples = 1;
		settings.Sharpening = settings.UpscaledSharpening;
		const double ratio = double(width) / double(plan.RenderWidth);
		const auto phases = static_cast<std::uint32_t>(std::ceil(8.0 * ratio * ratio));
		settings.Temporal.JitterPhases = std::clamp(std::max(phases, settings.Temporal.JitterPhases), 8u, R::MaxJitterPhases);
		return plan;
	}

	void FrameRenderer::Impl::SetUpscaleConstants(const UpscalePlan& plan, const RenderFrameInput& input,
		const std::array<float, 16>& viewProjection, const std::array<float, 2>& jitterPixels, bool cut)
	{
		const auto& camera = input.Camera;
		const glm::mat4 projection = FromRowMajor(camera.Projection);
		const glm::mat4 current = FromRowMajor(viewProjection);
		const glm::mat4 previous = previousViewProjection ? FromRowMajor(*previousViewProjection) : current;
		// In double precision: far from the origin the camera's place takes up most of a float's digits.
		const glm::dmat4 toPrevious = glm::dmat4(previous) * glm::inverse(glm::dmat4(current));
		const glm::mat4 clipToPrevious(toPrevious);
		S::UpscalerFrameConstants constants;
		constants.ViewToClip = ToRowVector(projection);
		constants.ClipToView = ToRowVector(glm::inverse(projection));
		constants.ClipToPreviousClip = ToRowVector(clipToPrevious);
		constants.PreviousClipToClip = ToRowVector(glm::mat4(glm::inverse(toPrevious)));
		constants.JitterPixels = plan.Active ? jitterPixels : std::array<float, 2>{ 0.0f, 0.0f };
		// Velocity is current minus previous UV (ForwardPlus::MotionVector); the upscaler wants
		// previous minus current.
		constants.MotionScale = { -1.0f, -1.0f };
		constants.CameraPosition = camera.Position;
		constants.CameraUp = camera.Up;
		constants.CameraRight = camera.Right;
		constants.CameraForward = camera.Forward;
		constants.Near = camera.Near;
		constants.Far = camera.Far;
		constants.VerticalFov = camera.VerticalFov;
		constants.Aspect = camera.Aspect;
		constants.DepthInverted = R::CanonicalDepthConvention == R::DepthConvention::ReverseZ;
		constants.Reset = cut;
		plan.Upscaler->SetConstants(constants);
	}

	R::GraphTexture FrameRenderer::Impl::RecordUpscale(
		R::RenderGraph& graph, const UpscalePlan& plan, R::GraphTexture color, const R::ForwardPlusTargets& targets, const RenderCamera& camera)
	{
		const auto output = CreateTarget(graph, plan.OutputWidth, plan.OutputHeight, "", R::ForwardPlusRenderer::ColorFormat,
			S::TextureUsage::Storage | S::TextureUsage::Sampled | S::TextureUsage::ColorAttachment | S::TextureUsage::TransferSource |
				S::TextureUsage::TransferDestination,
			"Upscaled color");
		const auto depth = targets.Depth;
		const auto velocity = *targets.Velocity;
		auto* upscaler = plan.Upscaler;
		const S::Extent2D renderSize{ plan.RenderWidth, plan.RenderHeight };
		const S::Extent2D outputSize{ plan.OutputWidth, plan.OutputHeight };
		const auto quality = plan.Quality;
		// A path traced frame for ray reconstruction (RecordPathTracing left its guides).
		std::optional<PathTracingState::Guides> guides;
		S::DenoiseGuides matrices;

		if (pathTracing.FrameGuides && pathTracing.FrameGuides->Graph == color.Graph)
		{
			guides = pathTracing.FrameGuides;
			const glm::mat4 view = FromRowMajor(camera.View);
			matrices.WorldToView = ToRowVector(view);
			matrices.ViewToWorld = ToRowVector(glm::inverse(view));
		}

		pathTracing.FrameGuides.reset();
		graph.AddPass(
			guides ? "Upscale and denoise" : "Upscale", S::QueueType::Graphics,
			[&](R::RenderGraphBuilder& b)
			{
				b.Read(color, ResourceState::ShaderRead);
				b.Read(depth, ResourceState::ShaderRead);
				b.Read(velocity, ResourceState::ShaderRead);

				if (guides)
				{
					b.Read(guides->DiffuseAlbedo, ResourceState::ShaderRead);
					b.Read(guides->SpecularAlbedo, ResourceState::ShaderRead);
					b.Read(guides->NormalRoughness, ResourceState::ShaderRead);
					b.Read(guides->SpecularHitDistance, ResourceState::ShaderRead);
					b.Read(guides->BeforeTransparency, ResourceState::ShaderRead);
				}

				b.Write(output, ResourceState::ShaderWrite);
			},
			[=](R::RenderCommandContext& c) mutable
			{
				S::UpscaleDispatch dispatch;

				if (guides)
				{
					matrices.DiffuseAlbedo = &c.Get(guides->DiffuseAlbedo);
					matrices.SpecularAlbedo = &c.Get(guides->SpecularAlbedo);
					matrices.NormalRoughness = &c.Get(guides->NormalRoughness);
					matrices.SpecularHitDistance = &c.Get(guides->SpecularHitDistance);
					matrices.ColorBeforeTransparency = &c.Get(guides->BeforeTransparency);
					dispatch.Guides = &matrices;
				}

				dispatch.Color = &c.Get(color);
				dispatch.Depth = &c.Get(depth);
				dispatch.Motion = &c.Get(velocity);
				dispatch.Output = &c.Get(output);
				dispatch.RenderSize = renderSize;
				dispatch.OutputSize = outputSize;
				dispatch.Quality = quality;
				dispatch.Hdr = true;
				upscaler->Evaluate(c.Commands(), dispatch);
			});
		return output;
	}

	R::ForwardPlusTargets FrameRenderer::Impl::RecordUpscaleGuides(
		R::RenderGraph& graph, const UpscalePlan& plan, const R::ForwardPlusTargets& targets)
	{
		const auto width = plan.OutputWidth;
		const auto height = plan.OutputHeight;
		const auto attachmentSampled = S::TextureUsage::ColorAttachment | S::TextureUsage::Sampled;
		R::ForwardPlusTargets display = targets;
		display.ObjectId = CreateTarget(graph, width, height, "", R::ForwardPlusRenderer::ObjectIdFormat,
			attachmentSampled | S::TextureUsage::TransferSource, "Upscaled object id");
		display.Depth = CreateTarget(graph, width, height, "", R::CanonicalDepthFormat,
			S::TextureUsage::DepthStencilAttachment | S::TextureUsage::Sampled, "Upscaled depth");
		display.Velocity =
			CreateTarget(graph, width, height, "", R::ForwardPlusRenderer::VelocityFormat, attachmentSampled, "Upscaled velocity");
		display.Normal = CreateTarget(graph, width, height, "", R::ForwardPlusRenderer::NormalFormat, attachmentSampled, "Upscaled normal");
		display.BackDepth.reset();
		const std::array<R::GraphTexture, 3> inputs{ targets.ObjectId, *targets.Velocity, *targets.Normal };
		const std::array<R::GraphTexture, 3> outputs{ display.ObjectId, *display.Velocity, *display.Normal };
		const auto sourceDepth = targets.Depth;
		const auto depth = display.Depth;
		auto* pipeline = upscaleGuidesPipeline.get();
		auto* layout = upscaleGuides.Layout.get();
		const GuideConstants constants{ { plan.RenderWidth, plan.RenderHeight }, { width, height } };
		graph.AddPass(
			"Upscale guides", S::QueueType::Graphics,
			[&](R::RenderGraphBuilder& b)
			{
				for (const auto& texture : inputs)
				{
					b.Read(texture, ResourceState::ShaderRead);
				}

				b.Read(sourceDepth, ResourceState::ShaderRead);

				for (const auto& texture : outputs)
				{
					b.Write(texture, ResourceState::ColorAttachment);
				}

				b.Write(depth, ResourceState::DepthStencilWrite);
			},
			[=](R::RenderCommandContext& c)
			{
				auto table = c.CreateDescriptorTable({ layout, 0, 0, "Upscale guides" });

				if (!table)
				{
					throw std::runtime_error("FrameRenderer: cannot create the upscale guides descriptor table");
				}

				std::array<S::DescriptorWrite, 4> writes{};
				S::TextureViewDesc depthRead;
				depthRead.PixelFormat = R::CanonicalDepthFormat;
				depthRead.Aspect = S::TextureAspect::Depth;

				for (std::uint32_t i = 0; i < 3; ++i)
				{
					writes[i].Binding = i;
					writes[i].TextureResource = &c.CreateView(inputs[i]);
				}

				writes[3].Binding = 3;
				writes[3].TextureResource = &c.CreateView(sourceDepth, depthRead);
				table->WriteIfChanged(writes);
				auto& retained = static_cast<S::DescriptorTable&>(c.Retain(std::move(table)));
				std::array<S::RenderingAttachmentDesc, 3> colors{};

				for (std::uint32_t i = 0; i < 3; ++i)
				{
					colors[i].View = &c.CreateView(outputs[i]);
					colors[i].Load = S::LoadOp::Discard;
				}

				S::TextureViewDesc depthView;
				depthView.PixelFormat = R::CanonicalDepthFormat;
				const S::DepthStencilAttachmentDesc depthAttachment{ &c.CreateView(depth, depthView), S::LoadOp::Discard, S::StoreOp::Store,
					R::DepthClearValue(R::CanonicalDepthConvention), 0 };
				auto& list = c.Commands();
				list.BeginRendering({ colors, &depthAttachment, { width, height } });
				list.BindGraphicsPipeline(*pipeline);
				list.BindDescriptorTable(0, retained);
				list.PushConstants(S::ShaderStageMask::Vertex | S::ShaderStageMask::Fragment, 0, std::as_bytes(std::span(&constants, 1)));
				list.SetViewport({ 0, 0, float(width), float(height) });
				list.SetScissor({ 0, 0, width, height });
				list.Draw(3);
				list.EndRendering();
			});
		return display;
	}

	R::GraphTexture FrameRenderer::Impl::RecordHudless(R::RenderGraph& graph, R::GraphTexture frame, std::uint32_t width, std::uint32_t height)
	{
		const auto hudless = CreateTarget(graph, width, height, "", S::Format::RGBA8Unorm,
			S::TextureUsage::Sampled | S::TextureUsage::TransferDestination, "Hudless frame");
		graph.AddPass(
			"Hudless frame", S::QueueType::Graphics,
			[&](R::RenderGraphBuilder& b)
			{
				b.Read(frame, ResourceState::CopySource);
				b.Write(hudless, ResourceState::CopyDestination);
			},
			[frame, hudless, width, height](R::RenderCommandContext& c)
			{
				S::TextureCopyRegion region;
				region.Extent = { width, height, 1 };
				c.Commands().CopyTexture(c.Get(frame), c.Get(hudless), region);
			});
		return hudless;
	}

	void FrameRenderer::Impl::RecordFrameGenerationInputs(R::RenderGraph& graph, const UpscalePlan& plan, const R::ForwardPlusTargets& targets,
		R::GraphTexture hudless, R::GraphTexture final, std::uint32_t width, std::uint32_t height)
	{
		if (!targets.Velocity)
		{
			return;
		}

		std::optional<R::GraphTexture> ui;

		if (LoadUpscalePrograms())
		{
			ui = CreateTarget(graph, width, height, "", S::Format::RGBA8Unorm,
				S::TextureUsage::ColorAttachment | S::TextureUsage::Sampled, "Frame generation UI");
			auto* pipeline = upscaleUiPipeline.get();
			auto* layout = upscaleUi.Layout.get();
			const auto layer = *ui;
			graph.AddPass(
				"Frame generation UI", S::QueueType::Graphics,
				[&](R::RenderGraphBuilder& b)
				{
					b.Read(hudless, ResourceState::ShaderRead);
					b.Read(final, ResourceState::ShaderRead);
					b.Write(layer, ResourceState::ColorAttachment);
				},
				[=](R::RenderCommandContext& c)
				{
					auto table = c.CreateDescriptorTable({ layout, 0, 0, "Frame generation UI" });

					if (!table)
					{
						throw std::runtime_error("FrameRenderer: cannot create the frame generation UI descriptor table");
					}

					std::array<S::DescriptorWrite, 2> writes{};
					writes[0].Binding = 0;
					writes[0].TextureResource = &c.CreateView(hudless);
					writes[1].Binding = 1;
					writes[1].TextureResource = &c.CreateView(final);
					table->WriteIfChanged(writes);
					auto& retained = static_cast<S::DescriptorTable&>(c.Retain(std::move(table)));
					std::array<S::RenderingAttachmentDesc, 1> colors{};
					colors[0].View = &c.CreateView(layer);
					colors[0].Load = S::LoadOp::Discard;
					auto& list = c.Commands();
					list.BeginRendering({ colors, nullptr, { width, height } });
					list.BindGraphicsPipeline(*pipeline);
					list.BindDescriptorTable(0, retained);
					list.SetViewport({ 0, 0, float(width), float(height) });
					list.SetScissor({ 0, 0, width, height });
					list.Draw(3);
					list.EndRendering();
				});
		}

		const auto depth = targets.Depth;
		const auto velocity = *targets.Velocity;
		auto* upscaler = plan.Upscaler;
		const S::Extent2D renderSize{ plan.Active ? plan.RenderWidth : width, plan.Active ? plan.RenderHeight : height };
		const S::Extent2D outputSize{ width, height };
		graph.AddPass(
			"Frame generation inputs", S::QueueType::Graphics,
			[&](R::RenderGraphBuilder& b)
			{
				b.Read(depth, ResourceState::ShaderRead);
				b.Read(velocity, ResourceState::ShaderRead);
				b.Read(hudless, ResourceState::ShaderRead);

				if (ui)
				{
					b.Read(*ui, ResourceState::ShaderRead);
				}
			},
			[=](R::RenderCommandContext& c)
			{
				S::FrameGenerationInputs inputs;
				inputs.Depth = &c.Get(depth);
				inputs.Motion = &c.Get(velocity);
				inputs.Hudless = &c.Get(hudless);
				inputs.Ui = ui ? &c.Get(*ui) : nullptr;
				inputs.RenderSize = renderSize;
				inputs.OutputSize = outputSize;
				upscaler->TagFrameGeneration(c.Commands(), inputs);
			});
	}

} // namespace Engine

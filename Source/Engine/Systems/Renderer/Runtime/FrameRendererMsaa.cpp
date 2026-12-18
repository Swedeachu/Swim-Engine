#include "Engine/Systems/Renderer/Runtime/FrameRendererImpl.h"
#include "Engine/Logging/Log.h"

// Multisampled scene geometry (RenderSettings::MsaaSamples): the pipelines of the sky, depth
// prepass and opaque passes per sample count, and the resolve into the single-sample targets.
namespace Engine
{

	using namespace FrameRendererDetail;

	namespace
	{
		constexpr std::array<S::Format, 7> ResolveFormats{ R::ForwardPlusRenderer::ColorFormat, R::ForwardPlusRenderer::ObjectIdFormat,
			R::ForwardPlusRenderer::VelocityFormat, R::ForwardPlusRenderer::NormalFormat, R::ForwardPlusRenderer::IndirectFormat,
			R::ForwardPlusRenderer::ReflectanceFormat, R::ForwardPlusRenderer::SpecularFormat };
		constexpr std::array<S::BlendAttachmentState, 7> ResolveBlends{};
		constexpr std::array<S::Format, 1> SkyFormats{ R::ForwardPlusRenderer::ColorFormat };

		// The largest supported count (SampleCounts mask) at or below the wanted one.
		S::SampleCount LowerToSupported(std::uint32_t wanted, std::uint32_t supported)
		{
			for (std::uint32_t count = 16; count > 1; count /= 2)
			{
				if (count <= wanted && (supported & count) != 0)
				{
					return static_cast<S::SampleCount>(count);
				}
			}

			return S::SampleCount::X1;
		}
	} // namespace

	S::SampleCount FrameRenderer::Impl::MsaaSampleCount(const RenderSettings& settings)
	{
		const auto samples = LowerToSupported(settings.MsaaSamples, renderDevice.GetCapabilities().SampleCounts);
		const auto key = static_cast<std::uint32_t>(samples);

		if (samples == S::SampleCount::X1 || msaaPasses.contains(key))
		{
			return samples;
		}

		if (msaaFailed.contains(key))
		{
			return S::SampleCount::X1;
		}

		try
		{
			if (!shaders.Contains("ForwardDepthCoverage") || !shaders.Contains("ForwardMsaaResolve"))
			{
				throw std::runtime_error("the ForwardDepthCoverage and ForwardMsaaResolve shaders are missing");
			}

			const auto bindlessSpace = R::ForwardPlusBindlessSpace(desc.BindlessTextures, desc.BindlessSamplers);

			if (!forwardDepthCoverage.Program)
			{
				forwardDepthCoverage = LoadDrawProgram("ForwardDepthCoverage", &bindlessSpace);
			}

			for (std::uint32_t set = 0; set < msaaResolvePipelines.size(); ++set)
			{
				if (msaaResolvePipelines[set])
				{
					continue;
				}

				static constexpr std::array<const char*, 3> ResolvePrograms{ "ForwardMsaaResolve", "ForwardMsaaResolveNormal",
					"ForwardMsaaResolveColor" };

				// A lean variant missing from the shader set: those frames keep every target
				// (FrameRenderer::BuildAndExecute) instead of losing MSAA.
				if (set != 0 && !shaders.Contains(ResolvePrograms[set]))
				{
					continue;
				}

				msaaResolve[set] = LoadDrawProgram(ResolvePrograms[set], nullptr);
				const auto targets = R::ForwardPlusOpaqueTargetCount(static_cast<R::ForwardPlusOutputs>(set));
				S::GraphicsPipelineDesc resolveDesc{};
				resolveDesc.Program = msaaResolve[set].Program.get();
				resolveDesc.Layout = msaaResolve[set].Layout.get();
				resolveDesc.ColorFormats = std::span(ResolveFormats).first(targets);
				resolveDesc.BlendAttachments = std::span(ResolveBlends).first(targets);
				resolveDesc.DepthStencilFormat = R::CanonicalDepthFormat;
				resolveDesc.DepthStencil.DepthTest = true; // Always passes; on for the depth write.
				resolveDesc.DepthStencil.DepthWrite = true;
				resolveDesc.DepthStencil.DepthCompare = S::CompareOp::Always;
				resolveDesc.Raster.Cull = S::CullMode::None;
				resolveDesc.DebugName = "MSAA resolve";
				msaaResolvePipelines[set] = Require(device.CreateGraphicsPipeline(resolveDesc), "MSAA resolve");
			}

			MsaaPasses passes;
			auto opaqueDesc =
				R::ForwardPlusRenderer::PipelineDesc(R::ForwardPlusBin::Opaque, *forwardOpaque.Program, *forwardOpaque.Layout);
			opaqueDesc.Samples = samples;
			opaqueDesc.AlphaToCoverage = true;
			opaqueDesc.DebugName = "Forward+ opaque (MSAA)";
			passes.Opaque = Require(device.CreateGraphicsPipeline(opaqueDesc), "multisampled Forward+ opaque");
			auto depthDesc = R::ForwardPlusRenderer::DepthPrepassPipelineDesc(*forwardDepthCoverage.Program, *forwardDepthCoverage.Layout);
			depthDesc.Samples = samples;
			depthDesc.AlphaToCoverage = true;
			depthDesc.DebugName = "Forward+ depth prepass (MSAA)";
			passes.Depth = Require(device.CreateGraphicsPipeline(depthDesc), "multisampled Forward+ depth prepass");
			auto prepassedDesc = R::ForwardPlusRenderer::PrepassedPipelineDesc(*forwardPrepassed.Program, *forwardPrepassed.Layout);
			prepassedDesc.Samples = samples;
			prepassedDesc.AlphaToCoverage = true;
			prepassedDesc.DebugName = "Forward+ prepassed opaque (MSAA)";
			passes.Prepassed = Require(device.CreateGraphicsPipeline(prepassedDesc), "multisampled Forward+ prepassed opaque");

			for (std::uint32_t i = 0; i < 2; ++i)
			{
				const auto targets = R::ForwardPlusOpaqueTargetCount(i == 0 ? R::ForwardPlusOutputs::ColorAndNormal : R::ForwardPlusOutputs::Color);
				passes.OpaqueLean[i] = Require(device.CreateGraphicsPipeline(R::ForwardPlusRenderer::LeanPipelineDesc(opaqueDesc, targets)),
					"lean multisampled Forward+ opaque");
				passes.PrepassedLean[i] = Require(
					device.CreateGraphicsPipeline(R::ForwardPlusRenderer::LeanPipelineDesc(prepassedDesc, targets)),
					"lean multisampled Forward+ prepassed opaque");
			}
			S::GraphicsPipelineDesc skyDesc{};
			skyDesc.Program = skyBackground.Program.get();
			skyDesc.Layout = skyBackground.Layout.get();
			skyDesc.ColorFormats = SkyFormats;
			skyDesc.DepthStencilFormat = R::CanonicalDepthFormat;
			// At the far plane (reverse-Z 0), tested against the depth without writing it: over a
			// freshly cleared depth it covers everything, after the opaque pass only the background.
			skyDesc.DepthStencil.DepthTest = true;
			skyDesc.DepthStencil.DepthCompare = S::CompareOp::GreaterEqual;
			skyDesc.DepthStencil.DepthWrite = false;
			skyDesc.Raster.Cull = S::CullMode::None;
			skyDesc.Samples = samples;
			skyDesc.DebugName = "Sky background (MSAA)";
			passes.Sky = Require(device.CreateGraphicsPipeline(skyDesc), "multisampled sky background");
			static constexpr std::array<S::Format, 1> CompactSkyFormats{ R::ForwardPlusRenderer::CompactColorFormat };
			skyDesc.ColorFormats = CompactSkyFormats;
			passes.SkyCompact = Require(device.CreateGraphicsPipeline(skyDesc), "compact multisampled sky background");
			passes.OpaqueCompact = Require(device.CreateGraphicsPipeline(R::ForwardPlusRenderer::CompactPipelineDesc(opaqueDesc)),
				"compact multisampled Forward+ opaque");
			passes.PrepassedCompact = Require(device.CreateGraphicsPipeline(R::ForwardPlusRenderer::CompactPipelineDesc(prepassedDesc)),
				"compact multisampled Forward+ prepassed opaque");
			// The opaque passes only: the back depth and the transparent layers draw at one
			// sample after the resolve, and deferred local lights are off when multisampled.
			R::ForwardPlusRendererDesc forwardDesc;
			forwardDesc.Opaque = { passes.Opaque.get(), forwardOpaque.Layout.get() };
			forwardDesc.Transparent = { forwardTransparentPipeline.get(), forwardTransparent.Layout.get() };
			forwardDesc.DepthPrepass = { passes.Depth.get(), forwardDepthCoverage.Layout.get() };
			forwardDesc.OpaquePrepassed = { passes.Prepassed.get(), forwardPrepassed.Layout.get() };

			for (std::uint32_t i = 0; i < 2; ++i)
			{
				forwardDesc.OpaqueLean[i] = { passes.OpaqueLean[i].get(), forwardOpaque.Layout.get() };
				forwardDesc.OpaquePrepassedLean[i] = { passes.PrepassedLean[i].get(), forwardPrepassed.Layout.get() };
			}

			forwardDesc.TransparentLean = { forwardTransparentLeanPipeline.get(), forwardTransparent.Layout.get() };
			forwardDesc.SortPipeline = sortProgram.Pipeline.get();
			forwardDesc.SortLayout = sortProgram.Layout.get();
			forwardDesc.DrawPath = drawPath;
			passes.Forward = std::make_unique<R::ForwardPlusRenderer>(device, forwardDesc);
			forwardDesc.OpaqueLean[1] = { passes.OpaqueCompact.get(), forwardOpaque.Layout.get() };
			forwardDesc.OpaquePrepassedLean[1] = { passes.PrepassedCompact.get(), forwardPrepassed.Layout.get() };
			passes.ForwardCompact = std::make_unique<R::ForwardPlusRenderer>(device, forwardDesc);
			msaaPasses.emplace(key, std::move(passes));
			return samples;
		}
		catch (const std::exception& error)
		{
			msaaFailed.insert(key);
			Logging::Write(Logging::Level::Warning,
				"[Render] " + std::to_string(key) + "x MSAA is unavailable, drawing with one sample: " + error.what());
			return S::SampleCount::X1;
		}
	}

	void FrameRenderer::Impl::RecordMsaaResolve(R::RenderGraph& graph, const R::ForwardPlusTargets& source,
		const R::ForwardPlusTargets& target, std::uint32_t width, std::uint32_t height)
	{
		// Only the targets the frame keeps (ForwardPlusTargets::Outputs, a prefix of these).
		const auto set = static_cast<std::uint32_t>(source.Outputs == R::ForwardPlusOutputs::CompactColor ? R::ForwardPlusOutputs::Color : source.Outputs);
		const std::uint32_t count = R::ForwardPlusOpaqueTargetCount(source.Outputs);
		std::array<R::GraphTexture, 7> inputs{ source.Color, source.Color, source.Color, source.Color, source.Color, source.Color,
			source.Color };
		std::array<R::GraphTexture, 7> outputs{ target.Color, target.Color, target.Color, target.Color, target.Color, target.Color,
			target.Color };

		if (count >= 4)
		{
			inputs = { source.Color, source.ObjectId, *source.Velocity, *source.Normal, source.Color, source.Color, source.Color };
			outputs = { target.Color, target.ObjectId, *target.Velocity, *target.Normal, target.Color, target.Color, target.Color };
		}

		if (count == 7)
		{
			inputs = { source.Color, source.ObjectId, *source.Velocity, *source.Normal, *source.Indirect, *source.Reflectance,
				*source.Specular };
			outputs = { target.Color, target.ObjectId, *target.Velocity, *target.Normal, *target.Indirect, *target.Reflectance,
				*target.Specular };
		}

		const auto sourceDepth = source.Depth;
		const auto depth = target.Depth;
		auto* pipeline = msaaResolvePipelines[set].get();
		auto* layout = msaaResolve[set].Layout.get();
		graph.AddPass(
			"MSAA resolve", S::QueueType::Graphics,
			[&](R::RenderGraphBuilder& b)
			{
				for (std::uint32_t i = 0; i < count; ++i)
				{
					b.Read(inputs[i], ResourceState::ShaderRead);
				}

				b.Read(sourceDepth, ResourceState::ShaderRead);

				for (std::uint32_t i = 0; i < count; ++i)
				{
					b.Write(outputs[i], ResourceState::ColorAttachment);
				}

				b.Write(depth, ResourceState::DepthStencilWrite);
			},
			[inputs, outputs, count, sourceDepth, depth, pipeline, layout, width, height](R::RenderCommandContext& c)
			{
				auto table = c.CreateDescriptorTable({ layout, 0, 0, "MSAA resolve" });

				if (!table)
				{
					throw std::runtime_error("FrameRenderer: cannot create the MSAA resolve descriptor table");
				}

				// Bindings 0-6 are the targets, 7 the depth; a variant declares only the ones it reads.
				std::array<S::DescriptorWrite, 8> writes{};
				S::TextureViewDesc depthRead;
				depthRead.PixelFormat = R::CanonicalDepthFormat;
				depthRead.Aspect = S::TextureAspect::Depth;

				for (std::uint32_t i = 0; i < count; ++i)
				{
					writes[i].Binding = i;
					writes[i].TextureResource = &c.CreateView(inputs[i]);
				}

				writes[count].Binding = 7;
				writes[count].TextureResource = &c.CreateView(sourceDepth, depthRead);
				table->WriteIfChanged(std::span(writes.data(), count + 1));
				auto& retained = static_cast<S::DescriptorTable&>(c.Retain(std::move(table)));
				std::array<S::RenderingAttachmentDesc, 7> colors{};

				for (std::uint32_t i = 0; i < count; ++i)
				{
					colors[i].View = &c.CreateView(outputs[i]);
					colors[i].Load = S::LoadOp::Discard;
				}

				S::TextureViewDesc depthView;
				depthView.PixelFormat = R::CanonicalDepthFormat;
				const S::DepthStencilAttachmentDesc depthAttachment{ &c.CreateView(depth, depthView), S::LoadOp::Discard, S::StoreOp::Store,
					R::DepthClearValue(R::CanonicalDepthConvention), 0 };
				auto& list = c.Commands();
				list.BeginRendering({ std::span(colors.data(), count), &depthAttachment, { width, height } });
				list.BindGraphicsPipeline(*pipeline);
				list.BindDescriptorTable(0, retained);
				list.SetViewport({ 0, 0, float(width), float(height) });
				list.SetScissor({ 0, 0, width, height });
				list.Draw(3);
				list.EndRendering();
			});
	}

} // namespace Engine

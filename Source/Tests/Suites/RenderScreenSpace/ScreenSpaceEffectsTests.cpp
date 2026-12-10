#include "Engine/Systems/Renderer/RenderGraph/RenderGraphExecutor.h"
#include "Engine/Systems/Renderer/Reflections/ReflectionProbeTypes.h"
#include "Engine/Systems/Renderer/ScreenSpace/ScreenSpaceEffects.h"
#include "Tests/Fixtures/RhiFrameCapture.h"
#include "Tests/Fixtures/ScreenSpaceFixture.h"
#include "Tests/Framework/Test.h"

#include <functional>
#include <memory>
#include <stdexcept>

using namespace Swim;
using namespace Swim::Render;

namespace
{

	// Screen-space effects on the mock device: imported inputs and the four programs
	// with their reflected-style interfaces.
	struct ScreenSpaceWorld
	{
		static constexpr std::uint32_t Width = 64;
		static constexpr std::uint32_t Height = 36;

		ScreenSpaceWorld()
		{
			device.CreateTextures = true;
			executor = std::make_unique<RenderGraphExecutor>(device);
			using T = Rhi::DescriptorType;
			const auto schema = [](Testing::MockPipelineLayout& layout, std::initializer_list<std::pair<std::uint32_t, T>> bindings)
			{
				Rhi::DescriptorSchemaDesc space{ 0, {} };

				for (const auto& [binding, type] : bindings)
				{
					space.Bindings.push_back({ binding, type, 1, Rhi::ShaderStageMask::Compute });
				}

				layout.program.Interface.DescriptorSchemas = { space };
			};
			schema(aoLayout,
				{ { ScreenSpaceAoBindings::Depth, T::SampledTexture }, { ScreenSpaceAoBindings::Normal, T::SampledTexture },
					{ ScreenSpaceAoBindings::Params, T::ReadOnlyStorageBuffer }, { ScreenSpaceAoBindings::Output, T::StorageTexture } });
			{
				using R = ScreenSpaceReflectionTemporalBindings;
				schema(temporalLayout,
					{ { R::Color, T::SampledTexture }, { R::Term, T::SampledTexture }, { R::Velocity, T::SampledTexture },
						{ R::History, T::SampledTexture }, { R::Sampler, T::Sampler }, { R::Params, T::ReadOnlyStorageBuffer },
						{ R::Output, T::StorageTexture }, { R::HistoryOut, T::StorageTexture } });
			}
			schema(linearLayout,
				{ { ScreenSpaceLinearDepthBindings::Depth, T::SampledTexture },
					{ ScreenSpaceLinearDepthBindings::Params, T::ReadOnlyStorageBuffer },
					{ ScreenSpaceLinearDepthBindings::Output, T::StorageTexture } });
			schema(blurLayout,
				{ { ScreenSpaceBlurBindings::Source, T::SampledTexture }, { ScreenSpaceBlurBindings::Depth, T::SampledTexture },
					{ ScreenSpaceBlurBindings::Params, T::ReadOnlyStorageBuffer },
					{ ScreenSpaceBlurBindings::Output, T::StorageTexture } });
			schema(compositeLayout,
				{ { ScreenSpaceCompositeBindings::Color, T::SampledTexture }, { ScreenSpaceCompositeBindings::Indirect, T::SampledTexture },
					{ ScreenSpaceCompositeBindings::Ao, T::SampledTexture }, { ScreenSpaceCompositeBindings::Depth, T::SampledTexture },
					{ ScreenSpaceCompositeBindings::Params, T::ReadOnlyStorageBuffer },
					{ ScreenSpaceCompositeBindings::Output, T::StorageTexture },
					{ ScreenSpaceCompositeBindings::Reflection, T::SampledTexture },
					{ ScreenSpaceCompositeBindings::Reflectance, T::SampledTexture },
					{ ScreenSpaceCompositeBindings::Specular, T::SampledTexture },
					{ ScreenSpaceCompositeBindings::Normal, T::SampledTexture },
					{ ScreenSpaceCompositeBindings::ProbeCubes, T::SampledTexture },
					{ ScreenSpaceCompositeBindings::ProbeSampler, T::Sampler },
					{ ScreenSpaceCompositeBindings::ProbeRecords, T::ReadOnlyStorageBuffer },
					{ ScreenSpaceCompositeBindings::ObjectId, T::SampledTexture },
					{ ScreenSpaceCompositeBindings::ReflectionTermOut, T::StorageTexture },
					{ ScreenSpaceCompositeBindings::PlanarAtlas, T::SampledTexture },
					{ ScreenSpaceCompositeBindings::PlanarRecords, T::ReadOnlyStorageBuffer },
					{ ScreenSpaceCompositeBindings::ProbeFaces, T::SampledTexture } });
			using R = ScreenSpaceReflectionBindings;
			schema(reflectionLayout,
				{ { R::Depth, T::SampledTexture }, { R::Normal, T::SampledTexture }, { R::Color, T::SampledTexture },
					{ R::Indirect, T::SampledTexture }, { R::Ao, T::SampledTexture }, { R::Params, T::ReadOnlyStorageBuffer },
					{ R::Output, T::StorageTexture }, { R::Velocity, T::SampledTexture }, { R::History, T::SampledTexture },
					{ R::BackDepth, T::SampledTexture }, { R::Reflectance, T::SampledTexture } });
			const auto make = [&](Rhi::Format format, Rhi::TextureUsage usage)
			{
				Rhi::TextureDesc desc;
				desc.Extent = { Width, Height, 1 };
				desc.PixelFormat = format;
				desc.Usage = usage | Rhi::TextureUsage::Sampled;
				return device.CreateTexture(desc);
			};
			color = make(Rhi::Format::RGBA16Float, Rhi::TextureUsage::ColorAttachment);
			depth = make(Rhi::Format::D32Float, Rhi::TextureUsage::DepthStencilAttachment);
			normal = make(Rhi::Format::RGBA16Float, Rhi::TextureUsage::ColorAttachment);
			indirect = make(Rhi::Format::RGBA16Float, Rhi::TextureUsage::ColorAttachment);
			reflectance = make(Rhi::Format::RGBA16Float, Rhi::TextureUsage::ColorAttachment);
			specular = make(Rhi::Format::RGBA16Float, Rhi::TextureUsage::ColorAttachment);
			history = make(Rhi::Format::RGBA16Float, Rhi::TextureUsage::Storage);
			velocity = make(Rhi::Format::RG16Float, Rhi::TextureUsage::ColorAttachment);
			backDepth = make(Rhi::Format::D32Float, Rhi::TextureUsage::DepthStencilAttachment);
			objectId = make(Rhi::Format::R32Float, Rhi::TextureUsage::ColorAttachment);
			Rhi::TextureDesc cubes;
			cubes.Dimension = Rhi::TextureDimension::TextureCube;
			cubes.Extent = { 16, 16, 1 };
			cubes.ArrayLayers = 12;
			cubes.MipLevels = 3;
			cubes.PixelFormat = Rhi::Format::RGBA16Float;
			cubes.Usage = Rhi::TextureUsage::Sampled | Rhi::TextureUsage::Storage;
			probeCubes = device.CreateTexture(cubes);
			sampler = device.CreateSampler({});
		}

		ScreenSpaceEffectsDesc Desc()
		{
			ScreenSpaceEffectsDesc desc;
			desc.AmbientOcclusion = { &aoPipeline, &aoLayout, 0 };
			desc.Blur = { &blurPipeline, &blurLayout, 0 };
			desc.Composite = { &compositePipeline, &compositeLayout, 0 };
			desc.Reflection = { &reflectionPipeline, &reflectionLayout, 0 };
			desc.ReflectionTemporal = { &temporalPipeline, &temporalLayout, 0 };
			desc.ProbeSampler = sampler.get();
			desc.DebugName = "Test screen space";
			return desc;
		}

		ScreenSpaceFrame Frame(RenderGraph& graph, const ScreenSpaceSettings& settings = {})
		{
			ScreenSpaceFrame frame;
			frame.Color = graph.ImportTexture(*color, Rhi::ResourceState::ShaderRead);
			frame.Depth = graph.ImportTexture(*depth, Rhi::ResourceState::ShaderRead);
			frame.Normal = graph.ImportTexture(*normal, Rhi::ResourceState::ShaderRead);
			frame.Indirect = graph.ImportTexture(*indirect, Rhi::ResourceState::ShaderRead);
			frame.Reflectance = graph.ImportTexture(*reflectance, Rhi::ResourceState::ShaderRead);
			frame.Specular = graph.ImportTexture(*specular, Rhi::ResourceState::ShaderRead);
			frame.View = Testing::ScreenSpaceScene::View({ 0, 2, 6 }, { 0, 0, 0 }, float(Width) / float(Height));
			frame.Settings = settings;
			frame.NoiseFrame = 3;
			return frame;
		}

		void Run(RenderGraph& graph, GraphTexture output)
		{
			graph.Export(output, Rhi::ResourceState::ShaderRead);
			device.Commands->clear();
			executor->Execute(graph.Compile());
			executor->Wait();
		}

		std::vector<Testing::MockCommand> Commands(const std::string& kind) const
		{
			std::vector<Testing::MockCommand> result;

			for (const auto& command : *device.Commands)
			{
				if (command.Kind == kind)
				{
					result.push_back(command);
				}
			}

			return result;
		}

		const Rhi::TextureView& Bound(std::uint32_t binding) const
		{
			SWIM_REQUIRE(device.LastDescriptorTable != nullptr);
			const auto* element = device.LastDescriptorTable->Element(binding, 0);
			SWIM_REQUIRE(element != nullptr);
			return *static_cast<const Rhi::TextureView*>(element);
		}

		Testing::MockDevice device;
		std::unique_ptr<RenderGraphExecutor> executor;
		Testing::MockPipelineLayout aoLayout, blurLayout, compositeLayout, reflectionLayout, temporalLayout, linearLayout;
		Testing::MockComputePipeline aoPipeline, blurPipeline, compositePipeline, reflectionPipeline, temporalPipeline, linearPipeline;
		std::unique_ptr<Rhi::Texture> color, depth, normal, indirect, reflectance, specular, history, velocity, backDepth, objectId, probeCubes;
		std::unique_ptr<Rhi::Sampler> sampler;
	};

} // namespace

SWIM_TEST("Render.ScreenSpaceEffects", "RecordsAoBlurAndCompositeOrOnlyWhatIsEnabled")
{
	using C = ScreenSpaceCompositeBindings;
	ScreenSpaceWorld world;
	const ScreenSpaceEffects effects(world.Desc());

	// AO and fog: three dispatches in order, each 8 x 5 groups.
	{
		ScreenSpaceSettings settings;
		settings.Fog.Enabled = true;
		RenderGraph graph;
		const auto frame = world.Frame(graph, settings);
		const auto resources = effects.Record(graph, frame);
		SWIM_CHECK(!resources.Passthrough);
		SWIM_REQUIRE(resources.AmbientOcclusionRaw && resources.AmbientOcclusion && resources.Params && resources.CompositePass);
		SWIM_CHECK(graph.GetDesc(*resources.AmbientOcclusion).PixelFormat == Rhi::Format::R32Float);
		SWIM_CHECK(graph.GetDesc(resources.Output).PixelFormat == Rhi::Format::RGBA16Float);
		SWIM_CHECK_EQUAL(graph.GetDesc(resources.Output).Extent.Width, ScreenSpaceWorld::Width);
		SWIM_CHECK_EQUAL(graph.GetDesc(*resources.Params).Size, std::uint64_t(sizeof(GpuScreenSpaceParams)));
		SWIM_CHECK(resources.ParamsRecord.AoEnabled == 1u && resources.ParamsRecord.FogEnabled == 1u);
		SWIM_CHECK_EQUAL(resources.ParamsRecord.NoiseFrame, 3u);
		world.Run(graph, resources.Output);
		const auto dispatches = world.Commands("Dispatch");
		SWIM_REQUIRE_EQUAL(dispatches.size(), std::size_t(3));

		for (const auto& dispatch : dispatches)
		{
			SWIM_CHECK_EQUAL(dispatch.SourceOffset, 8u);	  // 64 / 8
			SWIM_CHECK_EQUAL(dispatch.DestinationOffset, 5u); // ceil(36 / 8)
		}

		const auto pipelines = world.Commands("BindComputePipeline");
		SWIM_REQUIRE_EQUAL(pipelines.size(), std::size_t(3));
		SWIM_CHECK(pipelines[0].Source == &world.aoPipeline && pipelines[1].Source == &world.blurPipeline &&
			pipelines[2].Source == &world.compositePipeline);
		SWIM_CHECK(world.Commands("PushConstants").empty());
		// The composite's table: the inputs, the depth through its depth aspect, and the output.
		SWIM_CHECK(&world.Bound(C::Color).GetTexture() == world.color.get());
		SWIM_CHECK(&world.Bound(C::Indirect).GetTexture() == world.indirect.get());
		const auto& depthView = world.Bound(C::Depth);
		SWIM_CHECK(&depthView.GetTexture() == world.depth.get());
		SWIM_CHECK(depthView.GetDesc().Aspect == Rhi::TextureAspect::Depth && depthView.GetDesc().PixelFormat == Rhi::Format::D32Float);
		SWIM_CHECK(world.Bound(C::Ao).GetTexture().GetDesc().PixelFormat == Rhi::Format::R32Float);
		SWIM_CHECK(world.Bound(C::Ao).GetTexture().GetDesc().Extent.Width == ScreenSpaceWorld::Width);
		SWIM_CHECK(world.Bound(C::Output).GetTexture().GetDesc().PixelFormat == Rhi::Format::RGBA16Float);
		SWIM_CHECK(world.device.LastDescriptorTable->Element(C::Params, 0) != nullptr);
		SWIM_CHECK_EQUAL(world.device.LastDescriptorTable->ElementWrites, C::Count);
	}

	// Fog only: the composite alone, with a 1x1 AO stand-in.
	{
		ScreenSpaceSettings settings;
		settings.AmbientOcclusion.Enabled = false;
		settings.Fog.Enabled = true;
		RenderGraph graph;
		const auto resources = effects.Record(graph, world.Frame(graph, settings));
		SWIM_CHECK(!resources.AmbientOcclusion && !resources.AmbientOcclusionPass && resources.CompositePass);
		world.Run(graph, resources.Output);
		SWIM_CHECK_EQUAL(world.Commands("Dispatch").size(), std::size_t(1));
		// The AO and reflection stand-ins, the six faces of the probe cube stand-in, the object id and planar atlas stand-ins.
		SWIM_CHECK_EQUAL(world.Commands("CopyBufferToTexture").size(), std::size_t(2 + 6 + 1 + 1));
		SWIM_CHECK_EQUAL(world.Bound(C::Ao).GetTexture().GetDesc().Extent.Width, 1u);
		// Reflections off: one 1x1 stand-in fills the reflection, reflectance and specular slots.
		SWIM_CHECK_EQUAL(world.Bound(C::Reflection).GetTexture().GetDesc().Extent.Width, 1u);
		SWIM_CHECK(&world.Bound(C::Reflectance).GetTexture() == &world.Bound(C::Reflection).GetTexture());
		SWIM_CHECK(&world.Bound(C::Specular).GetTexture() == &world.Bound(C::Reflection).GetTexture());
	}

	// Everything off: nothing is recorded and the color passes through.
	{
		ScreenSpaceSettings settings;
		settings.AmbientOcclusion.Enabled = false;
		RenderGraph graph;
		const auto frame = world.Frame(graph, settings);
		const auto resources = effects.Record(graph, frame);
		SWIM_CHECK(resources.Passthrough && resources.Output == frame.Color);
		SWIM_CHECK(!resources.Params && !resources.CompositePass);
		world.Run(graph, resources.Output);
		SWIM_CHECK(world.Commands("Dispatch").empty());
	}

	// R32Float depth binds without the depth aspect.
	{
		Rhi::TextureDesc desc;
		desc.Extent = { ScreenSpaceWorld::Width, ScreenSpaceWorld::Height, 1 };
		desc.PixelFormat = Rhi::Format::R32Float;
		desc.Usage = Rhi::TextureUsage::Sampled | Rhi::TextureUsage::ColorAttachment;
		const auto linearDepth = world.device.CreateTexture(desc);
		RenderGraph graph;
		auto frame = world.Frame(graph);
		frame.Depth = graph.ImportTexture(*linearDepth, Rhi::ResourceState::ShaderRead);
		const auto resources = effects.Record(graph, frame);
		world.Run(graph, resources.Output);
		SWIM_CHECK(world.Bound(C::Depth).GetDesc().Aspect == Rhi::TextureAspect::Automatic);
		SWIM_CHECK(world.Bound(C::Depth).GetDesc().PixelFormat == Rhi::Format::R32Float);
	}
	SWIM_CHECK(ScreenSpaceEffects::OcclusionDesc(4, 2).PixelFormat == Rhi::Format::R32Float);
	SWIM_CHECK(ScreenSpaceEffects::OutputDesc(4, 2).PixelFormat == Rhi::Format::RGBA16Float);
}

SWIM_TEST("Render.ScreenSpaceEffects", "TheAoLinearDepthPassFeedsTheAoAndItsBlur")
{
	ScreenSpaceWorld world;
	auto desc = world.Desc();
	desc.LinearDepth = { &world.linearPipeline, &world.linearLayout, 0 };
	const ScreenSpaceEffects effects(desc);

	for (const bool linear : { true, false })
	{
		ScreenSpaceSettings settings;
		settings.AmbientOcclusion.LinearDepth = linear;
		RenderGraph graph;
		const auto frame = world.Frame(graph, settings);
		const auto resources = effects.Record(graph, frame);
		SWIM_CHECK_EQUAL(resources.ParamsRecord.AoHalf, linear ? 2u : 0u);
		world.Run(graph, resources.Output);
		SWIM_CHECK_EQUAL(world.Commands("Dispatch").size(), std::size_t(linear ? 4 : 3)); // The AO depth pass first.
	}
}

SWIM_TEST("Render.ScreenSpaceEffects", "RejectsMissingProgramsAndInvalidInputs")
{
	ScreenSpaceWorld world;
	SWIM_CHECK_THROWS(ScreenSpaceEffects(ScreenSpaceEffectsDesc{}), std::invalid_argument);
	auto partial = world.Desc();
	partial.Blur = {};
	SWIM_CHECK_THROWS(ScreenSpaceEffects(partial), std::invalid_argument);
	const ScreenSpaceEffects effects(world.Desc());
	const auto attempt = [&](const std::function<void(RenderGraph&, ScreenSpaceFrame&)>& edit)
	{
		RenderGraph graph;
		auto frame = world.Frame(graph);
		edit(graph, frame);
		effects.Record(graph, frame);
	};
	const auto texture = [](RenderGraph& graph, Rhi::Format format, Rhi::TextureUsage usage, std::uint32_t width = ScreenSpaceWorld::Width)
	{
		Rhi::TextureDesc desc;
		desc.Extent = { width, ScreenSpaceWorld::Height, 1 };
		desc.PixelFormat = format;
		desc.Usage = usage;
		return graph.CreateTexture(desc);
	};
	using U = Rhi::TextureUsage;
	SWIM_CHECK_THROWS(attempt(
						  [&](RenderGraph& g, ScreenSpaceFrame& f)
						  {
							  f.Color = texture(g, Rhi::Format::RGBA8Unorm, U::Sampled);
						  }),
		std::invalid_argument);
	SWIM_CHECK_THROWS(attempt(
						  [&](RenderGraph& g, ScreenSpaceFrame& f)
						  {
							  f.Color = texture(g, Rhi::Format::RGBA16Float, U::Storage);
						  }),
		std::invalid_argument);
	SWIM_CHECK_THROWS(attempt(
						  [&](RenderGraph& g, ScreenSpaceFrame& f)
						  {
							  f.Depth = texture(g, Rhi::Format::D32Float, U::Sampled, 32);
						  }),
		std::invalid_argument);
	SWIM_CHECK_THROWS(attempt(
						  [&](RenderGraph& g, ScreenSpaceFrame& f)
						  {
							  f.Depth = texture(g, Rhi::Format::RG16Float, U::Sampled);
						  }),
		std::invalid_argument);
	SWIM_CHECK_THROWS(attempt(
						  [&](RenderGraph& g, ScreenSpaceFrame& f)
						  {
							  f.Normal = texture(g, Rhi::Format::RGBA8Unorm, U::Sampled);
						  }),
		std::invalid_argument);
	SWIM_CHECK_THROWS(attempt(
						  [&](RenderGraph& g, ScreenSpaceFrame& f)
						  {
							  f.Indirect = texture(g, Rhi::Format::RGBA16Float, U::Sampled, 40);
						  }),
		std::invalid_argument);
	SWIM_CHECK_THROWS(attempt(
						  [](RenderGraph&, ScreenSpaceFrame& f)
						  {
							  f.Settings.AmbientOcclusion.StepCount = 9;
						  }),
		std::invalid_argument);
	SWIM_CHECK_THROWS(attempt(
						  [](RenderGraph&, ScreenSpaceFrame& f)
						  {
							  f.View.Projection[14] = 0.0f;
						  }),
		std::invalid_argument);
}

SWIM_TEST("Render.ScreenSpaceEffects", "RecordsReflectionsBetweenTheBlurAndTheComposite")
{
	using C = ScreenSpaceCompositeBindings;
	ScreenSpaceWorld world;
	const ScreenSpaceEffects effects(world.Desc());

	// AO and reflections: AO, blur, reflections, composite.
	{
		ScreenSpaceSettings settings;
		settings.Reflections.Enabled = true;
		RenderGraph graph;
		const auto frame = world.Frame(graph, settings);
		const auto resources = effects.Record(graph, frame);
		SWIM_REQUIRE(resources.Reflection && resources.ReflectionPass);
		SWIM_CHECK(graph.GetDesc(*resources.Reflection).PixelFormat == Rhi::Format::RGBA16Float);
		SWIM_CHECK_EQUAL(graph.GetDesc(*resources.Reflection).Extent.Height, ScreenSpaceWorld::Height);
		SWIM_CHECK(resources.ParamsRecord.SsrEnabled == 1u && resources.ParamsRecord.SsrMaxSteps == 64u);
		SWIM_CHECK(resources.ParamsRecord.SsrNearZ == -0.1f); // The fixture's near plane.
		world.Run(graph, resources.Output);
		const auto pipelines = world.Commands("BindComputePipeline");
		SWIM_REQUIRE_EQUAL(pipelines.size(), std::size_t(4));
		SWIM_CHECK(pipelines[0].Source == &world.aoPipeline && pipelines[1].Source == &world.blurPipeline &&
			pipelines[2].Source == &world.reflectionPipeline && pipelines[3].Source == &world.compositePipeline);
		SWIM_CHECK_EQUAL(world.Commands("Dispatch").size(), std::size_t(4));
		SWIM_CHECK(&world.Bound(C::Reflectance).GetTexture() == world.reflectance.get());
		SWIM_CHECK(&world.Bound(C::Specular).GetTexture() == world.specular.get());
		SWIM_CHECK(world.Bound(C::Reflection).GetTexture().GetDesc().Extent.Width == ScreenSpaceWorld::Width);
		SWIM_CHECK_EQUAL(world.device.LastDescriptorTable->ElementWrites, C::Count);
	}

	// Checkerboard: a half-width reflection texture (rounded up), every row, flagged for the composite.
	{
		ScreenSpaceSettings settings;
		settings.Reflections.Enabled = true;
		settings.Reflections.HalfResolution = true;
		settings.Reflections.HalfTapCache = true;
		RenderGraph graph;
		const auto frame = world.Frame(graph, settings);
		const auto resources = effects.Record(graph, frame);
		SWIM_REQUIRE(resources.Reflection && resources.ReflectionPass);
		SWIM_CHECK_EQUAL(resources.ParamsRecord.SsrHalf, 1u);
		SWIM_CHECK_EQUAL(graph.GetDesc(*resources.Reflection).Extent.Width, (ScreenSpaceWorld::Width + 1u) / 2u);
		SWIM_CHECK_EQUAL(graph.GetDesc(*resources.Reflection).Extent.Height, ScreenSpaceWorld::Height);
		world.Run(graph, resources.Output);
		SWIM_CHECK_EQUAL(world.Commands("Dispatch").size(), std::size_t(4));
	}

	// With the previous frame and motion vectors, reflections read them (SsrHistory = 1);
	// without, Color and a 1x1 velocity stand-in fill those slots.
	{
		ScreenSpaceSettings settings;
		settings.AmbientOcclusion.Enabled = false;
		settings.Reflections.Enabled = true;
		RenderGraph graph;
		auto frame = world.Frame(graph, settings);
		frame.History = graph.ImportTexture(*world.history, Rhi::ResourceState::ShaderRead);
		frame.Velocity = graph.ImportTexture(*world.velocity, Rhi::ResourceState::ShaderRead);
		const auto resources = effects.Record(graph, frame);
		SWIM_CHECK_EQUAL(resources.ParamsRecord.SsrHistory, 1u);
		world.Run(graph, resources.Output);
		RenderGraph plain;
		const auto without = effects.Record(plain, world.Frame(plain, settings));
		SWIM_CHECK_EQUAL(without.ParamsRecord.SsrHistory, 0u);
		world.Run(plain, without.Output);
		// A history of the wrong format is rejected.
		RenderGraph bad;
		auto badFrame = world.Frame(bad, settings);
		badFrame.History = bad.ImportTexture(*world.velocity, Rhi::ResourceState::ShaderRead);
		badFrame.Velocity = badFrame.History;
		SWIM_CHECK_THROWS(effects.Record(bad, badFrame), std::invalid_argument);
	}

	// Reflections alone: the reflection pass reads the AO stand-in, then the composite.
	{
		ScreenSpaceSettings settings;
		settings.AmbientOcclusion.Enabled = false;
		settings.Reflections.Enabled = true;
		RenderGraph graph;
		const auto resources = effects.Record(graph, world.Frame(graph, settings));
		SWIM_CHECK(!resources.Passthrough && !resources.AmbientOcclusionPass && resources.ReflectionPass);
		world.Run(graph, resources.Output);
		const auto pipelines = world.Commands("BindComputePipeline");
		SWIM_REQUIRE_EQUAL(pipelines.size(), std::size_t(2));
		SWIM_CHECK(pipelines[0].Source == &world.reflectionPipeline && pipelines[1].Source == &world.compositePipeline);
		// The AO, velocity and back-depth stand-ins, the probe cube's six faces, the object id and the planar atlas.
		SWIM_CHECK_EQUAL(world.Commands("CopyBufferToTexture").size(), std::size_t(3 + 6 + 1 + 1));
	}
}

SWIM_TEST("Render.ScreenSpaceEffects", "TheTemporalReflectionFilterRunsAfterTheComposite")
{
	using R = ScreenSpaceReflectionTemporalBindings;
	ScreenSpaceWorld world;
	const ScreenSpaceEffects effects(world.Desc());
	std::vector<std::unique_ptr<Rhi::Texture>> owned;
	const auto texture = [&](RenderGraph& graph, Rhi::Format format)
	{
		Rhi::TextureDesc desc;
		desc.Extent = { ScreenSpaceWorld::Width, ScreenSpaceWorld::Height, 1 };
		desc.PixelFormat = format;
		desc.Usage = Rhi::TextureUsage::Sampled | Rhi::TextureUsage::Storage;
		owned.push_back(world.device.CreateTexture(desc));
		return graph.ImportTexture(*owned.back(), Rhi::ResourceState::ShaderRead);
	};

	for (const bool previous : { false, true })
	{
		ScreenSpaceSettings settings;
		settings.Reflections.Enabled = true;
		RenderGraph graph;
		auto frame = world.Frame(graph, settings);
		frame.Velocity = texture(graph, Rhi::Format::RG16Float);
		ScreenSpaceFrame::ReflectionHistoryInputs history;
		history.Next = texture(graph, Rhi::Format::RGBA16Float);
		history.Blend = 0.25f;

		if (previous)
		{
			history.Previous = texture(graph, Rhi::Format::RGBA16Float);
		}

		frame.ReflectionTemporal = history;
		const auto resources = effects.Record(graph, frame);
		// Bit 0: the composite writes the term; bit 1: last frame's history is read.
		SWIM_CHECK_EQUAL(resources.ParamsRecord.ReflectionTemporal, previous ? 3u : 1u);
		SWIM_CHECK_EQUAL(resources.ParamsRecord.ReflectionTemporalBlend, 0.25f);
		SWIM_REQUIRE(resources.ReflectionTemporalPass.has_value());
		graph.Export(history.Next, Rhi::ResourceState::ShaderRead);
		world.Run(graph, resources.Output);
		const auto pipelines = world.Commands("BindComputePipeline");
		SWIM_REQUIRE(!pipelines.empty());
		SWIM_CHECK(pipelines.back().Source == &world.temporalPipeline);
		SWIM_CHECK_EQUAL(world.Bound(R::HistoryOut).GetTexture().GetDesc().Extent.Width, ScreenSpaceWorld::Width);
		SWIM_CHECK_EQUAL(world.Bound(R::Term).GetTexture().GetDesc().Extent.Width, ScreenSpaceWorld::Width);
		SWIM_CHECK_EQUAL(world.device.LastDescriptorTable->ElementWrites, R::Count);
	}

	// Without it: no pass, the flags stay clear and the composite's term is a 1x1 stand-in.
	{
		ScreenSpaceSettings settings;
		settings.Reflections.Enabled = true;
		RenderGraph graph;
		const auto resources = effects.Record(graph, world.Frame(graph, settings));
		SWIM_CHECK_EQUAL(resources.ParamsRecord.ReflectionTemporal, 0u);
		SWIM_CHECK(!resources.ReflectionTemporalPass.has_value());
		world.Run(graph, resources.Output);
		SWIM_CHECK_EQUAL(world.Bound(ScreenSpaceCompositeBindings::ReflectionTermOut).GetTexture().GetDesc().Extent.Width, 1u);
	}
}

SWIM_TEST("Render.ScreenSpaceEffects", "ReflectionsNeedTheirProgramAndInputs")
{
	ScreenSpaceWorld world;
	ScreenSpaceSettings settings;
	settings.Reflections.Enabled = true;

	auto noReflection = world.Desc();
	noReflection.Reflection = {};
	const ScreenSpaceEffects withoutProgram(noReflection); // Fine while reflections stay off.
	{
		RenderGraph graph;
		SWIM_CHECK_THROWS(withoutProgram.Record(graph, world.Frame(graph, settings)), std::invalid_argument);
	}
	auto half = world.Desc();
	half.Reflection.Layout = nullptr;
	SWIM_CHECK_THROWS(ScreenSpaceEffects(half), std::invalid_argument);

	const ScreenSpaceEffects effects(world.Desc());
	const auto attempt = [&](const std::function<void(RenderGraph&, ScreenSpaceFrame&)>& edit)
	{
		RenderGraph graph;
		auto frame = world.Frame(graph, settings);
		edit(graph, frame);
		effects.Record(graph, frame);
	};
	SWIM_CHECK_THROWS(attempt(
						  [](RenderGraph&, ScreenSpaceFrame& f)
						  {
							  f.Specular.reset();
						  }),
		std::invalid_argument);
	SWIM_CHECK_THROWS(attempt(
						  [](RenderGraph&, ScreenSpaceFrame& f)
						  {
							  f.Reflectance = f.Depth; // D32Float.
						  }),
		std::invalid_argument);
	SWIM_CHECK_THROWS(attempt(
						  [](RenderGraph&, ScreenSpaceFrame& f)
						  {
							  f.Settings.Reflections.MaxSteps = MaxReflectionSteps + 1;
						  }),
		std::invalid_argument);
	SWIM_CHECK_THROWS(attempt(
						  [](RenderGraph&, ScreenSpaceFrame& f)
						  {
							  f.Settings.Reflections.RoughnessFade = 0.9f; // Above MaxRoughness.
						  }),
		std::invalid_argument);
	// A reflection-free frame never needs the inputs.
	RenderGraph graph;
	auto frame = world.Frame(graph);
	frame.Reflectance.reset();
	frame.Specular.reset();
	SWIM_CHECK(!effects.Record(graph, frame).ReflectionPass);
}

SWIM_TEST("Render.ScreenSpaceEffects", "BackFaceDepthAndProbesReachTheirPasses")
{
	using C = ScreenSpaceCompositeBindings;
	using R = ScreenSpaceReflectionBindings;
	ScreenSpaceWorld world;
	const ScreenSpaceEffects effects(world.Desc());
	ScreenSpaceSettings settings;
	settings.AmbientOcclusion.Enabled = false;
	settings.Reflections.Enabled = true;
	settings.Reflections.Debug = ReflectionDebugView::Sources;

	// With the back-face depth the march uses surface thickness (SsrBackDepth = 1) and binds it
	// by its depth aspect.
	{
		RenderGraph graph;
		auto frame = world.Frame(graph, settings);
		frame.BackDepth = graph.ImportTexture(*world.backDepth, Rhi::ResourceState::ShaderRead);
		const auto resources = effects.Record(graph, frame);
		SWIM_CHECK_EQUAL(resources.ParamsRecord.SsrBackDepth, 1u);
		SWIM_CHECK_EQUAL(resources.ParamsRecord.ReflectionDebug, 1u);
		SWIM_CHECK_EQUAL(resources.ParamsRecord.ProbeCount, 0u);
		world.Run(graph, resources.Output);
		// A back depth of the wrong format is rejected.
		RenderGraph bad;
		auto badFrame = world.Frame(bad, settings);
		badFrame.BackDepth = bad.ImportTexture(*world.velocity, Rhi::ResourceState::ShaderRead);
		SWIM_CHECK_THROWS(effects.Record(bad, badFrame), std::invalid_argument);
	}

	// Probes: the composite binds the cube array (every layer and mip), the records and the
	// object ids, and runs even with every screen-space effect off.
	{
		ScreenSpaceSettings off;
		off.AmbientOcclusion.Enabled = false;
		RenderGraph graph;
		auto frame = world.Frame(graph, off);
		ScreenSpaceFrame::ProbeInputs probes;
		probes.Cubes = graph.ImportTexture(*world.probeCubes, Rhi::ResourceState::ShaderRead);
		const std::array<GpuReflectionProbeRecord, 2> records{};
		probes.Records = graph.CreateUpload(std::as_bytes(std::span(records)), "Probe records", Rhi::BufferUsage::Storage, 16);
		probes.ObjectId = graph.ImportTexture(*world.objectId, Rhi::ResourceState::ShaderRead);
		probes.Count = 2;
		probes.MipCount = 3;
		frame.Probes = probes;
		const auto resources = effects.Record(graph, frame);
		SWIM_CHECK(!resources.Passthrough && resources.CompositePass && !resources.ReflectionPass);
		SWIM_CHECK_EQUAL(resources.ParamsRecord.ProbeCount, 2u);
		SWIM_CHECK_EQUAL(resources.ParamsRecord.ProbeMipCount, 3u);
		world.Run(graph, resources.Output);
		const auto& cubes = world.Bound(C::ProbeCubes);
		SWIM_CHECK(cubes.GetDesc().Dimension == Rhi::TextureViewDimension::TextureCubeArray);
		SWIM_CHECK_EQUAL(cubes.GetDesc().ArrayLayerCount, 12u);
		SWIM_CHECK_EQUAL(cubes.GetDesc().MipLevelCount, 3u);
		SWIM_CHECK(&world.Bound(C::ObjectId).GetTexture() == world.objectId.get());
		// Probes replace the specular IBL, so the reflectance and specular inputs are the real ones.
		SWIM_CHECK(&world.Bound(C::Reflectance).GetTexture() == world.reflectance.get());
		SWIM_CHECK_EQUAL(world.device.LastDescriptorTable->ElementWrites, C::Count);
		// An object id of the wrong format is rejected.
		RenderGraph bad;
		auto badFrame = world.Frame(bad, off);
		auto badProbes = probes;
		badProbes.Cubes = bad.ImportTexture(*world.probeCubes, Rhi::ResourceState::ShaderRead);
		badProbes.Records = bad.CreateUpload(std::as_bytes(std::span(records)), "Probe records", Rhi::BufferUsage::Storage, 16);
		badProbes.ObjectId = bad.ImportTexture(*world.velocity, Rhi::ResourceState::ShaderRead);
		badFrame.Probes = badProbes;
		SWIM_CHECK_THROWS(effects.Record(bad, badFrame), std::invalid_argument);
	}
	(void)sizeof(R);
}

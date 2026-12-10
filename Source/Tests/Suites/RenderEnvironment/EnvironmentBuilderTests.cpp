#include "Engine/Systems/Renderer/Environment/EnvironmentBuilder.h"
#include "Engine/Systems/Renderer/Environment/CubeImage.h"
#include "Engine/Systems/Renderer/RenderGraph/RenderGraphExecutor.h"
#include "Tests/Fixtures/RhiFrameCapture.h"
#include "Tests/Framework/Test.h"

#include <algorithm>
#include <array>
#include <cstring>
#include <memory>

using namespace Swim;
using namespace Swim::Render;
namespace Env = Swim::Render::Environment;

namespace
{

	struct EnvironmentWorld
	{
		EnvironmentWorld()
		{
			device.CreateTextures = true;
			executor = std::make_unique<RenderGraphExecutor>(device);
			const auto schema =
				[](Testing::MockPipelineLayout& layout, std::initializer_list<std::pair<std::uint32_t, Rhi::DescriptorType>> bindings)
			{
				Rhi::DescriptorSchemaDesc space{ 0, {} };

				for (const auto& [binding, type] : bindings)
				{
					space.Bindings.push_back({ binding, type, 1, Rhi::ShaderStageMask::Compute });
				}

				layout.program.Interface.DescriptorSchemas = { space };
			};
			using T = Rhi::DescriptorType;
			schema(skyLayout, { { EnvironmentSkyBindings::Destination, T::StorageTexture } });
			schema(downsampleLayout,
				{ { EnvironmentDownsampleBindings::Source, T::SampledTexture },
					{ EnvironmentDownsampleBindings::Destination, T::StorageTexture } });
			schema(prefilterLayout,
				{ { EnvironmentPrefilterBindings::Source, T::SampledTexture }, { EnvironmentPrefilterBindings::Sampler, T::Sampler },
					{ EnvironmentPrefilterBindings::Destination, T::StorageTexture } });
			schema(irradianceLayout,
				{ { EnvironmentIrradianceBindings::Source, T::SampledTexture },
					{ EnvironmentIrradianceBindings::Output, T::StorageBuffer } });
			schema(lutLayout, { { EnvironmentBrdfLutBindings::Destination, T::StorageTexture } });
			schema(overlayLayout,
				{ { EnvironmentOverlayBindings::Overlay, T::SampledTexture }, { EnvironmentOverlayBindings::Destination, T::StorageTexture } });
			sampler = device.CreateSampler({});
		}

		EnvironmentBuilderDesc Desc()
		{
			EnvironmentBuilderDesc desc;
			desc.Sky = { &skyPipeline, &skyLayout, 0 };
			desc.Downsample = { &downsamplePipeline, &downsampleLayout, 0 };
			desc.Prefilter = { &prefilterPipeline, &prefilterLayout, 0 };
			desc.Irradiance = { &irradiancePipeline, &irradianceLayout, 0 };
			desc.BrdfLut = { &lutPipeline, &lutLayout, 0 };
			desc.Sampler = sampler.get();
			desc.DebugName = "Test environment";
			return desc;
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

		// Commands of a kind, grouped by the compute program bound when they were recorded (sky,
		// downsample, prefilter, irradiance, LUT, overlay), each group in recording order: the
		// graph may interleave independent stages.
		std::vector<Testing::MockCommand> ByProgram(const std::string& kind) const
		{
			const std::array<const void*, 6> programs{ &skyPipeline, &downsamplePipeline, &prefilterPipeline, &irradiancePipeline,
				&lutPipeline, &overlayPipeline };
			std::vector<std::pair<std::size_t, Testing::MockCommand>> ranked;
			std::size_t rank = programs.size();

			for (const auto& command : *device.Commands)
			{
				if (command.Kind == "BindComputePipeline")
				{
					rank = static_cast<std::size_t>(std::find(programs.begin(), programs.end(), command.Source) - programs.begin());
				}
				else if (command.Kind == kind)
				{
					ranked.emplace_back(rank, command);
				}
			}

			std::stable_sort(ranked.begin(), ranked.end(),
				[](const auto& a, const auto& b)
				{
					return a.first < b.first;
				});
			std::vector<Testing::MockCommand> result;

			for (auto& entry : ranked)
			{
				result.push_back(std::move(entry.second));
			}

			return result;
		}

		void Run(RenderGraph& graph)
		{
			device.Commands->clear();
			executor->Execute(graph.Compile());
			executor->Wait();
		}

		template <typename T> static T Read(const Testing::MockCommand& command)
		{
			T value{};
			SWIM_REQUIRE_EQUAL(command.Data.size(), sizeof(T));
			std::memcpy(&value, command.Data.data(), sizeof(T));
			return value;
		}

		Testing::MockDevice device;
		Testing::MockPipelineLayout skyLayout, downsampleLayout, prefilterLayout, irradianceLayout, lutLayout, overlayLayout;
		Testing::MockComputePipeline skyPipeline, downsamplePipeline, prefilterPipeline, irradiancePipeline, lutPipeline, overlayPipeline;
		std::unique_ptr<Rhi::Sampler> sampler;
		std::unique_ptr<RenderGraphExecutor> executor;
	};

} // namespace

SWIM_TEST("Render.EnvironmentBuilder", "RecordsSkyMipsPrefilterAndIrradiancePasses")
{
	EnvironmentWorld world;
	const EnvironmentBuilder builder(world.Desc());
	EnvironmentMapDesc map;
	map.SourceSize = 32;
	map.PrefilteredSize = 16;
	map.PrefilteredMipCount = 4;
	map.PrefilterSampleCount = 48;
	map.IrradianceFaceSize = 8;
	Env::ProceduralSky sky;
	sky.Intensity = 1.5f;

	RenderGraph graph;
	const auto environment = builder.Record(graph, sky, map);
	SWIM_CHECK_EQUAL(environment.SourceSize, 32u);
	SWIM_CHECK_EQUAL(environment.SourceMipCount, 4u); // 32, 16, 8, 4.
	SWIM_CHECK_EQUAL(environment.PrefilteredMipCount, 4u);
	// Sky + 3 mips + 4 prefilter mips + irradiance.
	SWIM_CHECK_EQUAL(environment.Passes.size(), std::size_t(9));
	const auto source = graph.GetDesc(environment.Source);
	SWIM_CHECK(source.Dimension == Rhi::TextureDimension::TextureCube);
	SWIM_CHECK(source.ArrayLayers == 6 && source.MipLevels == 4 && source.PixelFormat == Rhi::Format::RGBA16Float);
	const auto prefiltered = graph.GetDesc(environment.Prefiltered);
	SWIM_CHECK(prefiltered.Dimension == Rhi::TextureDimension::TextureCube);
	SWIM_CHECK(prefiltered.Extent.Width == 16 && prefiltered.MipLevels == 4 && prefiltered.ArrayLayers == 6);
	SWIM_CHECK_EQUAL(graph.GetDesc(environment.Irradiance).Size, EnvironmentIrradianceBindings::OutputBytes);
	graph.Export(environment.Prefiltered, Rhi::ResourceState::ShaderRead);
	graph.Export(environment.Irradiance, Rhi::ResourceState::ShaderRead);
	world.Run(graph);

	// Dispatches: 6 sky faces (32 / 8 = 4 groups), then one per source mip and one per
	// prefiltered mip (z = the six faces), then one irradiance group.
	const auto dispatches = world.ByProgram("Dispatch");
	SWIM_REQUIRE_EQUAL(dispatches.size(), std::size_t(6 + 3 + 4 + 1));
	SWIM_CHECK(dispatches[0].SourceOffset == 4 && dispatches[0].DestinationOffset == 4 && dispatches[0].Size == 1);
	SWIM_CHECK(dispatches[6].SourceOffset == 2 && dispatches[6].DestinationOffset == 2 && dispatches[6].Size == 6); // Mip 1: 16 texels.
	SWIM_CHECK(dispatches[8].SourceOffset == 1 && dispatches[8].DestinationOffset == 1); // Mip 3: 4 texels.
	SWIM_CHECK(dispatches[9].SourceOffset == 2 && dispatches[9].Size == 6);			   // Prefilter mip 0: 16 texels.
	SWIM_CHECK(dispatches[12].SourceOffset == 1);									   // Prefilter mip 3: 2 texels.
	SWIM_CHECK(dispatches.back().SourceOffset == 1 && dispatches.back().DestinationOffset == 1 && dispatches.back().Size == 1);

	// Push constants: the sky per face, then sizes, then the prefilter's roughness ladder.
	const auto constants = world.ByProgram("PushConstants");
	SWIM_REQUIRE_EQUAL(constants.size(), dispatches.size());

	for (std::uint32_t face = 0; face < 6; ++face)
	{
		const auto skyConstants = EnvironmentWorld::Read<Env::ProceduralSkyConstants>(constants[face]);
		SWIM_CHECK_EQUAL(skyConstants.Face, face);
		SWIM_CHECK_EQUAL(skyConstants.Size, 32u);
		SWIM_CHECK_EQUAL(skyConstants.Zenith[3], 1.5f);
	}

	SWIM_CHECK((EnvironmentWorld::Read<std::array<std::uint32_t, 4>>(constants[6])[0]) == 16u);
	SWIM_CHECK((EnvironmentWorld::Read<std::array<std::uint32_t, 4>>(constants[8])[0]) == 4u);

	for (std::uint32_t mip = 0; mip < 4; ++mip)
	{
		const auto prefilter = EnvironmentWorld::Read<EnvironmentPrefilterConstants>(constants[9 + mip]);
		SWIM_CHECK_EQUAL(prefilter.Face, 0u); // The first face; z adds the rest.
		SWIM_CHECK_EQUAL(prefilter.Size, 16u >> mip);
		SWIM_CHECK_EQUAL(prefilter.Roughness, Env::PrefilterMipRoughness(mip, 4));
		SWIM_CHECK_EQUAL(prefilter.SampleCount, 48u);
		SWIM_CHECK_EQUAL(prefilter.SourceSize, 32u);
		SWIM_CHECK_EQUAL(prefilter.SourceMipCount, 4u);
	}

	SWIM_CHECK((EnvironmentWorld::Read<std::array<std::uint32_t, 4>>(constants.back())[0]) == 8u);

	// The irradiance projection's table: a 6-layer array view of the 8x8 mip.
	const auto* table = world.device.LastDescriptorTableByLayout[&world.irradianceLayout];
	SWIM_REQUIRE(table != nullptr);
	const auto* view = static_cast<const Rhi::TextureView*>(table->Element(EnvironmentIrradianceBindings::Source, 0));
	SWIM_REQUIRE(view != nullptr);
	SWIM_CHECK(view->GetDesc().Dimension == Rhi::TextureViewDimension::Texture2DArray);
	SWIM_CHECK_EQUAL(view->GetDesc().BaseMipLevel, 2u);
	SWIM_CHECK_EQUAL(view->GetDesc().ArrayLayerCount, 6u);
	SWIM_CHECK(table->Element(EnvironmentIrradianceBindings::Output, 0) != nullptr);
}

SWIM_TEST("Render.EnvironmentBuilder", "OverlaysFoldIntoTheSkyFacesBeforeTheMips")
{
	EnvironmentWorld world;
	EnvironmentMapDesc map;
	map.SourceSize = 32;
	map.PrefilteredSize = 16;
	map.PrefilteredMipCount = 4;
	map.PrefilterSampleCount = 48;
	map.IrradianceFaceSize = 8;
	const auto overlayDesc = EnvironmentBuilder::OverlayDesc(32);
	SWIM_CHECK(overlayDesc.Extent.Width == 32 && overlayDesc.Extent.Height == 32 * 6);
	SWIM_CHECK(overlayDesc.PixelFormat == Rhi::Format::RGBA16Float);
	const auto overlayTexture = world.device.CreateTexture(overlayDesc);
	SWIM_REQUIRE(overlayTexture != nullptr);

	// Without the overlay program, overlays are a contract violation.
	{
		const EnvironmentBuilder plain(world.Desc());
		RenderGraph graph;
		const std::array overlays{ graph.ImportTexture(*overlayTexture, Rhi::ResourceState::ShaderRead) };
		SWIM_CHECK_THROWS(plain.Record(graph, {}, map, {}, overlays), std::invalid_argument);
	}

	auto desc = world.Desc();
	desc.Overlay = { &world.overlayPipeline, &world.overlayLayout, 0 };
	const EnvironmentBuilder builder(desc);
	{
		// The atlas must match the source size.
		auto wrongDesc = EnvironmentBuilder::OverlayDesc(16);
		const auto wrong = world.device.CreateTexture(wrongDesc);
		RenderGraph graph;
		const std::array overlays{ graph.ImportTexture(*wrong, Rhi::ResourceState::ShaderRead) };
		SWIM_CHECK_THROWS(builder.Record(graph, {}, map, {}, overlays), std::invalid_argument);
	}

	RenderGraph graph;
	const std::array overlays{ graph.ImportTexture(*overlayTexture, Rhi::ResourceState::ShaderRead) };
	const auto environment = builder.Record(graph, {}, map, {}, overlays);
	// Sky + overlay + 3 mips + 4 prefilter mips + irradiance.
	SWIM_CHECK_EQUAL(environment.Passes.size(), std::size_t(10));
	graph.Export(environment.Prefiltered, Rhi::ResourceState::ShaderRead);
	graph.Export(environment.Irradiance, Rhi::ResourceState::ShaderRead);
	world.Run(graph);

	// Six overlay dispatches (one per face of mip 0) between the sky and the mips.
	const auto dispatches = world.Commands("Dispatch");
	SWIM_REQUIRE_EQUAL(dispatches.size(), std::size_t(6 + 6 + 3 + 4 + 1));
	SWIM_CHECK(dispatches[6].SourceOffset == 4 && dispatches[6].DestinationOffset == 4);
	SWIM_CHECK(dispatches[12].SourceOffset == 2 && dispatches[12].Size == 6); // Mip 1.
	const auto constants = world.Commands("PushConstants");
	SWIM_REQUIRE_EQUAL(constants.size(), dispatches.size());

	for (std::uint32_t face = 0; face < 6; ++face)
	{
		const auto overlay = EnvironmentWorld::Read<std::array<std::uint32_t, 4>>(constants[6 + face]);
		SWIM_CHECK_EQUAL(overlay[0], 32u);
		SWIM_CHECK_EQUAL(overlay[1], face);
	}

	SWIM_CHECK((EnvironmentWorld::Read<std::array<std::uint32_t, 4>>(constants[12])[0]) == 16u);

	// Reflections only: a second, clear sky cube (sky + its mips) feeds the irradiance.
	RenderGraph reflectionsOnly;
	const std::array reflectionOverlays{ reflectionsOnly.ImportTexture(*overlayTexture, Rhi::ResourceState::ShaderRead) };
	const auto split = builder.Record(reflectionsOnly, {}, map, {}, reflectionOverlays, false);
	SWIM_CHECK_EQUAL(split.Passes.size(), std::size_t(10 + 4));
	reflectionsOnly.Export(split.Prefiltered, Rhi::ResourceState::ShaderRead);
	reflectionsOnly.Export(split.Irradiance, Rhi::ResourceState::ShaderRead);
	world.Run(reflectionsOnly);
	// The clear cube's last mip is below the irradiance mip, and the graph may cull it.
	const auto splitDispatches = world.Commands("Dispatch").size();
	SWIM_CHECK(splitDispatches >= std::size_t(6 + 6 + 3 + 6 + 2 + 4 + 1));
	SWIM_CHECK(splitDispatches <= std::size_t(6 + 6 + 3 + 6 + 3 + 4 + 1));
}

SWIM_TEST("Render.EnvironmentBuilder", "PrefilterReadsTheWholeCubeAndWritesEveryFaceOfAMipPerDispatch")
{
	EnvironmentWorld world;
	const EnvironmentBuilder builder(world.Desc());
	EnvironmentMapDesc map;
	map.SourceSize = 16;
	map.PrefilteredSize = 8;
	map.PrefilteredMipCount = 2;
	map.IrradianceFaceSize = 4;

	// An external source cube (for example an uploaded HDR environment) with its own mips.
	RenderGraph graph;
	auto sourceDesc = EnvironmentBuilder::SourceCubeDesc(16);
	sourceDesc.DebugName = "Uploaded environment";
	const auto source = graph.CreateTexture(sourceDesc);
	graph.AddPass(
		"Upload", Rhi::QueueType::Compute,
		[&](RenderGraphBuilder& b)
		{
			b.Write(source, Rhi::ResourceState::ShaderWrite, { 0, 1, 0, 6 });
		},
		[](RenderCommandContext&)
		{
		});
	const auto mipPasses = builder.RecordMips(graph, source);
	SWIM_CHECK_EQUAL(mipPasses.size(), std::size_t(2));
	// Persistent targets can be supplied.
	auto targetDesc = EnvironmentBuilder::PrefilteredCubeDesc(map);
	targetDesc.DebugName = "Persistent prefiltered";
	const auto target = graph.CreateTexture(targetDesc);
	const auto environment = builder.RecordFromSource(graph, source, map, { target, std::nullopt });
	SWIM_CHECK(environment.Prefiltered == target);
	SWIM_CHECK_EQUAL(environment.Passes.size(), std::size_t(3));
	graph.Export(environment.Prefiltered, Rhi::ResourceState::ShaderRead);
	graph.Export(environment.Irradiance, Rhi::ResourceState::ShaderRead);

	world.Run(graph);
	SWIM_CHECK_EQUAL(world.Commands("Dispatch").size(), std::size_t(2 + 2 + 1));

	// Only the prefiltered cube is consumed: the irradiance pass is culled and the last
	// table is the prefilter's (mip 1, all six faces).
	RenderGraph single;
	const auto singleSource = single.CreateTexture(sourceDesc);
	single.AddPass(
		"Upload", Rhi::QueueType::Compute,
		[&](RenderGraphBuilder& b)
		{
			b.Write(singleSource, Rhi::ResourceState::ShaderWrite);
		},
		[](RenderCommandContext&)
		{
		});
	const auto only = builder.RecordFromSource(single, singleSource, map);
	single.Export(only.Prefiltered, Rhi::ResourceState::ShaderRead);
	world.Run(single);
	SWIM_CHECK_EQUAL(world.Commands("Dispatch").size(), std::size_t(2));
	const auto* table = world.device.LastDescriptorTable;
	SWIM_REQUIRE(table != nullptr);
	const auto* sourceView = static_cast<const Rhi::TextureView*>(table->Element(EnvironmentPrefilterBindings::Source, 0));
	const auto* destinationView = static_cast<const Rhi::TextureView*>(table->Element(EnvironmentPrefilterBindings::Destination, 0));
	SWIM_REQUIRE(sourceView != nullptr && destinationView != nullptr);
	SWIM_CHECK(sourceView->GetDesc().Dimension == Rhi::TextureViewDimension::TextureCube);
	SWIM_CHECK_EQUAL(sourceView->GetDesc().MipLevelCount, 3u);
	SWIM_CHECK_EQUAL(sourceView->GetDesc().ArrayLayerCount, 6u);
	SWIM_CHECK(destinationView->GetDesc().Dimension == Rhi::TextureViewDimension::Texture2DArray);
	SWIM_CHECK_EQUAL(destinationView->GetDesc().BaseMipLevel, 1u);
	SWIM_CHECK_EQUAL(destinationView->GetDesc().BaseArrayLayer, 0u);
	SWIM_CHECK_EQUAL(destinationView->GetDesc().ArrayLayerCount, 6u);
	SWIM_CHECK(table->Element(EnvironmentPrefilterBindings::Sampler, 0) == world.sampler.get());
}

SWIM_TEST("Render.EnvironmentBuilder", "BrdfLutAndContractViolations")
{
	EnvironmentWorld world;
	SWIM_CHECK_THROWS(EnvironmentBuilder(EnvironmentBuilderDesc{}), std::invalid_argument);
	auto missingSampler = world.Desc();
	missingSampler.Sampler = nullptr;
	SWIM_CHECK_THROWS(EnvironmentBuilder(missingSampler), std::invalid_argument);
	auto missingProgram = world.Desc();
	missingProgram.Irradiance.Layout = nullptr;
	SWIM_CHECK_THROWS(EnvironmentBuilder(missingProgram), std::invalid_argument);
	const EnvironmentBuilder builder(world.Desc());

	RenderGraph graph;
	const auto lut = builder.RecordBrdfLut(graph, 32, 128);
	const auto lutDesc = graph.GetDesc(lut);
	SWIM_CHECK(lutDesc.Extent.Width == 32 && lutDesc.Extent.Height == 32 && lutDesc.PixelFormat == Rhi::Format::RGBA16Float);
	graph.Export(lut, Rhi::ResourceState::ShaderRead);
	world.Run(graph);
	const auto dispatches = world.Commands("Dispatch");
	SWIM_REQUIRE_EQUAL(dispatches.size(), std::size_t(1));
	SWIM_CHECK(dispatches[0].SourceOffset == 4 && dispatches[0].DestinationOffset == 4);
	const auto constants = EnvironmentWorld::Read<std::array<std::uint32_t, 4>>(world.Commands("PushConstants")[0]);
	SWIM_CHECK(constants[0] == 32 && constants[1] == 128);

	// Map contract.
	EnvironmentMapDesc map;
	EnvironmentBuilder::Validate(map);
	const auto rejects = [&](auto mutate)
	{
		auto bad = map;
		mutate(bad);
		RenderGraph badGraph;
		SWIM_CHECK_THROWS(builder.Record(badGraph, {}, bad), std::invalid_argument);
	};
	rejects(
		[](EnvironmentMapDesc& m)
		{
			m.SourceSize = 96;
		});
	rejects(
		[](EnvironmentMapDesc& m)
		{
			m.SourceSize = 8;
		});
	rejects(
		[](EnvironmentMapDesc& m)
		{
			m.PrefilteredSize = 48;
		});
	rejects(
		[](EnvironmentMapDesc& m)
		{
			m.PrefilteredMipCount = 1;
		});
	rejects(
		[](EnvironmentMapDesc& m)
		{
			m.PrefilteredMipCount = 8;
		}); // 64 has 7 mips.
	rejects(
		[](EnvironmentMapDesc& m)
		{
			m.PrefilterSampleCount = 0;
		});
	rejects(
		[](EnvironmentMapDesc& m)
		{
			m.IrradianceFaceSize = 256;
		});
	rejects(
		[](EnvironmentMapDesc& m)
		{
			m.IrradianceFaceSize = 2;
		});

	// Source and target contracts.
	RenderGraph bad;
	Rhi::TextureDesc flat = EnvironmentBuilder::BrdfLutDesc(128);
	SWIM_CHECK_THROWS(builder.RecordFromSource(bad, bad.CreateTexture(flat), map), std::invalid_argument);
	auto wrongMips = EnvironmentBuilder::SourceCubeDesc(128);
	wrongMips.MipLevels = 2;
	SWIM_CHECK_THROWS(builder.RecordFromSource(bad, bad.CreateTexture(wrongMips), map), std::invalid_argument);
	auto wrongFormat = EnvironmentBuilder::SourceCubeDesc(128);
	wrongFormat.PixelFormat = Rhi::Format::RGBA32Float;
	SWIM_CHECK_THROWS(builder.RecordFromSource(bad, bad.CreateTexture(wrongFormat), map), std::invalid_argument);
	SWIM_CHECK_THROWS(builder.RecordMips(bad, bad.CreateTexture(wrongFormat)), std::invalid_argument);
	auto sampledOnly = EnvironmentBuilder::SourceCubeDesc(64);
	sampledOnly.Usage = Rhi::TextureUsage::Sampled;
	SWIM_CHECK_THROWS(builder.RecordMips(bad, bad.CreateTexture(sampledOnly)), std::invalid_argument);
	const auto goodSource = bad.CreateTexture(EnvironmentBuilder::SourceCubeDesc(128));
	auto wrongTarget = EnvironmentBuilder::PrefilteredCubeDesc(map);
	wrongTarget.MipLevels = 3;
	SWIM_CHECK_THROWS(
		builder.RecordFromSource(bad, goodSource, map, { bad.CreateTexture(wrongTarget), std::nullopt }), std::invalid_argument);
	const auto tinyBuffer = bad.CreateBuffer({ 64, Rhi::BufferUsage::Storage, Rhi::MemoryPreference::DeviceLocal, "Tiny" });
	SWIM_CHECK_THROWS(builder.RecordFromSource(bad, goodSource, map, { std::nullopt, tinyBuffer }), std::invalid_argument);
	SWIM_CHECK_THROWS(builder.RecordBrdfLut(bad, 2, 16), std::invalid_argument);
	SWIM_CHECK_THROWS(builder.RecordBrdfLut(bad, 32, 0), std::invalid_argument);
	SWIM_CHECK_THROWS(builder.RecordBrdfLut(bad, 32, 16, bad.CreateTexture(EnvironmentBuilder::BrdfLutDesc(16))), std::invalid_argument);
}

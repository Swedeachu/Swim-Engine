#include "Engine/Systems/Renderer/Features/IndirectCuller.h"
#include "Engine/Systems/Renderer/Features/VolumetricClouds.h"
#include "Engine/Systems/Renderer/Runtime/RenderFeature.h"
#include "Engine/Systems/Renderer/Runtime/RenderSettings.h"
#include "Engine/Systems/Renderer/Runtime/ShaderLibrary.h"
#include "Engine/Systems/Renderer/RenderGraph/RenderCommandContext.h"
#include "Tests/Fixtures/GpuSceneFixture.h"
#include "Tests/Framework/Test.h"

#include <array>
#include <chrono>
#include <fstream>
#include <cstring>
#include <map>
#include <stdexcept>
#include <string>
#include <tuple>
#include <vector>

namespace
{

	namespace R = Swim::Render;
	namespace S = Swim::Rhi;

	// A compute program as ShaderLibrary would load it: named, reflected bindings on the
	// mock device (Color: sampled, Depth: sampled, Output: an RGBA16F storage image).
	struct FeatureWorld
	{
		FeatureWorld()
		{
			fixture.device.CreateTextures = true;
			auto layout = std::make_unique<Swim::Testing::MockPipelineLayout>();
			S::DescriptorSchemaDesc space{ 0, {} };
			space.Bindings.push_back({ 0, S::DescriptorType::SampledTexture, 1, S::ShaderStageMask::Compute });
			space.Bindings.push_back({ 1, S::DescriptorType::SampledTexture, 1, S::ShaderStageMask::Compute });
			S::DescriptorBindingDesc output{ 2, S::DescriptorType::StorageTexture, 1, S::ShaderStageMask::Compute };
			output.StorageTextureFormat = S::Format::RGBA16Float;
			space.Bindings.push_back(output);
			layout->program.Interface.DescriptorSchemas = { space };
			layout->program.Interface.PushConstants = { { 0, 16, S::ShaderStageMask::Compute } };
			program.Layout = std::move(layout);
			program.Pipeline = std::make_unique<Swim::Testing::MockComputePipeline>();
			program.Bindings = { { "Color", 0, 0, S::DescriptorType::SampledTexture, S::Format::Undefined },
				{ "Depth", 0, 1, S::DescriptorType::SampledTexture, S::Format::Undefined },
				{ "Output", 0, 2, S::DescriptorType::StorageTexture, S::Format::RGBA16Float } };
			program.ThreadGroupSize = { 8, 8, 1 };
			view.Width = 100;
			view.Height = 50;
		}

		Engine::RenderFeatureContext Context(R::RenderGraph& graph, R::GraphTexture color, R::GraphTexture depth)
		{
			Engine::RenderFeatureContext::Services services;
			services.LoadCompute = [this](std::string_view name) -> const Engine::RuntimeComputeProgram&
			{
				loaded.push_back(std::string(name));
				return program;
			};
			services.GetSampler = [](std::string_view) -> S::Sampler&
			{
				throw std::logic_error("no samplers in this test");
			};
			return Engine::RenderFeatureContext(
				graph, Engine::RenderFeatureStage::BeforePostProcess, view, settings, color, depth, services);
		}

		R::GraphTexture Texture(R::RenderGraph& graph, S::Format format, S::TextureUsage usage)
		{
			S::TextureDesc desc;
			desc.Extent = { view.Width, view.Height, 1 };
			desc.PixelFormat = format;
			desc.Usage = usage;
			return graph.CreateTexture(desc);
		}

		Swim::Testing::GpuSceneFixture fixture;
		Engine::RuntimeComputeProgram program;
		Engine::RenderFeatureView view;
		Engine::RenderSettings settings;
		std::vector<std::string> loaded;
	};

} // namespace

SWIM_TEST("Engine.RenderFeature", "ComputePassesBindByReflectedNameAndCoverTheGrid")
{
	FeatureWorld world;
	R::RenderGraph graph;
	const auto color = world.Texture(graph, S::Format::RGBA16Float, S::TextureUsage::Sampled | S::TextureUsage::ColorAttachment);
	const auto depth = world.Texture(graph, S::Format::D32Float, S::TextureUsage::Sampled | S::TextureUsage::DepthStencilAttachment);
	// Something earlier in the frame renders the scene (the graph rejects reads before writes).
	graph.AddPass(
		"Scene", S::QueueType::Graphics,
		[&](R::RenderGraphBuilder& b)
		{
			b.Write(color, S::ResourceState::ColorAttachment);
			b.Write(depth, S::ResourceState::DepthStencilWrite);
		},
		[](R::RenderCommandContext&)
		{
		});
	auto context = world.Context(graph, color, depth);

	// Missing, unknown and mismatched bindings are rejected before anything is recorded.
	const auto output = context.CreateColorTarget("Test output");
	SWIM_CHECK_THROWS(
		context.Compute("Feature").Texture("Color", color).Storage("Output", output).Dispatch(100, 50), std::invalid_argument);
	SWIM_CHECK_THROWS(context.Compute("Feature")
						  .Texture("Color", color)
						  .Texture("Depth", depth)
						  .Storage("Output", output)
						  .Texture("Missing", color)
						  .Dispatch(100, 50),
		std::invalid_argument);
	SWIM_CHECK_THROWS(
		context.Compute("Feature").Storage("Color", output).Texture("Depth", depth).Storage("Output", output).Dispatch(100, 50),
		std::invalid_argument);
	const auto wrongFormat = context.CreateTexture(S::Format::RGBA8Unorm, 0, 0, "RGBA8");
	SWIM_CHECK_THROWS(
		context.Compute("Feature").Texture("Color", color).Texture("Depth", depth).Storage("Output", wrongFormat).Dispatch(100, 50),
		std::invalid_argument);

	// A complete pass: 100 x 50 threads in 8 x 8 groups, the push constants as given.
	const std::array<std::uint32_t, 4> constants{ 7, 8, 9, 10 };
	context.Compute("Feature")
		.Texture("Color", color)
		.Texture("Depth", depth)
		.Storage("Output", output)
		.Constants(constants)
		.Dispatch(100, 50);
	context.SetColor(output);
	SWIM_CHECK(context.Color() == output);
	SWIM_CHECK_THROWS(context.SetColor(wrongFormat), std::invalid_argument);
	graph.Export(output, S::ResourceState::ShaderRead);
	world.fixture.device.Commands->clear();
	world.fixture.executor->Execute(graph.Compile());
	world.fixture.executor->Wait();

	std::vector<Swim::Testing::MockCommand> dispatches;
	std::vector<Swim::Testing::MockCommand> pushes;

	for (const auto& command : *world.fixture.device.Commands)
	{
		if (command.Kind == "Dispatch")
		{
			dispatches.push_back(command);
		}

		if (command.Kind == "PushConstants")
		{
			pushes.push_back(command);
		}
	}

	SWIM_REQUIRE_EQUAL(dispatches.size(), std::size_t(1));
	SWIM_CHECK_EQUAL(dispatches[0].SourceOffset, 13u); // ceil(100 / 8).
	SWIM_REQUIRE_EQUAL(pushes.size(), std::size_t(1));
	std::array<std::uint32_t, 4> pushed{};
	std::memcpy(pushed.data(), pushes[0].Data.data(), sizeof(pushed));
	SWIM_CHECK(pushed == constants);
	SWIM_CHECK_EQUAL(world.loaded.size(), std::size_t(5));
}

namespace
{

	// IndirectCullReset and IndirectCullEarly as reflected (storage buffers, 48 bytes of
	// constants), on the mock device: copies move bytes, so buffer contents can be read back.
	struct CullWorld
	{
		CullWorld()
		{
			using T = S::DescriptorType;
			Add("IndirectCullReset", { { "Counts", T::StorageBuffer } });
			Add("IndirectCullEarly", { { "Bounds", T::ReadOnlyStorageBuffer }, { "Commands", T::ReadOnlyStorageBuffer },
										 { "Views", T::ReadOnlyStorageBuffer }, { "History", T::ReadOnlyStorageBuffer },
										 { "Counts", T::StorageBuffer }, { "Arguments", T::StorageBuffer } });
			Add("IndirectCullBatchReset", { { "Groups", T::ReadOnlyStorageBuffer }, { "Counts", T::StorageBuffer } });
			Add("IndirectCullBatchEarly", { { "Bounds", T::ReadOnlyStorageBuffer }, { "Commands", T::ReadOnlyStorageBuffer },
											  { "Views", T::ReadOnlyStorageBuffer }, { "Groups", T::ReadOnlyStorageBuffer },
											  { "History", T::ReadOnlyStorageBuffer }, { "Counts", T::StorageBuffer },
											  { "Arguments", T::StorageBuffer }, { "Clusters", T::StorageBuffer },
											  { "Indexed", T::StorageBuffer } });
			view.Width = 100;
			view.Height = 50;
			view.Position = { 1.0f, 2.0f, 3.0f };
			shadows = { { 0, {}, true }, { 1, {}, true } };
		}

		void Add(const std::string& name, const std::vector<std::pair<std::string, S::DescriptorType>>& slots)
		{
			auto& program = programs[name];
			auto layout = std::make_unique<Swim::Testing::MockPipelineLayout>();
			S::DescriptorSchemaDesc space{ 0, {} };
			std::uint32_t binding = 0;

			for (const auto& [slot, type] : slots)
			{
				space.Bindings.push_back({ binding, type, 1, S::ShaderStageMask::Compute });
				program.Bindings.push_back({ slot, 0, binding, type, S::Format::Undefined });
				++binding;
			}

			layout->program.Interface.DescriptorSchemas = { space };
			layout->program.Interface.PushConstants = { { 0, 48, S::ShaderStageMask::Compute } };
			program.Layout = std::move(layout);
			program.Pipeline = std::make_unique<Swim::Testing::MockComputePipeline>();
			program.ThreadGroupSize = { 64, 1, 1 };
		}

		Engine::RenderFeatureContext Context(R::RenderGraph& graph)
		{
			Engine::RenderFeatureContext::Services services;
			services.LoadCompute = [this](std::string_view name) -> const Engine::RuntimeComputeProgram&
			{
				return programs.at(std::string(name));
			};
			services.GetSampler = [](std::string_view) -> S::Sampler&
			{
				throw std::logic_error("no samplers in this test");
			};
			services.Device = &fixture.device;
			services.ShadowViews = shadows;
			return Engine::RenderFeatureContext(graph, Engine::RenderFeatureStage::BeforePostProcess, view, settings, {}, {}, services);
		}

		// One frame: the store's upload and the culler's early phase, its lists kept.
		void Frame(Engine::IndirectCullStore& store, Engine::IndirectCuller& culler)
		{
			R::RenderGraph graph;
			auto context = Context(graph);
			culler.Early(context, store.Import(context, true, true));
			const auto late = culler.LateList();
			graph.Export(late.Arguments, S::ResourceState::ShaderRead);
			graph.Export(late.Counts, S::ResourceState::ShaderRead);
			fixture.device.Commands->clear();
			fixture.executor->Execute(graph.Compile(cache));
			fixture.executor->Wait();
		}

		// One frame of a batch: the store's upload and one early phase for every group.
		void BatchFrame(Engine::IndirectCullStore& store, Engine::IndirectCullBatch& batch, std::span<const Engine::IndirectCullGroup> groups)
		{
			R::RenderGraph graph;
			auto context = Context(graph);
			batch.Early(context, store.Import(context), groups);
			Engine::RenderGeometryResources resources;
			batch.Declare(resources);
			SWIM_REQUIRE(resources.IndirectBuffers.size() >= std::size_t(2));

			for (const auto buffer : resources.IndirectBuffers)
			{
				graph.Export(buffer, S::ResourceState::ShaderRead);
			}

			for (const auto buffer : resources.Buffers)
			{
				graph.Export(buffer, S::ResourceState::ShaderRead);
			}
			fixture.device.Commands->clear();
			fixture.executor->Execute(graph.Compile(cache));
			fixture.executor->Wait();
		}

		std::vector<Swim::Testing::MockCommand> Commands(std::string_view kind) const
		{
			std::vector<Swim::Testing::MockCommand> found;

			for (const auto& command : *fixture.device.Commands)
			{
				if (command.Kind == kind)
				{
					found.push_back(command);
				}
			}

			return found;
		}

		// The buffer the store's copies wrote whose name ends in suffix.
		const Swim::Testing::MockMappedBuffer* CopiedInto(std::string_view suffix) const
		{
			for (const auto& copy : Commands("CopyBuffer"))
			{
				const auto* buffer = static_cast<const Swim::Testing::MockMappedBuffer*>(copy.Destination);
				const std::string_view name = buffer->GetDesc().DebugName;

				if (name.size() >= suffix.size() && name.substr(name.size() - suffix.size()) == suffix)
				{
					return buffer;
				}
			}

			return nullptr;
		}

		Swim::Testing::GpuSceneFixture fixture;
		std::map<std::string, Engine::RuntimeComputeProgram> programs;
		Engine::RenderFeatureView view;
		Engine::RenderSettings settings;
		std::vector<Engine::RenderFeatureShadowView> shadows;
		R::RenderGraphCompileCache cache;
	};

	Engine::IndirectCullItem Box(std::uint32_t i)
	{
		Engine::IndirectCullItem item;
		item.Min = { float(i), 0.0f, 0.0f };
		item.Max = { float(i) + 1.0f, 1.0f, 1.0f };
		item.Face = Engine::IndirectCullFace::PositiveY;
		item.PlaneW = -1.0f;
		item.Command = { 36, 1, 0, i };
		return item;
	}

} // namespace

SWIM_TEST("Engine.RenderFeature", "IndirectCullStoreUploadsChangedSlotsAndTheCullerKeepsItsGraphShape")
{
	CullWorld world;
	Engine::IndirectCullStore store("Cull test items");
	Engine::IndirectCuller culler("Cull test");

	for (std::uint32_t i = 0; i < 100; ++i)
	{
		SWIM_CHECK_EQUAL(store.Allocate(), i);
		store.Set(i, Box(i));
	}

	world.Frame(store, culler);
	SWIM_CHECK_EQUAL(store.GetUploadedSlots(), 100u);
	SWIM_CHECK_EQUAL(store.GetCapacity(), 1024u);
	SWIM_CHECK_EQUAL(culler.Capacity(), 1024u);
	SWIM_CHECK_EQUAL(world.cache.GetMisses(), 1u);

	// Slot 5 as the culler reads it: min, face code (+Y is 3), max, plane w.
	const auto* bounds = world.CopiedInto("items bounds");
	SWIM_REQUIRE(bounds != nullptr);
	std::array<float, 8> five{};
	std::memcpy(five.data(), bounds->Bytes.data() + 5 * sizeof(five), sizeof(five));
	SWIM_CHECK(five == (std::array<float, 8>{ 5.0f, 0.0f, 0.0f, 3.0f, 6.0f, 1.0f, 1.0f, -1.0f }));

	// The early phase's constants: count, views (camera and two tiles), no history, stride,
	// eye, face planes on.
	const auto pushes = world.Commands("PushConstants");
	SWIM_REQUIRE(pushes.size() >= 2u);
	std::array<std::uint32_t, 4> counts{};
	std::array<float, 3> eye{};
	std::uint32_t flags = 0;
	std::memcpy(counts.data(), pushes.back().Data.data(), 16);
	std::memcpy(eye.data(), pushes.back().Data.data() + 16, 12);
	std::memcpy(&flags, pushes.back().Data.data() + 28, 4);
	SWIM_CHECK(counts == (std::array<std::uint32_t, 4>{ 100, 3, 1, 1024 }));
	SWIM_CHECK(eye == (std::array<float, 3>{ 1.0f, 2.0f, 3.0f }));
	SWIM_CHECK_EQUAL(flags, 1u);

	// Nothing changed: one slot copied again (the same passes every frame), the same shape.
	world.Frame(store, culler);
	SWIM_CHECK_EQUAL(store.GetUploadedSlots(), 1u);
	SWIM_CHECK_EQUAL(world.cache.GetMisses(), 1u);

	// Frees, a change and a shadow tile that skips this frame: only those slots, same shape.
	store.Free(99);
	store.Free(50);
	store.Set(10, Box(70));
	SWIM_CHECK_EQUAL(store.GetHighWater(), 99u);
	SWIM_CHECK_EQUAL(store.GetLiveCount(), 98u);
	world.shadows[1].Rendered = false;
	world.Frame(store, culler);
	SWIM_CHECK_EQUAL(store.GetUploadedSlots(), 3u);
	SWIM_CHECK_EQUAL(world.cache.GetMisses(), 1u);
	SWIM_CHECK_EQUAL(world.cache.GetHits(), 2u);
	SWIM_CHECK_EQUAL(culler.ViewCount(), 2u);
	const auto* commands = world.CopiedInto("items commands");
	SWIM_REQUIRE(commands != nullptr);
	std::array<std::uint32_t, 4> freed{};
	std::memcpy(freed.data(), commands->Bytes.data() + 50 * 16, 16);
	SWIM_CHECK(freed == (std::array<std::uint32_t, 4>{}));

	// Freed slots come back lowest first.
	SWIM_CHECK_EQUAL(store.Allocate(), 50u);
	SWIM_CHECK_EQUAL(store.Allocate(), 99u);
	SWIM_CHECK_EQUAL(store.GetHighWater(), 100u);

	// Growth: the store doubles and uploads everything again; the culler rounds up and
	// copies its history into the larger buffer.
	while (store.GetHighWater() < 1500)
	{
		store.Set(store.Allocate(), Box(store.GetHighWater()));
	}

	world.shadows[1].Rendered = true;
	world.Frame(store, culler);
	SWIM_CHECK_EQUAL(store.GetCapacity(), 2048u);
	SWIM_CHECK_EQUAL(store.GetUploadedSlots(), 1500u);
	SWIM_CHECK_EQUAL(culler.Capacity(), 2048u); // The next power of two.
	const auto* history = world.CopiedInto("Cull test");
	SWIM_REQUIRE(history != nullptr);
	SWIM_CHECK_EQUAL(history->GetDesc().Size, 2048u * 4u);
	bool grew = false;

	for (const auto& copy : world.Commands("CopyBuffer"))
	{
		grew = grew || (copy.Destination == history && copy.Size == 1024u * 4u);
	}

	SWIM_CHECK(grew);
	SWIM_CHECK_THROWS(store.Set(5000, Box(0)), std::out_of_range);
	SWIM_CHECK_THROWS(store.Free(50000), std::out_of_range);
}

SWIM_TEST("Engine.RenderFeature", "IndirectCullBatchCullsEveryGroupInOneDispatchPerPhase")
{
	CullWorld world;
	Engine::IndirectCullStore store("Batch test items");
	Engine::IndirectCullBatch batch("Batch test");
	// Group 0: camera, tiles and occlusion; 1: camera only, no occlusion; 2: tiles only;
	// 3 (no items): clusters of 96 vertices.
	// 4 (no items): indexed quads.
	const std::array<Engine::IndirectCullGroup, 5> groups{ { { true, true, true, false }, { true, false, false, true }, { false, true, false, false },
		{ true, true, true, false, 96 }, { true, true, true, false, 0, true } } };

	for (std::uint32_t i = 0; i < 90; ++i)
	{
		auto item = Box(i);
		item.Group = i % 3;
		store.Set(store.Allocate(), item);
	}

	store.Set(89, [] { auto item = Box(89); item.Group = 1; return item; }());
	SWIM_CHECK(std::vector<std::uint32_t>(store.GetGroupCounts().begin(), store.GetGroupCounts().end()) == (std::vector<std::uint32_t>{ 30, 31, 29 }));
	world.BatchFrame(store, batch, groups);

	// Min.w holds face + 8 * group: slot 5 is +Y (3) in group 2.
	const auto* bounds = world.CopiedInto("items bounds");
	SWIM_REQUIRE(bounds != nullptr);
	std::array<float, 8> five{};
	std::memcpy(five.data(), bounds->Bytes.data() + 5 * sizeof(five), sizeof(five));
	SWIM_CHECK_EQUAL(five[3], 3.0f + 16.0f);

	// First frame: one reset and one early dispatch for all three groups.
	const auto dispatches = world.Commands("Dispatch");
	SWIM_CHECK_EQUAL(dispatches.size(), std::size_t(2));
	const auto pushes = world.Commands("PushConstants");
	SWIM_REQUIRE(!pushes.empty());
	std::array<std::uint32_t, 4> head{};
	std::uint32_t groupCount = 0;
	std::memcpy(head.data(), pushes.back().Data.data(), 16);
	std::memcpy(&groupCount, pushes.back().Data.data() + 28, 4);
	SWIM_CHECK(head == (std::array<std::uint32_t, 4>{ 90, 3, 1, 4 })); // 90 items, camera and two tiles, cut, 3 views + late.
	SWIM_CHECK_EQUAL(groupCount, 5u);
	SWIM_CHECK_EQUAL(batch.GroupCount(), 5u);
	SWIM_CHECK_EQUAL(batch.Capacity(1), 1024u);
	SWIM_CHECK_EQUAL(batch.ViewCount(), 3u);

	// Late lists only where the camera has the occlusion test.
	SWIM_CHECK(batch.LateList(0).has_value());
	SWIM_CHECK(!batch.LateList(1).has_value());
	SWIM_CHECK(!batch.LateList(2).has_value());
	SWIM_CHECK(!batch.LateList(5).has_value());
	const auto late = *batch.LateList(0);
	SWIM_CHECK_EQUAL(late.Offset, 3u * 1024u * 16u); // Group 0's fourth list.
	SWIM_CHECK_EQUAL(late.CountOffset, 3u * 16u + 4u); // Its count: the second word of its uint4.
	SWIM_CHECK_EQUAL(late.MaxCount, 30u);
	SWIM_CHECK_EQUAL(late.ClusterVertices, 0u);

	// The cluster group's late list: its own buffer from record 0, drawn by its arguments uint4.
	const auto clustered = *batch.LateList(3);
	SWIM_CHECK_EQUAL(clustered.ClusterVertices, 96u);
	SWIM_CHECK_EQUAL(clustered.ClusterBase, 3u * 1024u);
	SWIM_CHECK_EQUAL(clustered.CountOffset, (3u * 4u + 3u) * 16u);
	SWIM_CHECK(clustered.Arguments != late.Arguments);

	// The indexed group's late list: 20-byte indexed commands in their own buffer.
	const auto quads = *batch.LateList(4);
	SWIM_CHECK(quads.Indexed);
	SWIM_CHECK_EQUAL(quads.Offset, 3u * 1024u * 20u);
	SWIM_CHECK_EQUAL(quads.CountOffset, (4u * 4u + 3u) * 16u + 4u);
	SWIM_CHECK(quads.Arguments != late.Arguments && quads.Arguments != clustered.Arguments);

	// The same items next frame: the same graph shape.
	world.BatchFrame(store, batch, groups);
	SWIM_CHECK_EQUAL(world.cache.GetMisses(), 1u);
}

SWIM_TEST("Engine.RenderFeature", "QuadIndexBufferUploadsItsPatternOnce")
{
	CullWorld world;
	Engine::QuadIndexBuffer quads(4);
	const auto frame = [&]
	{
		R::RenderGraph graph;
		auto context = world.Context(graph);
		const auto indices = quads.Import(context);
		graph.Export(indices, S::ResourceState::IndexBuffer);
		world.fixture.device.Commands->clear();
		world.fixture.executor->Execute(graph.Compile(world.cache));
		world.fixture.executor->Wait();
	};

	frame();
	const auto* indices = world.CopiedInto("Quad indices");
	SWIM_REQUIRE(indices != nullptr);
	SWIM_REQUIRE_EQUAL(indices->Bytes.size(), std::size_t(4 * 6 * 4));
	std::array<std::uint32_t, 12> first{};
	std::memcpy(first.data(), indices->Bytes.data(), sizeof(first));
	SWIM_CHECK(first == (std::array<std::uint32_t, 12>{ 0, 1, 2, 2, 3, 0, 4, 5, 6, 6, 7, 4 }));

	// Static after that: no copy.
	frame();
	SWIM_CHECK(world.Commands("CopyBuffer").empty());
}

SWIM_TEST("Engine.RenderFeature", "DescriptorTablesSkipARepeatOfTheirLastWrite")
{
	Swim::Testing::MockPipelineLayout layout;
	layout.program.Interface.DescriptorSchemas = { { 0, { { 0, S::DescriptorType::StorageBuffer, 1, S::ShaderStageMask::Compute } } } };
	Swim::Testing::MockDescriptorTable table(layout, 0);
	S::BufferDesc desc;
	desc.Size = 64;
	auto first = std::make_unique<Swim::Testing::MockMappedBuffer>(desc);
	const auto second = std::make_unique<Swim::Testing::MockMappedBuffer>(desc);
	SWIM_CHECK(second->GetCreationId() > first->GetCreationId());
	S::DescriptorWrite write{};
	write.BufferResource = first.get();
	table.WriteIfChanged({ &write, 1 });
	table.WriteIfChanged({ &write, 1 }); // The same: skipped.
	SWIM_CHECK_EQUAL(table.ElementWrites, 1u);
	SWIM_CHECK_EQUAL(table.GetWriteCount(), 1u);
	SWIM_CHECK_EQUAL(table.GetSkippedWriteCount(), 1u);
	write.BufferOffset = 16; // Another range of the same buffer.
	table.WriteIfChanged({ &write, 1 });
	SWIM_CHECK_EQUAL(table.ElementWrites, 2u);
	write.BufferResource = second.get();
	table.WriteIfChanged({ &write, 1 });
	SWIM_CHECK_EQUAL(table.ElementWrites, 3u);

	// A new buffer at a destroyed one's address is still a new resource.
	first.reset();
	auto third = std::make_unique<Swim::Testing::MockMappedBuffer>(desc);
	write.BufferResource = third.get();
	write.BufferOffset = 16;
	table.WriteIfChanged({ &write, 1 });
	SWIM_CHECK_EQUAL(table.ElementWrites, 4u);
	SWIM_CHECK_EQUAL(table.GetSkippedWriteCount(), 1u);
}

SWIM_TEST("Engine.RenderFeature", "DescriptorTablesWriteAnotherAccelerationStructure")
{
	struct Structure final : S::AccelerationStructure
	{
		S::AccelerationStructureDesc Desc;

		const S::AccelerationStructureDesc& GetDesc() const override { return Desc; }

		std::uint64_t GetGpuAddress() const override { return 0; }

		std::uintptr_t GetNativeHandle() const override { return 1; }
	};

	Swim::Testing::MockPipelineLayout layout;
	layout.program.Interface.DescriptorSchemas = { { 0, { { 0, S::DescriptorType::AccelerationStructure, 1, S::ShaderStageMask::Compute } } } };
	Swim::Testing::MockDescriptorTable table(layout, 0);
	// The path tracer rotates its scenes: a reused table has to follow, not keep an old frame's.
	const Structure first;
	const Structure second;
	S::DescriptorWrite write{};
	write.AccelerationStructureResource = &first;
	SWIM_CHECK(table.WriteIfChanged({ &write, 1 }));
	SWIM_CHECK(!table.WriteIfChanged({ &write, 1 }));
	write.AccelerationStructureResource = &second;
	SWIM_CHECK(table.WriteIfChanged({ &write, 1 }));
	SWIM_CHECK_EQUAL(table.GetWriteCount(), 2u);
}

SWIM_TEST("Engine.RenderFeature", "DirectionsProjectToTheScreenLikePointsAtInfinity")
{
	Engine::RenderFeatureView view;
	// Identity view and a symmetric perspective (row-major, clip.w = -z).
	view.ViewProjection = { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0.1f, 0, 0, -1, 0 };
	const auto ahead = view.ProjectDirection({ 0, 0, -1 });
	SWIM_CHECK(std::abs(ahead[0] - 0.5f) < 1e-6f && std::abs(ahead[1] - 0.5f) < 1e-6f && ahead[2] > 0.0f);
	const auto upRight = view.ProjectDirection({ 0.5f, 0.5f, -1 });
	SWIM_CHECK(std::abs(upRight[0] - 0.75f) < 1e-6f && std::abs(upRight[1] - 0.25f) < 1e-6f); // Top-left uv origin.
	SWIM_CHECK(view.ProjectDirection({ 0, 0, 1 })[2] < 0.0f);								  // Behind the camera.
}

SWIM_TEST("Engine.RenderFeature", "CloudsMarchIntoAnEnvironmentAtlasWhenTheyContribute")
{
	// VolumetricCloudsBake's and VolumetricCloudsEnvironment's interfaces (VolumetricClouds.slang).
	Swim::Testing::GpuSceneFixture fixture;
	fixture.device.CreateTextures = true;
	std::map<std::string, Engine::RuntimeComputeProgram> programs;
	const auto f16 = S::Format::RGBA16Float;
	const auto none = S::Format::Undefined;
	const auto add = [&](const std::string& name, const std::vector<std::tuple<const char*, S::DescriptorType, S::Format>>& slots)
	{
		auto& program = programs[name];
		auto layout = std::make_unique<Swim::Testing::MockPipelineLayout>();
		S::DescriptorSchemaDesc space{ 0, {} };

		for (std::uint32_t i = 0; i < slots.size(); ++i)
		{
			const auto& [slotName, type, format] = slots[i];
			S::DescriptorBindingDesc binding{ i, type, 1, S::ShaderStageMask::Compute };
			binding.StorageTextureFormat = format;
			space.Bindings.push_back(binding);
			program.Bindings.push_back({ slotName, 0, i, type, format });
		}

		layout->program.Interface.DescriptorSchemas = { space };
		program.Layout = std::move(layout);
		program.Pipeline = std::make_unique<Swim::Testing::MockComputePipeline>();
		program.ThreadGroupSize = { 8, 8, 1 };
	};
	add("VolumetricCloudsBake", { { "ShapeAtlas", S::DescriptorType::StorageTexture, f16 }, { "WeatherMap", S::DescriptorType::StorageTexture, f16 } });
	add("VolumetricCloudsEnvironment", { { "Params", S::DescriptorType::ReadOnlyStorageBuffer, none },
										   { "Clouds", S::DescriptorType::StorageTexture, f16 }, { "ShapeAtlas", S::DescriptorType::SampledTexture, none },
										   { "WeatherMap", S::DescriptorType::SampledTexture, none }, { "LinearClamp", S::DescriptorType::Sampler, none },
										   { "LinearRepeat", S::DescriptorType::Sampler, none } });
	const auto sampler = fixture.device.CreateSampler(S::SamplerDesc{});
	std::vector<std::string> loaded;
	Engine::RenderFeatureView view;
	Engine::RenderSettings settings;
	Engine::RenderFeatureContext::Services services;
	services.LoadCompute = [&](std::string_view name) -> const Engine::RuntimeComputeProgram&
	{
		loaded.push_back(std::string(name));
		return programs.at(std::string(name));
	};
	services.GetSampler = [&](std::string_view) -> S::Sampler&
	{
		return *sampler;
	};
	services.Device = &fixture.device;

	Engine::VolumetricClouds clouds;
	SWIM_CHECK(clouds.ContributesToEnvironment());
	// The render callbacks read the copy Extract takes.
	clouds.Settings.Environment = false;
	SWIM_CHECK(clouds.ContributesToEnvironment());
	clouds.Extract();
	SWIM_CHECK(!clouds.ContributesToEnvironment());
	clouds.Settings.Environment = true;
	clouds.Settings.Coverage = 0.0f;
	clouds.Extract();
	SWIM_CHECK(!clouds.ContributesToEnvironment());
	clouds.Settings.Coverage = 0.5f;
	clouds.Extract();

	R::RenderGraph graph;
	// The environment context has no scene color or depth.
	Engine::RenderFeatureContext context(graph, Engine::RenderFeatureStage::BeforeTemporal, view, settings, {}, {}, services);
	SWIM_CHECK(!clouds.RecordEnvironment(context, 0).has_value());
	const auto result = clouds.RecordEnvironment(context, 32);
	SWIM_REQUIRE(result.has_value());
	SWIM_CHECK(loaded.front() == "VolumetricCloudsBake");
	SWIM_CHECK(loaded.back() == "VolumetricCloudsEnvironment");
	const auto desc = graph.GetDesc(*result);
	SWIM_CHECK(desc.Extent.Width == 32 && desc.Extent.Height == 32 * 6);
	SWIM_CHECK(desc.PixelFormat == S::Format::RGBA16Float);
	SWIM_CHECK((static_cast<std::uint32_t>(desc.Usage) & static_cast<std::uint32_t>(S::TextureUsage::Sampled)) != 0);
	graph.Export(*result, S::ResourceState::ShaderRead);
	fixture.device.Commands->clear();
	fixture.executor->Execute(graph.Compile());
	fixture.executor->Wait();
	std::vector<Swim::Testing::MockCommand> dispatches;

	for (const auto& command : *fixture.device.Commands)
	{
		if (command.Kind == "Dispatch")
		{
			dispatches.push_back(command);
		}
	}

	// The noise is baked once (one thread per atlas texel and weather texel), then one
	// texel per thread over the 32 x 192 atlas.
	SWIM_REQUIRE_EQUAL(dispatches.size(), std::size_t(2));
	SWIM_CHECK_EQUAL(dispatches[0].SourceOffset, 2080u / 8u);
	SWIM_CHECK_EQUAL(dispatches[0].DestinationOffset, (1040u + 256u) / 8u);
	SWIM_CHECK_EQUAL(dispatches[1].SourceOffset, 4u);
	SWIM_CHECK_EQUAL(dispatches[1].DestinationOffset, 24u);

	// Later frames reuse the baked noise.
	R::RenderGraph next;
	view.Frame = 1;
	Engine::RenderFeatureContext nextContext(next, Engine::RenderFeatureStage::BeforeTemporal, view, settings, {}, {}, services);
	loaded.clear();
	const auto nextResult = clouds.RecordEnvironment(nextContext, 32);
	SWIM_REQUIRE(nextResult.has_value());
	SWIM_CHECK(loaded.back() == "VolumetricCloudsEnvironment");
	next.Export(*nextResult, S::ResourceState::ShaderRead);
	fixture.device.Commands->clear();
	fixture.executor->Execute(next.Compile());
	fixture.executor->Wait();
	std::size_t nextDispatches = 0;

	for (const auto& command : *fixture.device.Commands)
	{
		nextDispatches += command.Kind == "Dispatch" ? 1u : 0u;
	}

	SWIM_CHECK_EQUAL(nextDispatches, std::size_t(1));

	// A reloaded bake program bakes again.
	programs["VolumetricCloudsBake"].Pipeline = std::make_unique<Swim::Testing::MockComputePipeline>();
	R::RenderGraph reloaded;
	view.Frame = 2;
	Engine::RenderFeatureContext reloadedContext(reloaded, Engine::RenderFeatureStage::BeforeTemporal, view, settings, {}, {}, services);
	const auto reloadedResult = clouds.RecordEnvironment(reloadedContext, 32);
	SWIM_REQUIRE(reloadedResult.has_value());
	reloaded.Export(*reloadedResult, S::ResourceState::ShaderRead);
	fixture.device.Commands->clear();
	fixture.executor->Execute(reloaded.Compile());
	fixture.executor->Wait();
	std::size_t reloadedDispatches = 0;

	for (const auto& command : *fixture.device.Commands)
	{
		reloadedDispatches += command.Kind == "Dispatch" ? 1u : 0u;
	}

	SWIM_CHECK_EQUAL(reloadedDispatches, std::size_t(2));
}

SWIM_TEST("Engine.ShaderLibrary", "GeneratedCatalogAndCustomProgramsUseTheSameArtifactRegistration")
{
	Swim::Testing::MockDevice device;
	Engine::ShaderLibrary shaders(device, std::filesystem::path(SWIM_RUNTIME_SHADER_DIR));
	SWIM_CHECK(!Engine::ShaderLibrary::RequiredPrograms().empty());

	for (const auto name : Engine::ShaderLibrary::RequiredPrograms())
	{
		SWIM_CHECK(shaders.Contains(name));
	}

	shaders.Register({ "GameHistogram", "PostHistogram.spv", "PostHistogram.reflection.json" });
	SWIM_CHECK(shaders.Contains("GameHistogram"));
	SWIM_CHECK_THROWS(shaders.Register({ "GameHistogram", "PostHistogram.spv", "PostHistogram.reflection.json" }), std::invalid_argument);
	SWIM_CHECK_THROWS(shaders.Register({ "../BadName", "x.spv", "x.json" }), std::invalid_argument);
	SWIM_CHECK(!shaders.Contains("NeverRegistered"));
	SWIM_CHECK_THROWS(shaders.LoadCompute("NeverRegistered"), std::runtime_error);
}

SWIM_TEST("Engine.ShaderLibrary", "ParsedArtifactsStayCachedUntilExplicitInvalidation")
{
	struct Directory
	{
		std::filesystem::path Root;

		~Directory()
		{
			std::error_code error;
			std::filesystem::remove_all(Root, error);
		}
	};

	Directory temporary{ std::filesystem::temp_directory_path() /
		("SwimShaderCache_" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count())) };
	SWIM_REQUIRE(std::filesystem::create_directory(temporary.Root));
	const std::filesystem::path originals(SWIM_RUNTIME_SHADER_DIR);
	std::filesystem::copy_file(originals / "PostHistogram.spv", temporary.Root / "test.spv");
	std::filesystem::copy_file(originals / "PostHistogram.reflection.json", temporary.Root / "test.json");
	Swim::Testing::MockDevice device;
	Engine::ShaderLibrary shaders(device, temporary.Root);
	shaders.Register({ "TemporaryHistogram", "test.spv", "test.json" });
	const auto failure = [&]
	{
		try
		{
			shaders.LoadCompute("TemporaryHistogram");
		}
		catch (const std::runtime_error& error)
		{
			return std::string(error.what());
		}

		return std::string();
	};

	// The mock rejects GPU creation, after real reflection parsing/conversion succeeds.
	SWIM_CHECK(failure().find("cannot create compute program") != std::string::npos);
	{
		std::ofstream broken(temporary.Root / "test.json");
		broken << "invalid json";
	}
	SWIM_CHECK(failure().find("cannot create compute program") != std::string::npos);
	shaders.Invalidate("TemporaryHistogram");
	SWIM_CHECK(failure().find("reflection:") != std::string::npos);
}

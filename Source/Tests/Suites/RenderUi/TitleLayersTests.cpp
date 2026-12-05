#include "Engine/Systems/Renderer/Runtime/RenderSettings.h"
#include "Engine/Systems/Renderer/Runtime/ShaderLibrary.h"
#include "Engine/Systems/Renderer/TextFeatures/TitleLayers.h"
#include "Tests/Fixtures/GpuSceneFixture.h"
#include "Tests/Fixtures/TextFontFixture.h"
#include "Tests/Framework/Test.h"

#include <map>
#include <memory>
#include <string>
#include <tuple>
#include <vector>

namespace
{

	namespace R = Swim::Render;
	namespace S = Swim::Rhi;

	// The title programs with the bindings their Slang source declares (TitleLayers.slang).
	struct TitleWorld
	{
		TitleWorld()
		{
			fixture.device.CreateTextures = true;
			const auto sampled = S::DescriptorType::SampledTexture;
			const auto storage = S::DescriptorType::StorageTexture;
			const auto buffer = S::DescriptorType::ReadOnlyStorageBuffer;
			const auto rgba8 = S::Format::RGBA8Unorm;
			Add("TitleLayersAtlas", { { "Texels", buffer, S::Format::Undefined }, { "Atlas", storage, rgba8 } });
			Add("TitleLayersCopy", { { "Color", sampled, S::Format::Undefined }, { "Output", storage, rgba8 } });
			Add("TitleLayers",
				{ { "Glyphs", buffer, S::Format::Undefined }, { "Atlas", sampled, S::Format::Undefined },
					{ "LinearClamp", S::DescriptorType::Sampler, S::Format::Undefined }, { "Output", storage, rgba8 } });
			linear = fixture.device.CreateSampler(S::SamplerDesc{});
			view.Width = 64;
			view.Height = 32;
		}

		void Add(const std::string& name, const std::vector<std::tuple<std::string, S::DescriptorType, S::Format>>& slots)
		{
			auto& program = programs[name];
			auto layout = std::make_unique<Swim::Testing::MockPipelineLayout>();
			S::DescriptorSchemaDesc space{ 0, {} };

			for (std::uint32_t i = 0; i < slots.size(); ++i)
			{
				const auto& [slot, type, format] = slots[i];
				S::DescriptorBindingDesc binding{ i, type, 1, S::ShaderStageMask::Compute };
				binding.StorageTextureFormat = format;
				space.Bindings.push_back(binding);
				program.Bindings.push_back({ slot, 0, i, type, format });
			}

			layout->program.Interface.DescriptorSchemas = { space };
			layout->program.Interface.PushConstants = { { 0, 128, S::ShaderStageMask::Compute } };
			program.Layout = std::move(layout);
			program.Pipeline = std::make_unique<Swim::Testing::MockComputePipeline>();
			program.ThreadGroupSize = { 8, 8, 1 };
		}

		// Records the feature over an RGBA8 frame and runs the graph; returns the programs dispatched.
		std::vector<std::string> Run(Engine::RenderFeature& feature)
		{
			R::RenderGraph graph;
			S::TextureDesc desc;
			desc.Extent = { view.Width, view.Height, 1 };
			desc.PixelFormat = S::Format::RGBA8Unorm;
			desc.Usage = S::TextureUsage::Sampled | S::TextureUsage::ColorAttachment;
			const auto color = graph.CreateTexture(desc);
			desc.PixelFormat = S::Format::D32Float;
			desc.Usage = S::TextureUsage::Sampled | S::TextureUsage::DepthStencilAttachment;
			const auto depth = graph.CreateTexture(desc);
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
			Engine::RenderFeatureContext::Services services;
			services.Device = &fixture.device;
			std::vector<std::string> loaded;
			services.LoadCompute = [&](std::string_view name) -> const Engine::RuntimeComputeProgram&
			{
				loaded.push_back(std::string(name));
				return programs.at(std::string(name));
			};
			services.GetSampler = [&](std::string_view) -> S::Sampler&
			{
				return *linear;
			};
			Engine::RenderFeatureContext context(graph, feature.GetStage(), view, settings, color, depth, services);
			feature.Record(context);
			graph.Export(context.Color(), S::ResourceState::ShaderRead);
			fixture.device.Commands->clear();
			fixture.executor->Execute(graph.Compile());
			fixture.executor->Wait();
			return loaded;
		}

		Swim::Testing::GpuSceneFixture fixture;
		std::map<std::string, Engine::RuntimeComputeProgram> programs;
		std::unique_ptr<S::Sampler> linear;
		Engine::RenderFeatureView view;
		Engine::RenderSettings settings;
	};

} // namespace

SWIM_TEST("RenderUi.TitleLayers", "UploadsTheAtlasOnceThenDrawsEachLayer")
{
	TitleWorld world;
	Engine::TitleLayers titles;
	titles.SetDefaultFont(Swim::Testing::LoadTextFontFixture());
	SWIM_CHECK(world.Run(titles).empty()); // No layers: nothing recorded.

	Engine::TitleLayers::Layer layer;
	layer.Text = "Go";
	layer.Stroke = 0.05f;
	layer.DropShadow.Opacity = 0.6f;
	titles.Layers.push_back(layer);

	// The first frame writes the whole new atlas (never reading it first), then draws.
	auto passes = world.Run(titles);
	SWIM_CHECK((passes == std::vector<std::string>{ "TitleLayersAtlas", "TitleLayersCopy", "TitleLayers" }));

	// Same glyphs: no upload; new glyphs change rows in place.
	passes = world.Run(titles);
	SWIM_CHECK((passes == std::vector<std::string>{ "TitleLayersCopy", "TitleLayers" }));
	titles.Layers[0].Text = "Win";
	titles.Layers.push_back(layer);
	passes = world.Run(titles);
	SWIM_CHECK((passes == std::vector<std::string>{ "TitleLayersAtlas", "TitleLayersCopy", "TitleLayers", "TitleLayers" }));
}

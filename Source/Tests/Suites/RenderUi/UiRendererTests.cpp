#include "Engine/Systems/Renderer/RenderGraph/RenderGraphExecutor.h"
#include "Engine/Systems/Renderer/UiRendering/UiRenderer.h"
#include "Tests/Fixtures/BindlessTableFixture.h"
#include "Tests/Fixtures/TextFontFixture.h"
#include "Tests/Framework/Test.h"

#include <cstring>
#include <stdexcept>

using namespace Swim;
using namespace Swim::Render;

namespace
{

	class MockGraphicsPipeline final : public Rhi::GraphicsPipeline
	{

	  public:

		std::uintptr_t GetNativeHandle() const override { return 31; }

	};

	// A mock device, a bindless table and the UI program's layout (space 0: the quad
	// buffer; space 1: the bindless arrays).
	struct UiWorld
	{
		UiWorld()
		{
			bindlessFixture = std::make_unique<Testing::BindlessTableFixture>(16, 4);
			executor = std::make_unique<RenderGraphExecutor>(Device());
			table = std::make_unique<BindlessResourceTable>(Device(), bindlessFixture->Desc());
			renderLayout.program.Interface.DescriptorSchemas = {
				Rhi::DescriptorSchemaDesc{ 0,
					{ { UiRenderBindings::Quads, Rhi::DescriptorType::ReadOnlyStorageBuffer, 1,
						Rhi::ShaderStageMask::Vertex | Rhi::ShaderStageMask::Fragment } } },
				Testing::BindlessTableFixture::MakeSpace(16, 4)
			};
		}

		Testing::MockDevice& Device() { return bindlessFixture->device; }

		std::unique_ptr<Rhi::Texture> Target(
			Rhi::Format format = Rhi::Format::RGBA8Unorm, std::uint32_t width = 64, std::uint32_t height = 32)
		{
			Rhi::TextureDesc desc;
			desc.Extent = { width, height, 1 };
			desc.PixelFormat = format;
			desc.Usage = Rhi::TextureUsage::ColorAttachment | Rhi::TextureUsage::TransferSource;
			return Device().CreateTexture(desc);
		}

		void Run(RenderGraph& graph)
		{
			Device().Commands->clear();
			executor->Execute(graph.Compile());
			executor->Wait();
		}

		std::vector<Testing::MockCommand> Commands(const std::string& kind) const
		{
			std::vector<Testing::MockCommand> result;

			for (const auto& command : *bindlessFixture->device.Commands)
			{
				if (command.Kind == kind)
				{
					result.push_back(command);
				}
			}

			return result;
		}

		UiRenderProgram Program() { return { &pipeline, &renderLayout }; }

		std::unique_ptr<Testing::BindlessTableFixture> bindlessFixture;
		std::unique_ptr<RenderGraphExecutor> executor;
		std::unique_ptr<BindlessResourceTable> table;
		Testing::MockPipelineLayout renderLayout;
		MockGraphicsPipeline pipeline;
	};

} // namespace

SWIM_TEST("Render.Ui.AtlasTextures", "UploadsWholePagesOnceThenOnlyChangedRows")
{
	UiWorld world;
	const auto font = Swim::Testing::LoadTextFontFixture();
	Text::GlyphAtlasDesc atlasDesc;
	atlasDesc.PageSize = 128;
	Text::GlyphAtlas atlas(atlasDesc);
	atlas.Get(font, font->GetGlyph(U'A'));
	UiAtlasTextures textures(world.Device(), *world.table);
	const auto texturesBefore = world.Device().TextureCreateCount;

	RenderGraph graph;
	const auto frame = textures.Update(graph, atlas);
	SWIM_REQUIRE_EQUAL(frame.Pages.size(), 1u);
	SWIM_CHECK_EQUAL(frame.UploadedRows, 128u); // The first upload initializes the whole page.
	SWIM_CHECK_EQUAL(frame.UploadedBytes, 128ull * 128 * 4);
	SWIM_CHECK(frame.TextureIndices[0] != BindlessResourceTable::FallbackIndex);
	SWIM_CHECK_EQUAL(frame.SamplerIndex, textures.GetSamplerIndex());
	SWIM_CHECK_THROWS(textures.Update(graph, atlas), std::logic_error); // Awaiting commit.
	world.Run(graph);
	textures.CommitFrame();
	SWIM_CHECK_EQUAL(world.Device().TextureCreateCount, texturesBefore + 1);
	SWIM_CHECK_EQUAL(world.Commands("CopyBufferToTexture").size(), std::size_t(1));
	// The GPU page holds the RGB distances with opaque alpha.
	const auto* pageView = static_cast<const Testing::MockTextureView*>(world.bindlessFixture->Table().Element(1, frame.TextureIndices[0]));
	auto* gpuPage = static_cast<Testing::MockTexture*>(&pageView->GetTexture());
	const auto view = atlas.GetPage(0);
	const auto& bytes = gpuPage->Bytes({});
	bool same = true;

	for (std::size_t texel = 0; texel < std::size_t(view.Size) * view.Size; ++texel)
	{
		for (int c = 0; c < 3; ++c)
		{
			same = same && std::to_integer<std::uint8_t>(bytes[texel * 4 + c]) == view.Pixels[texel * 3 + c];
		}

		same = same && std::to_integer<std::uint8_t>(bytes[texel * 4 + 3]) == 255u;
	}

	SWIM_CHECK(same);

	// Nothing new: no upload. A new glyph: only its shelf's rows.
	RenderGraph quiet;
	SWIM_CHECK_EQUAL(textures.Update(quiet, atlas).UploadedPages, 0u);
	world.Run(quiet);
	textures.CommitFrame();
	SWIM_CHECK(world.Commands("CopyBufferToTexture").empty());
	const auto entry = atlas.Get(font, font->GetGlyph(U'W'));
	RenderGraph partial;
	const auto update = textures.Update(partial, atlas);
	SWIM_CHECK_EQUAL(update.UploadedRows, atlas.GetChangedRows(0, 1).Height);
	SWIM_CHECK(update.UploadedRows < 128u);
	// An aborted frame is uploaded again next time.
	textures.AbortFrame();
	RenderGraph retry;
	SWIM_CHECK_EQUAL(textures.Update(retry, atlas).UploadedRows, update.UploadedRows);
	world.Run(retry);
	textures.CommitFrame();
	const auto& updated = gpuPage->Bytes({});
	const std::size_t probe = (std::size_t(entry.Y) * view.Size + entry.X + entry.Width / 2) * 4;
	const auto latest = atlas.GetPage(0);
	const std::uint8_t expected = latest.Pixels[probe / 4 * 3];
	SWIM_CHECK_EQUAL(std::to_integer<std::uint8_t>(updated[probe]), expected);
	SWIM_CHECK_EQUAL(textures.GetStats().Pages, 1u);
	SWIM_CHECK_EQUAL(textures.GetStats().UploadedBytes, 128ull * 128 * 4 + std::uint64_t(update.UploadedBytes));

	// Switching atlases requires a release; pages retire after their last use.
	Text::GlyphAtlas other(atlasDesc);
	RenderGraph wrong;
	SWIM_CHECK_THROWS(textures.Update(wrong, other), std::logic_error);
	Testing::MockTimeline timeline;
	textures.Release({ &timeline, 5 });
	SWIM_CHECK_EQUAL(textures.GetStats().RetiringPages, 1u);
	SWIM_CHECK_EQUAL(textures.Collect(), 0u);
	timeline.Complete(5);
	SWIM_CHECK_EQUAL(textures.Collect(), 1u);
	SWIM_CHECK(world.bindlessFixture->Table().Element(1, frame.TextureIndices[0]) == world.bindlessFixture->fallbackView.get());
	other.Get(font, font->GetGlyph(U'x'));
	RenderGraph fresh;
	SWIM_CHECK_EQUAL(textures.Update(fresh, other).UploadedRows, 128u);
	textures.AbortFrame();
}

SWIM_TEST("Render.Ui.Renderer", "RecordsOneInstancedDrawWithBindlessTablesAndConstants")
{
	UiWorld world;
	const auto font = Swim::Testing::LoadTextFontFixture();
	Text::GlyphAtlas atlas;
	UI::UiDocument document;
	const auto label = document.Create(document.GetRoot());
	UI::UiStyle style;
	style.Background = { 0.1f, 0.2f, 0.3f, 1.0f };
	style.CornerRadius = 4.0f;
	document.SetStyle(label, style);
	document.SetText(label, font, "Hi!", 16.0f);
	document.Layout({ 64, 32 }, 1.0f);
	const auto& paint = document.Paint(atlas);
	SWIM_REQUIRE_EQUAL(paint.size(), 4u); // Background + three glyphs.

	UiAtlasTextures textures(world.Device(), *world.table);
	UiRenderer renderer;
	auto target = world.Target();
	RenderGraph graph;
	const auto atlasFrame = textures.Update(graph, atlas);
	const auto color = graph.ImportTexture(*target, Rhi::ResourceState::ColorAttachment);
	graph.Export(color, Rhi::ResourceState::ColorAttachment);
	UiRenderFrame frame;
	frame.Paint = paint;
	frame.Target = color;
	frame.Atlas = &atlasFrame;
	const auto pass = renderer.Record(graph, frame, world.Program(), world.table->GetTable());
	SWIM_REQUIRE(pass.has_value());
	world.Run(graph);
	textures.CommitFrame();
	SWIM_CHECK_EQUAL(renderer.GetStats().Quads, 4u);
	SWIM_CHECK_EQUAL(renderer.GetStats().Glyphs, 3u);
	const auto draws = world.Commands("Draw");
	SWIM_REQUIRE_EQUAL(draws.size(), std::size_t(1));
	SWIM_CHECK(draws[0].SourceOffset == 6u && draws[0].DestinationOffset == 4u);
	const auto tables = world.Commands("BindDescriptorTable");
	SWIM_REQUIRE_EQUAL(tables.size(), std::size_t(2));
	SWIM_CHECK(tables[0].SourceOffset == 0u && tables[1].SourceOffset == UiRenderBindings::BindlessSpace);
	SWIM_CHECK(tables[1].Source == &world.table->GetTable());
	const auto pushes = world.Commands("PushConstants");
	SWIM_REQUIRE_EQUAL(pushes.size(), std::size_t(1));
	GpuUiDrawConstants constants{};
	SWIM_REQUIRE_EQUAL(pushes[0].Data.size(), sizeof(constants));
	std::memcpy(&constants, pushes[0].Data.data(), sizeof(constants));
	SWIM_CHECK(constants.TargetSize[0] == 64.0f && constants.TargetSize[1] == 32.0f);
	SWIM_CHECK_EQUAL(constants.Encoding, 0u);
	// Glyph instances sample the atlas page through its bindless element.
	const auto& quads = renderer.GetLastQuads();
	SWIM_CHECK_EQUAL(quads[0].Kind, UiQuadSolid);
	SWIM_CHECK_NEAR(quads[0].Radius, 4.0f, 1e-6f);

	for (std::size_t i = 1; i < quads.size(); ++i)
	{
		SWIM_CHECK_EQUAL(quads[i].Kind, UiQuadGlyph);
		SWIM_CHECK_EQUAL(quads[i].Texture, atlasFrame.TextureIndices[0]);
		SWIM_CHECK_EQUAL(quads[i].Sampler, atlasFrame.SamplerIndex);
	}

	// The upload precedes the draw (the pass declares the page as a sampled read).
	std::size_t upload = 0, draw = 0, index = 0;

	for (const auto& command : *world.Device().Commands)
	{
		upload = command.Kind == "CopyBufferToTexture" ? index : upload;
		draw = command.Kind == "Draw" ? index : draw;
		++index;
	}

	SWIM_CHECK(upload < draw);
}

SWIM_TEST("Render.Ui.Renderer", "ValidatesTargetsEncodingsAndEmptyFrames")
{
	UiWorld world;
	UiRenderer renderer;
	auto target = world.Target();
	auto srgb = world.Target(Rhi::Format::RGBA8UnormSrgb);
	RenderGraph graph;
	const auto color = graph.ImportTexture(*target, Rhi::ResourceState::ColorAttachment);
	UiRenderFrame frame;
	frame.Target = color;
	SWIM_CHECK(!renderer.Record(graph, frame, world.Program(), world.table->GetTable()).has_value()); // Nothing to draw.
	frame.Clear = true;
	frame.ClearColor = { 0, 0, 0, 1 };
	SWIM_CHECK(renderer.Record(graph, frame, world.Program(), world.table->GetTable()).has_value());
	graph.Export(color, Rhi::ResourceState::ColorAttachment);
	world.Run(graph);
	SWIM_CHECK(world.Commands("Draw").empty()); // A clear-only pass.

	RenderGraph invalid;
	const auto srgbTarget = invalid.ImportTexture(*srgb, Rhi::ResourceState::ColorAttachment);
	frame.Target = srgbTarget;
	SWIM_CHECK_THROWS(renderer.Record(invalid, frame, world.Program(), world.table->GetTable()), std::invalid_argument);
	frame.Composition.Encoding = UiOutputEncoding::Linear;
	SWIM_CHECK(renderer.Record(invalid, frame, world.Program(), world.table->GetTable()).has_value());
	SWIM_CHECK_THROWS(renderer.Record(invalid, frame, {}, world.table->GetTable()), std::invalid_argument);
	frame.Composition.PaperWhiteNits = -1.0f;
	SWIM_CHECK_THROWS(renderer.Record(invalid, frame, world.Program(), world.table->GetTable()), std::invalid_argument);

	// Per-format pipeline descriptions keep their format storage alive.
	Testing::MockShaderProgram program;
	const auto a = UiRenderer::PipelineDesc(Rhi::Format::RGBA8Unorm, program, world.renderLayout);
	const auto b = UiRenderer::PipelineDesc(Rhi::Format::RGBA16Float, program, world.renderLayout);
	SWIM_CHECK(a.ColorFormats[0] == Rhi::Format::RGBA8Unorm && b.ColorFormats[0] == Rhi::Format::RGBA16Float);
	SWIM_CHECK(a.BlendAttachments[0].Enabled && a.BlendAttachments[0].DestinationColor == Rhi::BlendFactor::OneMinusSourceAlpha &&
		a.BlendAttachments[0].SourceColor == Rhi::BlendFactor::One);
	SWIM_CHECK_THROWS(UiRenderer::PipelineDesc(Rhi::Format::D32Float, program, world.renderLayout), std::invalid_argument);
	SWIM_CHECK_THROWS(UiRenderer(UiRendererDesc{ 0 }), std::invalid_argument);
}

SWIM_TEST("Render.Ui.Renderer", "InvertingImagesSplitTheDrawAtBlendChanges")
{
	UiWorld world;
	UI::UiDocument document;
	UI::UiStyle row;
	row.Flow = UI::UiFlow::Row;
	row.Background = { 0.2f, 0.2f, 0.2f, 1.0f };
	document.SetStyle(document.GetRoot(), row);
	// Paint order: background, normal, invert, solid, invert, invert.
	const auto image = [&](UI::UiBlend blend)
	{
		UI::UiImage desc;
		desc.Texture = 3;
		desc.Sampler = 1;
		desc.Size = { 8, 8 };
		desc.Blend = blend;
		document.SetImage(document.Create(document.GetRoot()), desc);
	};
	image(UI::UiBlend::Normal);
	image(UI::UiBlend::Invert);
	const auto solid = document.Create(document.GetRoot());
	UI::UiStyle solidStyle;
	solidStyle.Width = UI::UiLength::Pixels(8);
	solidStyle.Height = UI::UiLength::Pixels(8);
	solidStyle.Background = { 1, 0, 0, 1 };
	document.SetStyle(solid, solidStyle);
	image(UI::UiBlend::Invert);
	image(UI::UiBlend::Invert);
	document.Layout({ 64, 32 }, 1.0f);
	Text::GlyphAtlas atlas;
	const auto& paint = document.Paint(atlas);
	SWIM_REQUIRE_EQUAL(paint.size(), 6u);

	UiRenderer renderer;
	auto target = world.Target();
	RenderGraph graph;
	const auto color = graph.ImportTexture(*target, Rhi::ResourceState::ColorAttachment);
	graph.Export(color, Rhi::ResourceState::ColorAttachment);
	UiRenderFrame frame;
	frame.Paint = paint;
	frame.Target = color;
	SWIM_CHECK_THROWS(
		renderer.Record(graph, frame, world.Program(), world.table->GetTable()), std::invalid_argument); // No invert pipeline.
	MockGraphicsPipeline invert;
	auto program = world.Program();
	program.InvertPipeline = &invert;
	SWIM_REQUIRE(renderer.Record(graph, frame, program, world.table->GetTable()).has_value());
	world.Run(graph);

	const auto runs = Ui::BuildDrawRuns(renderer.GetLastQuads());
	SWIM_REQUIRE_EQUAL(runs.size(), std::size_t(4));
	SWIM_CHECK_EQUAL(renderer.GetStats().Draws, 4u);
	const std::uint32_t firsts[4] = { 0, 2, 3, 4 }, counts[4] = { 2, 1, 1, 2 };
	const void* pipelines[4] = { &world.pipeline, &invert, &world.pipeline, &invert };
	const auto draws = world.Commands("Draw");
	const auto binds = world.Commands("BindGraphicsPipeline");
	SWIM_REQUIRE_EQUAL(draws.size(), std::size_t(4));
	SWIM_REQUIRE_EQUAL(binds.size(), std::size_t(4));

	for (std::size_t i = 0; i < 4; ++i)
	{
		SWIM_CHECK(runs[i].First == firsts[i] && runs[i].Count == counts[i]);
		SWIM_CHECK(draws[i].SourceOffset == 6u && draws[i].DestinationOffset == counts[i] && draws[i].Size == firsts[i]);
		SWIM_CHECK(binds[i].Source == pipelines[i]);
	}

	// Without inverting images: one run, and the invert pipeline is not needed.
	std::vector<GpuUiQuad> plain(3);
	SWIM_CHECK_EQUAL(Ui::BuildDrawRuns(plain).size(), std::size_t(1));
	SWIM_CHECK(Ui::BuildDrawRuns({}).empty());

	// The blend: opaque white inverts, transparent texels keep the target, half coverage mixes.
	const Ui::Float4 dark{ 0.2f, 0.2f, 0.2f, 1.0f }, light{ 0.9f, 0.9f, 0.9f, 1.0f };
	SWIM_CHECK_NEAR(Ui::BlendInvert(dark, { 1, 1, 1, 1 })[0], 0.8f, 1e-6f);
	SWIM_CHECK_NEAR(Ui::BlendInvert(light, { 1, 1, 1, 1 })[0], 0.1f, 1e-6f);
	SWIM_CHECK(Ui::BlendInvert(dark, { 0, 0, 0, 0 }) == dark);
	SWIM_CHECK_NEAR(Ui::BlendInvert(dark, { 0.5f, 0.5f, 0.5f, 0.5f })[0], 0.5f, 1e-6f);
	Testing::MockShaderProgram shader;
	const auto desc =
		UiRenderer::PipelineDesc(Rhi::Format::RGBA8Unorm, shader, world.renderLayout, Rhi::Format::Undefined, UI::UiBlend::Invert);
	SWIM_CHECK(desc.BlendAttachments[0].SourceColor == Rhi::BlendFactor::OneMinusDestinationColor &&
		desc.BlendAttachments[0].DestinationColor == Rhi::BlendFactor::OneMinusSourceColor &&
		desc.BlendAttachments[0].DestinationAlpha == Rhi::BlendFactor::OneMinusSourceAlpha);
}

SWIM_TEST("Render.Ui.Renderer", "BatchDrawsSeveralCanvasesInOnePassWithTheirOwnConstants")
{
	UiWorld world;
	UiRenderer renderer;
	Text::GlyphAtlas atlas;
	// Two canvases of solid panels: one with two, one with one.
	UI::UiDocument first;
	UI::UiDocument second;
	UI::UiStyle style;
	style.Background = { 0.2f, 0.4f, 0.6f, 1.0f };
	style.Width = UI::UiLength::Pixels(10.0f);
	style.Height = UI::UiLength::Pixels(10.0f);
	first.SetStyle(first.Create(first.GetRoot()), style);
	first.SetStyle(first.Create(first.GetRoot()), style);
	second.SetStyle(second.Create(second.GetRoot()), style);
	first.Layout({ 64, 32 }, 1.0f);
	second.Layout({ 64, 32 }, 1.0f);
	const auto firstPaint = first.Paint(atlas);
	const std::vector<UI::UiPaintQuad> firstQuads(firstPaint.begin(), firstPaint.end());
	const auto secondPaint = second.Paint(atlas);
	SWIM_REQUIRE_EQUAL(firstQuads.size(), 2u);
	SWIM_REQUIRE_EQUAL(secondPaint.size(), 1u);

	auto target = world.Target();
	RenderGraph graph;
	const auto color = graph.ImportTexture(*target, Rhi::ResourceState::ColorAttachment);
	graph.Export(color, Rhi::ResourceState::ColorAttachment);
	std::array<UiRenderFrame, 2> frames;
	frames[0].Paint = firstQuads;
	frames[0].Target = color;
	frames[0].Opacity = 1.0f;
	frames[1].Paint = secondPaint;
	frames[1].Target = color;
	frames[1].Opacity = 0.5f;
	SWIM_REQUIRE(renderer.RecordBatch(graph, frames, world.Program(), world.table->GetTable()).has_value());
	world.Run(graph);

	// One pass: one rendering scope, one draw per canvas, the second's instances after the first's.
	SWIM_CHECK_EQUAL(world.Commands("BeginRendering").size(), std::size_t(1));
	SWIM_CHECK_EQUAL(renderer.GetStats().Quads, 3u);
	SWIM_CHECK_EQUAL(renderer.GetLastQuads().size(), std::size_t(3));
	const auto draws = world.Commands("Draw");
	SWIM_REQUIRE_EQUAL(draws.size(), std::size_t(2));
	SWIM_CHECK(draws[0].DestinationOffset == 2u && draws[0].Size == 0u);
	SWIM_CHECK(draws[1].DestinationOffset == 1u && draws[1].Size == 2u);
	const auto pushes = world.Commands("PushConstants");
	SWIM_REQUIRE_EQUAL(pushes.size(), std::size_t(2));
	GpuUiDrawConstants a{};
	GpuUiDrawConstants b{};
	std::memcpy(&a, pushes[0].Data.data(), sizeof(a));
	std::memcpy(&b, pushes[1].Data.data(), sizeof(b));
	SWIM_CHECK_NEAR(a.Opacity, 1.0f, 1e-6f);
	SWIM_CHECK_NEAR(b.Opacity, 0.5f, 1e-6f);

	// Frames of one batch share the target; only the first may clear.
	auto other = world.Target();
	RenderGraph invalid;
	const auto one = invalid.ImportTexture(*target, Rhi::ResourceState::ColorAttachment);
	const auto two = invalid.ImportTexture(*other, Rhi::ResourceState::ColorAttachment);
	frames[0].Target = one;
	frames[1].Target = two;
	SWIM_CHECK_THROWS(renderer.RecordBatch(invalid, frames, world.Program(), world.table->GetTable()), std::invalid_argument);
	frames[1].Target = one;
	frames[1].Clear = true;
	SWIM_CHECK_THROWS(renderer.RecordBatch(invalid, frames, world.Program(), world.table->GetTable()), std::invalid_argument);
}

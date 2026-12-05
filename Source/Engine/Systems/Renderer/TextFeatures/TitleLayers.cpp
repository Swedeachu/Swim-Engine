#include "Engine/Systems/Renderer/TextFeatures/TitleLayers.h"

#include <algorithm>
#include <cmath>
#include <fstream>
#include <iterator>
#include <span>

namespace Engine
{

	namespace
	{

		struct LayerConstants
		{
			std::uint32_t Rect[4];
			std::uint32_t Glyphs[4];
			float Inverse[4];
			float Origin[4];
			float Fill[4];
			float StrokeColor[4];
			float ShadowColor[4];
			float ShadowParams[4];
		};

		static_assert(sizeof(LayerConstants) == 128);

		struct GpuGlyph
		{
			float Quad[4];
			float Uv[4];
		};

		struct SizeConstants
		{
			std::uint32_t Size[4];
		};

		float Finite(float value, float fallback)
		{
			return std::isfinite(value) ? value : fallback;
		}

		float Channel(float value)
		{
			return std::clamp(Finite(value, 0.0f), 0.0f, 64.0f);
		}

	} // namespace

	TitleLayers::TitleLayers()
	{
		Swim::Text::GlyphAtlasDesc desc;
		desc.PageSize = AtlasSize;
		desc.MaxPages = 1;
		desc.EmSize = AtlasEmSize;
		desc.DistanceRange = AtlasRange;
		atlas = std::make_unique<Swim::Text::GlyphAtlas>(desc);
	}

	TitleLayers::~TitleLayers() = default;

	std::shared_ptr<const Swim::Text::FontFace> TitleLayers::LoadFont(const std::filesystem::path& path)
	{
		if (const auto found = fonts.find(path); found != fonts.end())
		{
			return found->second;
		}

		std::shared_ptr<const Swim::Text::FontFace> face;
		std::ifstream in(path, std::ios::binary);

		if (in)
		{
			const std::vector<char> chars((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());

			try
			{
				face = std::make_shared<const Swim::Text::FontFace>(std::as_bytes(std::span(chars)));
			}
			catch (const std::exception&)
			{
				face.reset();
			}
		}

		fonts[path] = face;
		return face;
	}

	void TitleLayers::Record(RenderFeatureContext& context)
	{
		const auto& view = context.View();
		auto* device = context.Device();

		if (Layers.empty() || view.Width == 0 || view.Height == 0 || !device)
		{
			return;
		}

		const float width = float(view.Width);
		const float height = float(view.Height);
		std::vector<GpuGlyph> glyphs;
		std::vector<LayerConstants> layers;

		for (const Layer& layer : Layers)
		{
			const auto font = layer.Font.empty() ? defaultFont : LoadFont(layer.Font);
			const float opacity = std::clamp(Finite(layer.Place.Opacity, 1.0f), 0.0f, 1.0f);

			if (!font || font->IsBitmap() || layer.Text.empty() || opacity <= 0.0f)
			{
				continue;
			}

			const float size = std::clamp(Finite(layer.Size, 0.08f), 0.001f, 4.0f) * height;
			Swim::Text::TitleLayoutDesc layoutDesc;
			layoutDesc.Size = size;
			layoutDesc.Tracking = Finite(layer.Tracking, 0.0f);
			layoutDesc.LineSpacing = Finite(layer.LineSpacing, 1.2f);
			layoutDesc.Align = layer.Align;
			const Swim::Text::TitleLayout layout = Swim::Text::LayOutTitle(*font, layer.Text, layoutDesc);

			// Layer space: pixels, y down, origin at the anchor point of the text's bounds.
			const float left = layout.Left;
			const float right = layout.Right;
			const float top = -layout.Top;
			const float bottom = -layout.Bottom;
			const float ax = left + Finite(layer.Place.AnchorX, 0.5f) * (right - left);
			const float ay = top + Finite(layer.Place.AnchorY, 0.5f) * (bottom - top);
			const auto first = static_cast<std::uint32_t>(glyphs.size());

			for (const Swim::Text::TitleGlyph& g : layout.Glyphs)
			{
				Swim::Text::AtlasGlyph a;

				try
				{
					a = atlas->Get(font, g.Glyph);
				}
				catch (const std::exception&)
				{
					continue; // The atlas is full: the glyph is left out.
				}

				if (a.Page != 0 || a.Width == 0)
				{
					continue;
				}

				GpuGlyph gpu{};
				const float x0 = g.X + a.Left * size;
				const float yTop = g.Y + a.Top * size;
				gpu.Quad[0] = x0 - ax;
				gpu.Quad[1] = -yTop - ay;
				gpu.Quad[2] = x0 + a.WidthEm * size - ax;
				gpu.Quad[3] = -(yTop - a.HeightEm * size) - ay;
				gpu.Uv[0] = float(a.X) / float(AtlasSize);
				gpu.Uv[1] = float(a.Y) / float(AtlasSize);
				gpu.Uv[2] = float(a.X + a.Width) / float(AtlasSize);
				gpu.Uv[3] = float(a.Y + a.Height) / float(AtlasSize);
				glyphs.push_back(gpu);
			}

			const auto count = static_cast<std::uint32_t>(glyphs.size()) - first;

			if (count == 0)
			{
				continue;
			}

			// Distances reach half the atlas range: strokes and softness stay inside it.
			const float reach = AtlasRange * size / AtlasEmSize;
			const float stroke = std::clamp(Finite(layer.Stroke, 0.0f) * size, 0.0f, reach * 0.4f);
			const Shadow& shadow = layer.DropShadow;
			const float shadowOpacity = std::clamp(Finite(shadow.Opacity, 0.0f), 0.0f, 1.0f);
			const float soft = std::clamp(Finite(shadow.Softness, 0.04f) * size, 0.0f, std::max(reach * 0.45f - stroke, 0.0f));
			const float angle = Finite(shadow.Angle, 135.0f) * 3.14159265f / 180.0f;
			const float distance = std::max(Finite(shadow.Distance, 0.0f), 0.0f) * size;
			const float sx0 = std::sin(angle) * distance;
			const float sy0 = -std::cos(angle) * distance;

			// Placement: screen = origin + R S local (clockwise rotation, y down).
			const auto scaleOf = [](float s)
			{
				s = Finite(s, 1.0f);
				return std::abs(s) < 1.0e-4f ? std::copysign(1.0e-4f, s) : s;
			};
			const float sx = scaleOf(Finite(layer.Place.Scale, 1.0f) * Finite(layer.Place.ScaleX, 1.0f));
			const float sy = scaleOf(Finite(layer.Place.Scale, 1.0f) * Finite(layer.Place.ScaleY, 1.0f));
			const float rotation = Finite(layer.Place.Rotation, 0.0f) * 3.14159265f / 180.0f;
			const float c = std::cos(rotation);
			const float s = std::sin(rotation);
			const float ox = width * (0.5f + Finite(layer.Place.X, 0.0f));
			const float oy = height * (0.5f + Finite(layer.Place.Y, 0.0f));

			// The screen rectangle: the text's bounds grown by everything drawn around it.
			const float grow = stroke + soft + 2.0f + reach * 0.5f;
			const float minX = std::min(left, left + sx0) - ax - grow;
			const float maxX = std::max(right, right + sx0) - ax + grow;
			const float minY = std::min(top, top + sy0) - ay - grow;
			const float maxY = std::max(bottom, bottom + sy0) - ay + grow;
			float x0 = 1.0e30f, y0 = 1.0e30f, x1 = -1.0e30f, y1 = -1.0e30f;

			for (const auto& [lx, ly] :
				{ std::pair{ minX, minY }, std::pair{ maxX, minY }, std::pair{ minX, maxY }, std::pair{ maxX, maxY } })
			{
				const float px = ox + c * sx * lx - s * sy * ly;
				const float py = oy + s * sx * lx + c * sy * ly;
				x0 = std::min(x0, px);
				y0 = std::min(y0, py);
				x1 = std::max(x1, px);
				y1 = std::max(y1, py);
			}

			const auto rx0 = static_cast<std::uint32_t>(std::clamp(std::floor(x0), 0.0f, width));
			const auto ry0 = static_cast<std::uint32_t>(std::clamp(std::floor(y0), 0.0f, height));
			const auto rx1 = static_cast<std::uint32_t>(std::clamp(std::ceil(x1), 0.0f, width));
			const auto ry1 = static_cast<std::uint32_t>(std::clamp(std::ceil(y1), 0.0f, height));

			if (rx1 <= rx0 || ry1 <= ry0)
			{
				glyphs.resize(first);
				continue;
			}

			LayerConstants k{};
			k.Rect[0] = rx0;
			k.Rect[1] = ry0;
			k.Rect[2] = rx1 - rx0;
			k.Rect[3] = ry1 - ry0;
			k.Glyphs[0] = first;
			k.Glyphs[1] = count;
			// local = S^-1 R^T (screen - origin).
			k.Inverse[0] = c / sx;
			k.Inverse[1] = s / sx;
			k.Inverse[2] = -s / sy;
			k.Inverse[3] = c / sy;
			k.Origin[0] = ox;
			k.Origin[1] = oy;
			k.Origin[2] = reach;
			k.Origin[3] = std::min(std::abs(sx), std::abs(sy));
			k.Fill[0] = Channel(layer.Color[0]);
			k.Fill[1] = Channel(layer.Color[1]);
			k.Fill[2] = Channel(layer.Color[2]);
			k.Fill[3] = opacity;
			k.StrokeColor[0] = Channel(layer.StrokeColor[0]);
			k.StrokeColor[1] = Channel(layer.StrokeColor[1]);
			k.StrokeColor[2] = Channel(layer.StrokeColor[2]);
			k.StrokeColor[3] = stroke;
			k.ShadowColor[0] = Channel(shadow.Color[0]);
			k.ShadowColor[1] = Channel(shadow.Color[1]);
			k.ShadowColor[2] = Channel(shadow.Color[2]);
			k.ShadowColor[3] = shadowOpacity;
			k.ShadowParams[0] = sx0;
			k.ShadowParams[1] = sy0;
			k.ShadowParams[2] = soft;
			layers.push_back(k);
		}

		if (layers.empty() || atlas->GetPageCount() == 0)
		{
			return;
		}

		auto& graph = context.Graph();

		if (!atlasTexture)
		{
			Swim::Rhi::TextureDesc desc;
			desc.PixelFormat = Swim::Rhi::Format::RGBA8Unorm;
			desc.Usage = Swim::Rhi::TextureUsage::Sampled | Swim::Rhi::TextureUsage::Storage;
			desc.Extent = { AtlasSize, AtlasSize, 1 };
			desc.DebugName = "Title atlas";
			atlasTexture = device->CreateTexture(desc);
			atlasWritten = false;
			uploadedRevision = 0;
		}

		if (!atlasTexture)
		{
			return;
		}

		const auto atlasHandle =
			graph.ImportTexture(*atlasTexture, atlasWritten ? Swim::Rhi::ResourceState::ShaderRead : Swim::Rhi::ResourceState::Undefined);
		graph.Export(atlasHandle, Swim::Rhi::ResourceState::ShaderRead);
		const Swim::Text::AtlasPageView page = atlas->GetPage(0);

		if (!atlasWritten || page.Revision != uploadedRevision)
		{
			const Swim::Text::AtlasRowSpan rows =
				atlasWritten ? atlas->GetChangedRows(0, uploadedRevision) : Swim::Text::AtlasRowSpan{ 0, page.Size };

			if (rows.Height > 0)
			{
				std::vector<std::uint32_t> texels(std::size_t(rows.Height) * page.Size);

				for (std::uint32_t y = 0; y < rows.Height; ++y)
				{
					const std::uint8_t* row = page.Pixels.data() + (std::size_t(rows.Y) + y) * page.Size * 3;

					for (std::uint32_t x = 0; x < page.Size; ++x)
					{
						texels[std::size_t(y) * page.Size + x] =
							std::uint32_t(row[x * 3]) | (std::uint32_t(row[x * 3 + 1]) << 8) | (std::uint32_t(row[x * 3 + 2]) << 16);
					}
				}

				const auto upload =
					graph.CreateUpload(std::as_bytes(std::span(texels)), "Title atlas rows", Swim::Rhi::BufferUsage::Storage, 16, 4);
				SizeConstants size{ { page.Size, rows.Y, rows.Height, 0 } };
				// The first upload writes the whole page (nothing to keep yet: a read-write
				// binding would read the new texture before anything wrote it); later ones
				// change rows in place.
				auto pass = context.Compute("TitleLayersAtlas");
				pass.Buffer("Texels", upload);

				if (atlasWritten)
				{
					pass.ReadWriteStorage("Atlas", atlasHandle);
				}
				else
				{
					pass.Storage("Atlas", atlasHandle);
				}

				pass.Constants(size).Dispatch(page.Size, rows.Height);
			}

			graph.OnAbandoned(
				[this, written = atlasWritten, revision = uploadedRevision]
				{
					atlasWritten = written;
					uploadedRevision = revision;
				});
			atlasWritten = true;
			uploadedRevision = page.Revision;
		}

		const auto glyphBuffer =
			graph.CreateUpload(std::as_bytes(std::span(glyphs)), "Title glyphs", Swim::Rhi::BufferUsage::Storage, 16, sizeof(GpuGlyph));
		const auto output = context.CreateColorTarget("Titles");
		SizeConstants frame{ { view.Width, view.Height, 0, 0 } };
		context.Compute("TitleLayersCopy")
			.Texture("Color", context.Color())
			.Storage("Output", output)
			.Constants(frame)
			.Dispatch(view.Width, view.Height);

		for (const LayerConstants& k : layers)
		{
			context.Compute("TitleLayers")
				.Buffer("Glyphs", glyphBuffer)
				.Texture("Atlas", atlasHandle)
				.Sampler("LinearClamp")
				.ReadWriteStorage("Output", output)
				.Constants(k)
				.Dispatch(k.Rect[2], k.Rect[3]);
		}

		context.SetColor(output);
	}

} // namespace Engine

#include "Engine/Systems/Text/FontFace.h"
#include "Engine/Systems/Text/Internal/BitmapFace.h"

#include <ft2build.h>
#include FT_FREETYPE_H
#include FT_OUTLINE_H
#include <hb.h>
#include <hb-ot.h>
#include <msdfgen.h>

#include <algorithm>
#include <cmath>
#include <exception>
#include <iterator>
#include <mutex>
#include <stdexcept>
#include <string>

namespace Swim::Text
{

	namespace
	{

		void ValidateSize(float size)
		{
			if (!std::isfinite(size) || size <= 0.0f || size > 16384.0f)
			{
				throw std::invalid_argument("Font size must be finite and in (0, 16384]");
			}
		}

		struct OutlineBuilder
		{
			msdfgen::Shape Shape;
			msdfgen::Point2 Start;
			msdfgen::Point2 Current;
			double Scale = 1.0;
			std::exception_ptr Error;

			msdfgen::Point2 Point(const FT_Vector* point) const { return { point->x * Scale, point->y * Scale }; }

			void Close()
			{
				if (!Shape.contours.empty() && Current != Start)
				{
					Shape.contours.back().addEdge(msdfgen::EdgeHolder(Current, Start));
				}
			}

			// Exceptions must not unwind through FreeType's C callbacks.
			template <typename Function> int Apply(Function&& function) noexcept
			{
				try
				{
					function();
					return 0;
				}
				catch (...)
				{
					Error = std::current_exception();
					return 1;
				}
			}
		};

		// FreeType outline -> msdfgen shape (lines, conics, cubics), scaled from
		// 26.6 font units, normalized and oriented.
		msdfgen::Shape BuildShape(FT_Outline& outline, double scale)
		{
			OutlineBuilder builder;
			builder.Scale = scale;
			FT_Outline_Funcs callbacks{};
			callbacks.move_to = [](const FT_Vector* to, void* user)
			{
				auto& b = *static_cast<OutlineBuilder*>(user);
				return b.Apply(
					[&]
					{
						b.Close();
						b.Shape.addContour();
						b.Current = b.Start = b.Point(to);
					});
			};
			callbacks.line_to = [](const FT_Vector* to, void* user)
			{
				auto& b = *static_cast<OutlineBuilder*>(user);
				return b.Apply(
					[&]
					{
						// Zero-length lines have no direction; msdfgen turns them into artifacts.
						if (b.Point(to) != b.Current)
						{
							b.Shape.contours.back().addEdge(msdfgen::EdgeHolder(b.Current, b.Point(to)));
						}

						b.Current = b.Point(to);
					});
			};
			callbacks.conic_to = [](const FT_Vector* control, const FT_Vector* to, void* user)
			{
				auto& b = *static_cast<OutlineBuilder*>(user);
				return b.Apply(
					[&]
					{
						b.Shape.contours.back().addEdge(msdfgen::EdgeHolder(b.Current, b.Point(control), b.Point(to)));
						b.Current = b.Point(to);
					});
			};
			callbacks.cubic_to = [](const FT_Vector* first, const FT_Vector* second, const FT_Vector* to, void* user)
			{
				auto& b = *static_cast<OutlineBuilder*>(user);
				return b.Apply(
					[&]
					{
						b.Shape.contours.back().addEdge(msdfgen::EdgeHolder(b.Current, b.Point(first), b.Point(second), b.Point(to)));
						b.Current = b.Point(to);
					});
			};
			const int error = FT_Outline_Decompose(&outline, &callbacks, &builder);

			if (builder.Error)
			{
				std::rethrow_exception(builder.Error);
			}

			if (error != 0)
			{
				throw std::runtime_error("Unable to decompose glyph outline");
			}

			builder.Close();
			// Fonts may carry point-only contours (anchor or phantom points left by subsetting
			// or hinting tools): they have no area and no edges, and an empty contour in the
			// overlap-aware combiner produces streaks in the distance field.
			std::erase_if(builder.Shape.contours,
				[](const msdfgen::Contour& contour)
				{
					return contour.edges.empty();
				});
			builder.Shape.normalize();
			builder.Shape.orientContours();

			if (!builder.Shape.validate())
			{
				throw std::runtime_error("Invalid MSDF outline");
			}

			return std::move(builder.Shape);
		}

		// msdfgen's bottom-up float bitmap -> top-down RGB8 UNORM distances.
		std::vector<std::uint8_t> EncodeTopDown(const msdfgen::Bitmap<float, 3>& bitmap, std::uint32_t width, std::uint32_t height)
		{
			std::vector<std::uint8_t> pixels(static_cast<std::size_t>(width) * height * 3);

			for (std::uint32_t y = 0; y < height; ++y)
			{
				for (std::uint32_t x = 0; x < width; ++x)
				{
					const float* sample = bitmap(static_cast<int>(x), static_cast<int>(height - y - 1));

					for (std::uint32_t c = 0; c < 3; ++c)
					{
						if (!std::isfinite(sample[c]))
						{
							throw std::runtime_error("MSDF generation produced a non-finite distance");
						}

						pixels[(static_cast<std::size_t>(y) * width + x) * 3 + c] =
							static_cast<std::uint8_t>(std::lround(std::clamp(sample[c], 0.0f, 1.0f) * 255.0f));
					}
				}
			}

			return pixels;
		}

	} // namespace

	struct FontFace::Impl
	{
		std::vector<std::byte> Bytes;
		FT_Library Library = nullptr;
		FT_Face Face = nullptr;
		hb_font_t* Font = nullptr;
		mutable std::mutex Mutex;
		// Printable ASCII glyphs with their advances at size 1, for GetSubstituteGlyph.
		mutable std::once_flag SubstitutesOnce;
		mutable std::vector<std::pair<float, std::uint32_t>> Substitutes;

		~Impl()
		{
			if (Font)
			{
				hb_font_destroy(Font);
			}

			if (Face)
			{
				FT_Done_Face(Face);
			}

			if (Library)
			{
				FT_Done_FreeType(Library);
			}
		}
	};

	FontFace::FontFace(std::span<const std::byte> bytes, std::uint32_t faceIndex) : impl(std::make_unique<Impl>())
	{
		// Bound both FreeType's signed length and HarfBuzz's unsigned length.
		if (bytes.empty() || bytes.size() > 256u * 1024u * 1024u || faceIndex > 65535)
		{
			throw std::invalid_argument("Invalid font bytes or collection index");
		}

		impl->Bytes.assign(bytes.begin(), bytes.end());

		if (FT_Init_FreeType(&impl->Library) != 0 ||
			FT_New_Memory_Face(impl->Library, reinterpret_cast<const FT_Byte*>(impl->Bytes.data()),
				static_cast<FT_Long>(impl->Bytes.size()), static_cast<FT_Long>(faceIndex), &impl->Face) != 0)
		{
			throw std::invalid_argument("FreeType could not load the font face");
		}

		if (!FT_IS_SCALABLE(impl->Face) || !FT_IS_SFNT(impl->Face) || impl->Face->units_per_EM == 0 ||
			FT_Select_Charmap(impl->Face, FT_ENCODING_UNICODE) != 0)
		{
			throw std::invalid_argument("Text requires a scalable Unicode OpenType font");
		}

		hb_blob_t* blob = hb_blob_create(reinterpret_cast<const char*>(impl->Bytes.data()), static_cast<unsigned>(impl->Bytes.size()),
			HB_MEMORY_MODE_READONLY, nullptr, nullptr);
		hb_face_t* face = hb_face_create(blob, faceIndex);
		impl->Font = hb_font_create(face);
		hb_face_destroy(face);
		hb_blob_destroy(blob);
		hb_ot_font_set_funcs(impl->Font);
		hb_font_set_scale(impl->Font, impl->Face->units_per_EM, impl->Face->units_per_EM);
		hb_font_make_immutable(impl->Font);

		if (hb_face_get_glyph_count(hb_font_get_face(impl->Font)) == 0)
		{
			throw std::invalid_argument("HarfBuzz could not load the font face");
		}
	}

	FontFace::FontFace(BitmapFontDesc desc) : impl(std::make_unique<Impl>()), bitmap(std::make_unique<BitmapFace>(std::move(desc)))
	{
	}

	FontFace::~FontFace() = default;

	FontMetrics FontFace::GetMetrics(float size) const
	{
		ValidateSize(size);

		if (bitmap)
		{
			const float unit = bitmap->PixelUnits(size);
			return { bitmap->Desc.Ascent * unit, -bitmap->Desc.Descent * unit, bitmap->Desc.LineHeight * unit };
		}

		const float scale = size / impl->Face->units_per_EM;
		return { impl->Face->ascender * scale, impl->Face->descender * scale, impl->Face->height * scale };
	}

	std::uint32_t FontFace::GetGlyph(char32_t codePoint) const
	{
		if (bitmap)
		{
			return bitmap->Find(codePoint) ? std::uint32_t(codePoint) : 0u;
		}

		hb_codepoint_t glyph = 0;
		hb_font_get_nominal_glyph(impl->Font, static_cast<hb_codepoint_t>(codePoint), &glyph);
		return glyph;
	}

	ShapedRun FontFace::Shape(std::string_view utf8, float size, const ShapeOptions& options) const
	{
		if (bitmap)
		{
			ValidateSize(size);

			if (utf8.size() > 1024u * 1024u)
			{
				throw std::invalid_argument("Text run exceeds its limit");
			}

			return ShapeBitmap(*bitmap, utf8, size, options);
		}

		ShapedRun result;
		result.Metrics = GetMetrics(size);

		if (utf8.size() > 1024u * 1024u || options.Script.size() > 4 || options.Language.size() > 128)
		{
			throw std::invalid_argument("Text run or shaping properties exceed their limits");
		}

		if (options.Direction != TextDirection::Auto && options.Direction != TextDirection::LeftToRight &&
			options.Direction != TextDirection::RightToLeft)
		{
			throw std::invalid_argument("Invalid horizontal text direction");
		}

		std::unique_ptr<hb_buffer_t, decltype(&hb_buffer_destroy)> buffer(hb_buffer_create(), hb_buffer_destroy);
		hb_buffer_set_cluster_level(buffer.get(), HB_BUFFER_CLUSTER_LEVEL_MONOTONE_GRAPHEMES);
		hb_buffer_set_language(buffer.get(),
			hb_language_from_string(options.Language.empty() ? "und" : options.Language.data(),
				options.Language.empty() ? 3 : static_cast<int>(options.Language.size())));

		if (!options.Script.empty())
		{
			hb_buffer_set_script(buffer.get(), hb_script_from_string(options.Script.data(), static_cast<int>(options.Script.size())));
		}

		if (options.Direction != TextDirection::Auto)
		{
			hb_buffer_set_direction(buffer.get(), options.Direction == TextDirection::RightToLeft ? HB_DIRECTION_RTL : HB_DIRECTION_LTR);
		}

		hb_buffer_add_utf8(buffer.get(), utf8.empty() ? "" : utf8.data(), static_cast<int>(utf8.size()), 0, static_cast<int>(utf8.size()));
		hb_buffer_guess_segment_properties(buffer.get());
		const unsigned kerning = options.Kerning ? 1u : 0u;
		const unsigned ligatures = options.Ligatures ? 1u : 0u;
		const hb_feature_t features[] = {
			{ HB_TAG('k', 'e', 'r', 'n'), kerning, HB_FEATURE_GLOBAL_START, HB_FEATURE_GLOBAL_END },
			{ HB_TAG('l', 'i', 'g', 'a'), ligatures, HB_FEATURE_GLOBAL_START, HB_FEATURE_GLOBAL_END },
			{ HB_TAG('c', 'l', 'i', 'g'), ligatures, HB_FEATURE_GLOBAL_START, HB_FEATURE_GLOBAL_END },
		};
		hb_shape(impl->Font, buffer.get(), features, static_cast<unsigned>(std::size(features)));

		if (!hb_buffer_allocation_successful(buffer.get()))
		{
			throw std::bad_alloc();
		}

		result.Direction =
			hb_buffer_get_direction(buffer.get()) == HB_DIRECTION_RTL ? TextDirection::RightToLeft : TextDirection::LeftToRight;
		unsigned count = 0;
		const auto* glyphs = hb_buffer_get_glyph_infos(buffer.get(), &count);
		const auto* positions = hb_buffer_get_glyph_positions(buffer.get(), nullptr);
		const float scale = size / impl->Face->units_per_EM;
		result.Glyphs.reserve(count);

		for (unsigned i = 0; i < count; ++i)
		{
			result.Glyphs.push_back({ glyphs[i].codepoint, glyphs[i].cluster, positions[i].x_advance * scale,
				positions[i].y_advance * scale, positions[i].x_offset * scale, positions[i].y_offset * scale });
			result.AdvanceX += result.Glyphs.back().AdvanceX;
			result.MissingGlyphs += glyphs[i].codepoint == 0 ? 1u : 0u;
		}

		return result;
	}

	float FontFace::GetRenderSize(float size) const
	{
		return bitmap ? bitmap->PixelUnits(size) * bitmap->Desc.EmPixels : size;
	}

	FontStyleMetrics FontFace::GetStyleMetrics(float size) const
	{
		ValidateSize(size);
		FontStyleMetrics metrics;

		if (bitmap)
		{
			const auto& d = bitmap->Desc;
			const float unit = bitmap->PixelUnits(size);
			metrics.Pixel = unit;
			metrics.BoldOffset = d.BoldOffset * unit;
			metrics.ItalicShear = d.ItalicShear;
			metrics.UnderlineTop = d.UnderlineOffset * unit;
			metrics.StrikethroughTop = -d.StrikethroughOffset * unit;
			metrics.LineThickness = d.LineThickness * unit;
			return metrics;
		}

		const float scale = size / impl->Face->units_per_EM;
		metrics.Pixel = size / 16.0f;
		metrics.BoldOffset = metrics.Pixel;
		metrics.ItalicShear = 0.2f;
		metrics.LineThickness = std::max(impl->Face->underline_thickness * scale, size / 32.0f);
		metrics.UnderlineTop = -impl->Face->underline_position * scale - metrics.LineThickness * 0.5f;
		metrics.StrikethroughTop = -impl->Face->ascender * scale * 0.3f - metrics.LineThickness * 0.5f;
		return metrics;
	}

	std::uint32_t FontFace::GetSubstituteGlyph(std::uint32_t glyph, std::uint32_t random) const
	{
		std::call_once(impl->SubstitutesOnce,
			[&]
			{
				for (char32_t c = U'!'; c <= U'~'; ++c)
				{
					const std::uint32_t id = GetGlyph(c);

					if (id != 0)
					{
						const char text[2] = { static_cast<char>(c), 0 };
						const auto run = Shape(std::string_view(text, 1), 16.0f);

						if (run.Glyphs.size() == 1)
						{
							impl->Substitutes.emplace_back(run.Glyphs[0].AdvanceX, id);
						}
					}
				}

				std::sort(impl->Substitutes.begin(), impl->Substitutes.end());
			});
		float advance = -1.0f;

		for (const auto& [a, id] : impl->Substitutes)
		{
			if (id == glyph)
			{
				advance = a;
				break;
			}
		}

		if (advance < 0.0f)
		{
			return glyph;
		}

		const auto first = std::lower_bound(impl->Substitutes.begin(), impl->Substitutes.end(), std::pair<float, std::uint32_t>{ advance, 0u });
		const auto last = std::upper_bound(impl->Substitutes.begin(), impl->Substitutes.end(), std::pair<float, std::uint32_t>{ advance, ~0u });
		const auto count = static_cast<std::uint32_t>(last - first);
		return count > 0 ? (first + (random % count))->second : glyph;
	}

	FontFace::GlyphBitmap FontFace::RasterizeBitmap(std::uint32_t glyph, float& emWidth, float& emHeight, std::uint32_t maxDimension) const
	{
		GlyphBitmap result;
		const auto* found = bitmap->Find(char32_t(glyph));

		if (!found || !found->Source)
		{
			return result;
		}

		if (found->Width > maxDimension || found->Height > maxDimension)
		{
			throw std::length_error("Bitmap glyph exceeds the atlas page size");
		}

		const auto& page = *found->Source;
		result.Width = found->Width;
		result.Height = found->Height;
		const float em = bitmap->Desc.EmPixels;
		result.Left = 0.0f;
		result.Top = found->Top / em;
		emWidth = float(found->Width) * found->TexelScale / em;
		emHeight = float(found->Height) * found->TexelScale / em;
		result.Pixels.resize(std::size_t(result.Width) * result.Height * 4);

		for (std::uint32_t row = 0; row < result.Height; ++row)
		{
			std::copy_n(page.Rgba.data() + ((std::size_t(found->Y) + row) * page.Width + found->X) * 4, std::size_t(result.Width) * 4,
				result.Pixels.data() + std::size_t(row) * result.Width * 4);
		}

		return result;
	}

	std::vector<FontFace::GlyphContour> FontFace::GetOutline(std::uint32_t glyph, float tolerance) const
	{
		std::vector<GlyphContour> contours;

		if (bitmap)
		{
			return contours;
		}

		msdfgen::Shape shape;
		{
			std::lock_guard lock(impl->Mutex);

			if (glyph >= static_cast<std::uint32_t>(impl->Face->num_glyphs))
			{
				throw std::out_of_range("Glyph index is outside the font");
			}

			if (FT_Set_Char_Size(impl->Face, 0, impl->Face->units_per_EM * 64L, 72, 72) != 0 ||
				FT_Load_Glyph(impl->Face, glyph, FT_LOAD_NO_HINTING | FT_LOAD_NO_BITMAP) != 0 ||
				impl->Face->glyph->format != FT_GLYPH_FORMAT_OUTLINE)
			{
				throw std::runtime_error("Unable to load glyph outline");
			}

			if (impl->Face->glyph->outline.n_points == 0)
			{
				return contours;
			}

			shape = BuildShape(impl->Face->glyph->outline, 1.0 / (64.0 * impl->Face->units_per_EM));
		}

		const double step = std::max(static_cast<double>(tolerance), 1.0e-5);

		for (const msdfgen::Contour& contour : shape.contours)
		{
			GlyphContour points;

			for (const msdfgen::EdgeHolder& edge : contour.edges)
			{
				const msdfgen::EdgeSegment& segment = *edge;
				int pieces = 1;

				if (segment.type() != msdfgen::LinearSegment::EDGE_TYPE)
				{
					// The chord error of a curve piece shrinks with the square of its count.
					const msdfgen::Point2 a = segment.point(0.0);
					const msdfgen::Point2 m = segment.point(0.5);
					const msdfgen::Point2 b = segment.point(1.0);
					const double bulge = (m - (a + b) * 0.5).length();
					pieces = std::clamp(static_cast<int>(std::ceil(std::sqrt(bulge / step))), 2, 32);
				}

				for (int i = 0; i < pieces; ++i)
				{
					const msdfgen::Point2 p = segment.point(static_cast<double>(i) / pieces);
					points.push_back({ static_cast<float>(p.x), static_cast<float>(p.y) });
				}
			}

			if (points.size() >= 3)
			{
				contours.push_back(std::move(points));
			}
		}

		// TrueType winds outer contours clockwise and CFF counter-clockwise: the total area
		// tells which, and reversing every contour gives counter-clockwise outers either way.
		double area = 0.0;

		for (const GlyphContour& contour : contours)
		{
			for (std::size_t i = 0, j = contour.size() - 1; i < contour.size(); j = i++)
			{
				area += static_cast<double>(contour[j][0]) * contour[i][1] - static_cast<double>(contour[i][0]) * contour[j][1];
			}
		}

		if (area < 0.0)
		{
			for (GlyphContour& contour : contours)
			{
				std::reverse(contour.begin(), contour.end());
			}
		}

		return contours;
	}

	FontFace::GlyphBitmap FontFace::Rasterize(std::uint32_t glyph, float emSize, float range, std::uint32_t maxDimension) const
	{
		if (bitmap)
		{
			throw std::logic_error("Bitmap faces have no distance fields");
		}

		GlyphBitmap result;
		msdfgen::Shape shape;
		{
			// FreeType's glyph slot is per face: only outline extraction is serialized.
			// Distance-field generation below runs concurrently (GlyphAtlas::Prewarm).
			std::lock_guard lock(impl->Mutex);

			if (glyph >= static_cast<std::uint32_t>(impl->Face->num_glyphs))
			{
				throw std::out_of_range("Glyph index is outside the font");
			}

			// Size at units-per-em without hinting also preserves fractional coordinates
			// in variable fonts, unlike FT_LOAD_NO_SCALE's integer font units.
			if (FT_Set_Char_Size(impl->Face, 0, impl->Face->units_per_EM * 64L, 72, 72) != 0 ||
				FT_Load_Glyph(impl->Face, glyph, FT_LOAD_NO_HINTING | FT_LOAD_NO_BITMAP) != 0 ||
				impl->Face->glyph->format != FT_GLYPH_FORMAT_OUTLINE)
			{
				throw std::runtime_error("Unable to load glyph outline");
			}

			if (impl->Face->glyph->outline.n_points == 0)
			{
				return result; // Spaces advance but consume no atlas texels.
			}

			shape = BuildShape(impl->Face->glyph->outline, static_cast<double>(emSize) / (64.0 * impl->Face->units_per_EM));
		}
		const auto bounds = shape.getBounds();
		const double padding = std::ceil(range * 0.5) + 1.0;
		const double left = std::floor(bounds.l - padding);
		const double bottom = std::floor(bounds.b - padding);
		const double right = std::ceil(bounds.r + padding);
		const double top = std::ceil(bounds.t + padding);

		if (!std::isfinite(left + bottom + right + top) || right <= left || top <= bottom || right - left > maxDimension ||
			top - bottom > maxDimension)
		{
			throw std::length_error("Glyph exceeds the atlas page size");
		}

		result.Width = static_cast<std::uint32_t>(right - left);
		result.Height = static_cast<std::uint32_t>(top - bottom);
		result.Left = static_cast<float>(left);
		result.Top = static_cast<float>(top);
		msdfgen::edgeColoringSimple(shape, 3.0);
		msdfgen::Bitmap<float, 3> bitmap(static_cast<int>(result.Width), static_cast<int>(result.Height));
		const msdfgen::SDFTransformation transformation(
			msdfgen::Projection(msdfgen::Vector2(1.0), msdfgen::Vector2(-left, -bottom)), msdfgen::DistanceMapping(msdfgen::Range(range)));
		msdfgen::generateMSDF(bitmap, shape, transformation);

		// A round shape without a corner (some fonts' full stop) can leave channels without a
		// distance. Three equal ones are the plain distance field.
		const float* values = bitmap(0, 0);

		if (!std::all_of(values, values + static_cast<std::size_t>(result.Width) * result.Height * 3, [](float value) { return std::isfinite(value); }))
		{
			msdfgen::Bitmap<float, 1> plain(static_cast<int>(result.Width), static_cast<int>(result.Height));
			msdfgen::generateSDF(plain, shape, transformation);

			for (int y = 0; y < bitmap.height(); ++y)
			{
				for (int x = 0; x < bitmap.width(); ++x)
				{
					std::fill_n(bitmap(x, y), 3, *plain(x, y));
				}
			}
		}

		result.Pixels = EncodeTopDown(bitmap, result.Width, result.Height);
		return result;
	}

} // namespace Swim::Text

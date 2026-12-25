#include "Tools/Bake/Kit.h"

#include "Engine/Systems/Text/FontFace.h"
#include "GameFiles.h"
#include "Sim/Teams.h"

#include <glm/gtc/constants.hpp>
#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <mutex>
#include <span>

namespace SuperStrikers::Grounds
{

	namespace
	{
		float Fade(float t) { return t * t * (3.0f - 2.0f * t); }
	} // namespace

	float TileFbm(float u, float v, int period, int octaves, std::uint32_t seed)
	{
		float value = 0.0f;
		float amplitude = 0.5f;
		float total = 0.0f;

		for (int o = 0; o < octaves; ++o)
		{
			const float x = u * static_cast<float>(period);
			const float y = v * static_cast<float>(period);
			const float fx = std::floor(x);
			const float fy = std::floor(y);
			const auto at = [&](int dx, int dy)
			{
				const int ix = ((static_cast<int>(fx) + dx) % period + period) % period;
				const int iy = ((static_cast<int>(fy) + dy) % period + period) % period;
				return Hash(ix, iy, seed + static_cast<std::uint32_t>(o) * 131u);
			};
			const float sx = Fade(x - fx);
			const float sy = Fade(y - fy);
			value += amplitude * glm::mix(glm::mix(at(0, 0), at(1, 0), sx), glm::mix(at(0, 1), at(1, 1), sx), sy);
			total += amplitude;
			amplitude *= 0.5f;
			period *= 2;
		}

		return value / total;
	}

	glm::vec3 Srgb(const glm::vec3& linear) { return glm::pow(glm::max(linear, glm::vec3(0.0f)), glm::vec3(1.0f / 2.2f)); }

	// --- Swatches ---------------------------------------------------------------------------

	PreparedMaterial MakeProps(const std::string& name, float dirt)
	{
		using Engine::Procedural::Grain;
		std::vector<Engine::Procedural::SwatchPaint> s(PropCount);
		const auto set = [&](Prop what, const glm::vec3& color, float rough, float metal, Grain grain) { s[static_cast<std::size_t>(what)] = { color, rough, metal, glm::vec3(0.0f), grain, 0.0f }; };
		set(Steel, { 0.44f, 0.46f, 0.48f }, 0.5f, 0.8f, Grain::Metal);
		set(SteelDark, { 0.17f, 0.18f, 0.2f }, 0.58f, 0.6f, Grain::Metal);
		set(SteelBright, { 0.72f, 0.73f, 0.74f }, 0.32f, 0.95f, Grain::Metal);
		set(Rust, { 0.52f, 0.42f, 0.36f }, 0.9f, 0.3f, Grain::Rust);
		set(RustDark, { 0.32f, 0.25f, 0.22f }, 0.92f, 0.25f, Grain::Rust);
		set(Concrete, { 0.53f, 0.51f, 0.48f }, 0.88f, 0.0f, Grain::Concrete);
		set(ConcreteDark, { 0.3f, 0.29f, 0.285f }, 0.9f, 0.0f, Grain::Concrete);
		set(Yellow, { 0.8f, 0.58f, 0.08f }, 0.5f, 0.1f, Grain::Paint);
		set(Red, { 0.62f, 0.12f, 0.09f }, 0.5f, 0.1f, Grain::Paint);
		set(Blue, { 0.12f, 0.27f, 0.5f }, 0.5f, 0.1f, Grain::Paint);
		set(Teal, { 0.1f, 0.42f, 0.42f }, 0.5f, 0.1f, Grain::Paint);
		set(Green, { 0.18f, 0.38f, 0.2f }, 0.55f, 0.1f, Grain::Paint);
		set(Orange, { 0.82f, 0.34f, 0.08f }, 0.5f, 0.1f, Grain::Paint);
		set(White, { 0.8f, 0.79f, 0.76f }, 0.5f, 0.05f, Grain::Paint);
		set(Cream, { 0.72f, 0.66f, 0.52f }, 0.6f, 0.0f, Grain::Paint);
		set(Black, { 0.075f, 0.075f, 0.08f }, 0.55f, 0.1f, Grain::Paint);
		set(Rubber, { 0.05f, 0.05f, 0.05f }, 0.92f, 0.0f, Grain::Rubber);
		set(Wood, { 0.5f, 0.36f, 0.22f }, 0.85f, 0.0f, Grain::Wood);
		set(WoodDark, { 0.27f, 0.19f, 0.13f }, 0.88f, 0.0f, Grain::Wood);
		set(Glass, { 0.08f, 0.11f, 0.14f }, 0.08f, 0.1f, Grain::Glass);
		set(Chrome, { 0.8f, 0.81f, 0.82f }, 0.15f, 1.0f, Grain::Chrome);
		set(Canvas, { 0.35f, 0.36f, 0.3f }, 0.95f, 0.0f, Grain::Plain);
		set(Tarp, { 0.1f, 0.26f, 0.42f }, 0.6f, 0.0f, Grain::Plastic);
		set(GoalWhite, { 0.93f, 0.93f, 0.9f }, 0.35f, 0.0f, Grain::Plain);
		set(Plastic, { 0.55f, 0.55f, 0.53f }, 0.55f, 0.0f, Grain::Plastic);
		set(PlasticDark, { 0.12f, 0.12f, 0.13f }, 0.5f, 0.0f, Grain::Plastic);
		set(Beige, { 0.62f, 0.56f, 0.44f }, 0.6f, 0.0f, Grain::Plastic);
		set(Slag, { 0.14f, 0.12f, 0.115f }, 0.92f, 0.05f, Grain::Rock);
		set(Brick, { 0.4f, 0.21f, 0.15f }, 0.9f, 0.0f, Grain::Concrete);
		set(Skin, { 0.66f, 0.46f, 0.35f }, 0.6f, 0.0f, Grain::Plain);
		set(Cloth, { 0.25f, 0.24f, 0.26f }, 0.95f, 0.0f, Grain::Plain);
		const Engine::Procedural::PaletteImages images = Engine::Procedural::MakePaletteImages(1024, s, dirt, 77u);
		MaterialSpec spec;
		spec.Name = name;
		spec.Color = &images.Color;
		spec.Surface = &images.Surface;
		spec.Cells = Engine::Procedural::PaletteGrid;
		spec.Metallic = 1.0f;
		spec.Roughness = 1.0f;
		return Engine::Procedural::PrepareMaterial(spec);
	}

	PreparedMaterial MakeGlows(const std::string& name)
	{
		using Engine::Procedural::Grain;
		std::vector<Engine::Procedural::SwatchPaint> s(GlowCount);
		const auto set = [&](Prop what, const glm::vec3& color) { s[static_cast<std::size_t>(what)] = { color * 0.4f, 0.3f, 0.0f, color, Grain::Plain, 0.0f }; };
		set(GlowWhite, { 0.95f, 0.97f, 1.0f });
		set(GlowWarm, { 1.0f, 0.78f, 0.5f });
		set(GlowSodium, { 1.0f, 0.6f, 0.22f });
		set(GlowRed, { 1.0f, 0.12f, 0.08f });
		set(GlowGreen, { 0.2f, 1.0f, 0.35f });
		set(GlowBlue, { 0.2f, 0.4f, 1.0f });
		set(GlowCyan, { 0.15f, 0.92f, 1.0f });
		set(GlowPink, { 1.0f, 0.18f, 0.66f });
		set(GlowYellow, { 1.0f, 0.86f, 0.2f });
		set(GlowViolet, { 0.62f, 0.26f, 1.0f });
		set(GlowEmber, { 0.95f, 0.3f, 0.06f });
		set(GlowMolten, { 1.0f, 0.62f, 0.2f });
		set(GlowWindow, { 0.78f, 0.6f, 0.36f });
		const Engine::Procedural::PaletteImages images = Engine::Procedural::MakePaletteImages(512, s, 0.0f, 5u);
		MaterialSpec spec;
		spec.Name = name;
		spec.Color = &images.Color;
		spec.Surface = &images.Surface;
		spec.Emissive = &images.Emissive;
		spec.EmissiveFactor = glm::vec3(7.0f);
		spec.Cells = Engine::Procedural::PaletteGrid;
		spec.Metallic = 1.0f;
		spec.Roughness = 1.0f;
		return Engine::Procedural::PrepareMaterial(spec);
	}

	PreparedMaterial FromPicture(const std::string& name, const TextureImage& color, float relief, float roughness, float variation, const glm::vec3& tint)
	{
		const TextureImage normal = Engine::Procedural::MakeNormalFromColor(color, relief);
		const TextureImage surface = Engine::Procedural::MakeSurfaceFromColor(color, roughness, variation, false, 9u);
		MaterialSpec spec;
		spec.Name = name;
		spec.Color = &color;
		spec.Normal = &normal;
		spec.Surface = &surface;
		spec.Tint = tint;
		spec.Metallic = 1.0f;
		spec.Roughness = 1.0f;
		return Engine::Procedural::PrepareMaterial(spec);
	}

	// --- Lettering --------------------------------------------------------------------------

	namespace
	{

		std::mutex assetLock;
		std::filesystem::path fontFolder;

		std::shared_ptr<const Swim::Text::FontFace> LoadFont(const std::filesystem::path& file)
		{
			std::ifstream stream(file, std::ios::binary);

			if (!stream)
			{
				return nullptr;
			}

			const std::vector<char> bytes((std::istreambuf_iterator<char>(stream)), std::istreambuf_iterator<char>());

			try
			{
				return std::make_shared<Swim::Text::FontFace>(std::as_bytes(std::span(bytes)));
			}
			catch (...)
			{
				return nullptr;
			}
		}

		std::filesystem::path SystemFonts()
		{
#ifdef _WIN32
			const char* windows = std::getenv("WINDIR");
			return std::filesystem::path(windows ? windows : "C:/Windows") / "Fonts";
#else
			return "/usr/share/fonts/truetype/msttcorefonts";
#endif
		}

		const Swim::Text::FontFace* FontOf(Type type)
		{
			static std::array<std::shared_ptr<const Swim::Text::FontFace>, 4> faces;
			static std::array<bool, 4> tried{};
			const std::lock_guard guard(assetLock);
			const auto k = static_cast<std::size_t>(type);

			if (!faces[k] && !tried[k])
			{
				constexpr std::array<std::array<const char*, 3>, 4> names{ { { "impact.ttf", "Impact.ttf", "ariblk.ttf" }, { "STENCIL.TTF", "stencil.ttf", "impact.ttf" },
					{ "ariblk.ttf", "Arial_Black.ttf", "arialbd.ttf" }, { "segoeprb.ttf", "Inkfree.ttf", "impact.ttf" } } };

				for (const char* name : names[k])
				{
					faces[k] = faces[k] ? faces[k] : LoadFont(SystemFonts() / name);
				}

				if (!faces[k] && !fontFolder.empty())
				{
					faces[k] = LoadFont(fontFolder / "DejaVuSans-Bold.ttf");
				}

				tried[k] = faces[k] || !fontFolder.empty();
			}

			return faces[k].get();
		}

	} // namespace

	void SetFontFolder(const std::filesystem::path& fonts)
	{
		{
			const std::lock_guard guard(assetLock);
			fontFolder = fonts;
		}

		Engine::Procedural::LoadTextureDetail(GetGameFiles(), "Assets/Textures/Surfaces");
	}

	Mask Letter(std::string_view text, float height, Type type, float lean, float stretch, float wobble, std::uint32_t seed, int pad)
	{
		Mask mask;
		const Swim::Text::FontFace* face = FontOf(type);

		if (!face || text.empty() || height < 2.0f)
		{
			return mask;
		}

		float capital = 0.7f;
		bool first = true;

		for (const auto& contour : face->GetOutline(face->GetGlyph(U'H')))
		{
			for (const auto& p : contour)
			{
				capital = first ? p[1] : std::max(capital, p[1]);
				first = false;
			}
		}

		const float size = height / std::max(capital, 0.3f);
		const auto run = face->Shape(text, size);
		struct Edge
		{
			glm::vec2 A;
			glm::vec2 B;
		};
		std::vector<Edge> edges;
		glm::vec2 lo(1e9f);
		glm::vec2 hi(-1e9f);
		float pen = 0.0f;
		int index = 0;

		for (const auto& glyph : run.Glyphs)
		{
			const float turn = wobble * (Hash(index, 1, seed) - 0.5f) * 0.4f;
			const float hop = wobble * (Hash(index, 2, seed) - 0.5f) * 0.28f * height;
			const float swell = 1.0f + wobble * (Hash(index, 3, seed) - 0.4f) * 0.35f;
			const float c = std::cos(turn) * swell;
			const float s = std::sin(turn) * swell;
			const float middle = glyph.AdvanceX * 0.5f;

			for (const auto& contour : face->GetOutline(glyph.Glyph))
			{
				std::vector<glm::vec2> points;

				for (const auto& p : contour)
				{
					const glm::vec2 q(p[0] * size - middle, p[1] * size - height * 0.5f);
					const glm::vec2 turned(q.x * c - q.y * s + middle, q.x * s + q.y * c + height * 0.5f + hop);
					const glm::vec2 at((pen + glyph.OffsetX + turned.x + turned.y * lean) * stretch, -turned.y - glyph.OffsetY);
					points.push_back(at);
					lo = glm::min(lo, at);
					hi = glm::max(hi, at);
				}

				for (std::size_t i = 0; i < points.size(); ++i)
				{
					edges.push_back({ points[i], points[(i + 1) % points.size()] });
				}
			}

			pen += glyph.AdvanceX * (1.0f - 0.08f * wobble);
			++index;
		}

		if (edges.empty())
		{
			return mask;
		}

		const glm::vec2 shift = glm::vec2(static_cast<float>(pad) + 1.0f) - lo;
		mask.Width = static_cast<int>(std::ceil(hi.x - lo.x)) + 2 * pad + 2;
		mask.Height = static_cast<int>(std::ceil(hi.y - lo.y)) + 2 * pad + 2;
		mask.Baseline = static_cast<int>(shift.y);
		mask.Cover.assign(static_cast<std::size_t>(mask.Width) * static_cast<std::size_t>(mask.Height), 0.0f);
		constexpr int Lines = 4;
		std::vector<std::pair<float, int>> crossings;

		for (int y = 0; y < mask.Height; ++y)
		{
			float* row = &mask.Cover[static_cast<std::size_t>(y) * static_cast<std::size_t>(mask.Width)];

			for (int k = 0; k < Lines; ++k)
			{
				const float at = static_cast<float>(y) + (static_cast<float>(k) + 0.5f) / Lines - shift.y;
				crossings.clear();

				for (const Edge& e : edges)
				{
					if ((e.A.y <= at) != (e.B.y <= at))
					{
						crossings.emplace_back(e.A.x + (e.B.x - e.A.x) * (at - e.A.y) / (e.B.y - e.A.y) + shift.x, e.A.y < e.B.y ? 1 : -1);
					}
				}

				std::sort(crossings.begin(), crossings.end());
				int winding = 0;

				for (std::size_t i = 0; i + 1 < crossings.size(); ++i)
				{
					winding += crossings[i].second;

					if (winding == 0)
					{
						continue;
					}

					const float from = std::max(crossings[i].first, 0.0f);
					const float to = std::min(crossings[i + 1].first, static_cast<float>(mask.Width));

					for (int x = static_cast<int>(from); x < mask.Width && static_cast<float>(x) < to; ++x)
					{
						row[x] += std::max(std::min(to, static_cast<float>(x) + 1.0f) - std::max(from, static_cast<float>(x)), 0.0f) / Lines;
					}
				}
			}
		}

		return mask;
	}

	std::vector<float> Spread(const Mask& mask)
	{
		const int w = mask.Width;
		const int h = mask.Height;
		std::vector<float> d(mask.Cover.size());

		for (std::size_t i = 0; i < d.size(); ++i)
		{
			d[i] = mask.Cover[i] > 0.0f ? std::max(0.5f - mask.Cover[i], 0.0f) : 1e6f;
		}

		// Two sweeps of a chamfer: near enough to a true distance for paint.
		const auto pull = [&](int x, int y, int dx, int dy, float step)
		{
			const int qx = x + dx;
			const int qy = y + dy;

			if (qx >= 0 && qy >= 0 && qx < w && qy < h)
			{
				float& here = d[static_cast<std::size_t>(y * w + x)];
				here = std::min(here, d[static_cast<std::size_t>(qy * w + qx)] + step);
			}
		};

		for (int y = 0; y < h; ++y)
		{
			for (int x = 0; x < w; ++x)
			{
				pull(x, y, -1, 0, 1.0f);
				pull(x, y, 0, -1, 1.0f);
				pull(x, y, -1, -1, 1.4142f);
				pull(x, y, 1, -1, 1.4142f);
				pull(x, y, -2, -1, 2.236f);
				pull(x, y, 2, -1, 2.236f);
				pull(x, y, -1, -2, 2.236f);
				pull(x, y, 1, -2, 2.236f);
			}
		}

		for (int y = h - 1; y >= 0; --y)
		{
			for (int x = w - 1; x >= 0; --x)
			{
				pull(x, y, 1, 0, 1.0f);
				pull(x, y, 0, 1, 1.0f);
				pull(x, y, 1, 1, 1.4142f);
				pull(x, y, -1, 1, 1.4142f);
				pull(x, y, 2, 1, 2.236f);
				pull(x, y, -2, 1, 2.236f);
				pull(x, y, 1, 2, 2.236f);
				pull(x, y, -1, 2, 2.236f);
			}
		}

		return d;
	}

	// --- Paint ------------------------------------------------------------------------------

	Picture::Picture(int w, int h, const glm::vec3& color, float alpha) : width(w), height(h), clip(0, 0, w, h), pixels(static_cast<std::size_t>(w) * static_cast<std::size_t>(h), color), alphas(pixels.size(), alpha) {}

	void Picture::Clip(int x, int y, int w, int h) { clip = { std::max(x, 0), std::max(y, 0), std::min(x + w, width), std::min(y + h, height) }; }

	void Picture::Blend(int x, int y, const glm::vec3& color, float amount)
	{
		if (amount <= 0.0f || x < clip.x || y < clip.y || x >= clip.z || y >= clip.w)
		{
			return;
		}

		const std::size_t i = Index(x, y);
		const float a = std::min(amount, 1.0f);
		pixels[i] = alphas[i] <= 0.0f ? color : glm::mix(pixels[i], color, a);
		alphas[i] = std::max(alphas[i], a);
	}

	void Picture::Rect(float x, float y, float w, float h, const glm::vec3& color, float amount, float soft)
	{
		for (int py = static_cast<int>(std::floor(y - soft)); py <= static_cast<int>(y + h + soft); ++py)
		{
			for (int px = static_cast<int>(std::floor(x - soft)); px <= static_cast<int>(x + w + soft); ++px)
			{
				const float dx = std::min(static_cast<float>(px) + 0.5f - x, x + w - static_cast<float>(px) - 0.5f);
				const float dy = std::min(static_cast<float>(py) + 0.5f - y, y + h - static_cast<float>(py) - 0.5f);
				Blend(px, py, color, amount * glm::clamp(std::min(dx, dy) / (2.0f * soft) + 0.5f, 0.0f, 1.0f));
			}
		}
	}

	void Picture::Disc(const glm::vec2& c, float radius, const glm::vec3& color, float amount, float soft)
	{
		for (int y = static_cast<int>(c.y - radius - soft); y <= static_cast<int>(c.y + radius + soft); ++y)
		{
			for (int x = static_cast<int>(c.x - radius - soft); x <= static_cast<int>(c.x + radius + soft); ++x)
			{
				const float d = glm::length(glm::vec2(static_cast<float>(x) + 0.5f, static_cast<float>(y) + 0.5f) - c);
				Blend(x, y, color, amount * glm::clamp((radius - d) / (2.0f * soft) + 0.5f, 0.0f, 1.0f));
			}
		}
	}

	void Picture::Ring(const glm::vec2& c, float radius, float ring, const glm::vec3& color, float amount)
	{
		const float reach = radius + ring;

		for (int y = static_cast<int>(c.y - reach); y <= static_cast<int>(c.y + reach); ++y)
		{
			for (int x = static_cast<int>(c.x - reach); x <= static_cast<int>(c.x + reach); ++x)
			{
				const float d = std::abs(glm::length(glm::vec2(static_cast<float>(x) + 0.5f, static_cast<float>(y) + 0.5f) - c) - radius);
				Blend(x, y, color, amount * glm::clamp(ring * 0.5f - d + 0.5f, 0.0f, 1.0f));
			}
		}
	}

	void Picture::Line(const glm::vec2& a, const glm::vec2& b, float w, const glm::vec3& color, float amount)
	{
		const glm::vec2 lo = glm::min(a, b) - w;
		const glm::vec2 hi = glm::max(a, b) + w;
		const glm::vec2 ab = b - a;
		const float l2 = std::max(glm::dot(ab, ab), 1e-4f);

		for (int y = static_cast<int>(lo.y); y <= static_cast<int>(hi.y); ++y)
		{
			for (int x = static_cast<int>(lo.x); x <= static_cast<int>(hi.x); ++x)
			{
				const glm::vec2 p(static_cast<float>(x) + 0.5f, static_cast<float>(y) + 0.5f);
				const float t = glm::clamp(glm::dot(p - a, ab) / l2, 0.0f, 1.0f);
				Blend(x, y, color, amount * glm::clamp(w * 0.5f - glm::length(p - a - ab * t) + 0.5f, 0.0f, 1.0f));
			}
		}
	}

	void Picture::Polygon(const std::vector<glm::vec2>& points, const glm::vec3& color, float amount)
	{
		glm::vec2 lo(1e9f);
		glm::vec2 hi(-1e9f);

		for (const auto& p : points)
		{
			lo = glm::min(lo, p);
			hi = glm::max(hi, p);
		}

		for (int y = static_cast<int>(lo.y); y <= static_cast<int>(hi.y); ++y)
		{
			for (int x = static_cast<int>(lo.x); x <= static_cast<int>(hi.x); ++x)
			{
				int hits = 0;

				for (int k = 0; k < 9; ++k)
				{
					const glm::vec2 p(static_cast<float>(x) + (static_cast<float>(k % 3) + 0.5f) / 3.0f, static_cast<float>(y) + (static_cast<float>(k / 3) + 0.5f) / 3.0f);
					bool in = false;

					for (std::size_t i = 0, j = points.size() - 1; i < points.size(); j = i++)
					{
						const auto& a = points[i];
						const auto& b = points[j];

						if ((a.y > p.y) != (b.y > p.y) && p.x < (b.x - a.x) * (p.y - a.y) / (b.y - a.y) + a.x)
						{
							in = !in;
						}
					}

					hits += in ? 1 : 0;
				}

				Blend(x, y, color, amount * static_cast<float>(hits) / 9.0f);
			}
		}
	}

	void Picture::Stripes(float x, float y, float w, float h, float pitch, float lean, const glm::vec3& a, const glm::vec3& b)
	{
		for (int py = static_cast<int>(y); py < static_cast<int>(y + h); ++py)
		{
			for (int px = static_cast<int>(x); px < static_cast<int>(x + w); ++px)
			{
				const float t = glm::fract((static_cast<float>(px) + static_cast<float>(py) * lean) / pitch);
				const float edge = std::min({ t, std::abs(t - 0.5f), 1.0f - t }) * pitch;
				const glm::vec3& c = t < 0.5f ? a : b;
				Blend(px, py, glm::mix((a + b) * 0.5f, c, std::min(edge + 0.5f, 1.0f)), 1.0f);
			}
		}
	}

	void Picture::Text(std::string_view text, const glm::vec2& at, float size, float maxWidth, Type type, const glm::vec3& color, float lean, const glm::vec3* outline, float outlineWidth)
	{
		const int pad = static_cast<int>(std::ceil(outlineWidth)) + 2;
		Mask mask = Letter(text, size, type, lean, 1.0f, 0.0f, 1u, pad);

		if (mask.Width - 2 * pad > maxWidth)
		{
			mask = Letter(text, size, type, lean, maxWidth / static_cast<float>(mask.Width - 2 * pad), 0.0f, 1u, pad);
		}

		if (mask.Width == 0)
		{
			return;
		}

		const std::vector<float> away = outline ? Spread(mask) : std::vector<float>();
		const int x0 = static_cast<int>(at.x - static_cast<float>(mask.Width) * 0.5f);
		const int y0 = static_cast<int>(at.y + size * 0.5f) - mask.Baseline;

		for (int y = 0; y < mask.Height; ++y)
		{
			for (int x = 0; x < mask.Width; ++x)
			{
				if (outline)
				{
					Blend(x0 + x, y0 + y, *outline, glm::clamp(outlineWidth - away[static_cast<std::size_t>(y * mask.Width + x)] + 0.5f, 0.0f, 1.0f));
				}

				Blend(x0 + x, y0 + y, color, mask.At(x, y));
			}
		}
	}

	void Picture::Graffiti(std::string_view text, const glm::vec2& at, float size, float maxWidth, const glm::vec3& top, const glm::vec3& bottom, const glm::vec3& outline, const glm::vec3& halo, std::uint32_t seed)
	{
		const float line = size * 0.075f;
		const int pad = static_cast<int>(size * 0.34f) + 3;
		const float lean = 0.12f;
		Mask mask = Letter(text, size, Type::Wide, lean, 0.88f, 1.0f, seed, pad);

		if (mask.Width - 2 * pad > maxWidth)
		{
			mask = Letter(text, size, Type::Wide, lean, 0.88f * maxWidth / static_cast<float>(mask.Width - 2 * pad), 1.0f, seed, pad);
		}

		if (mask.Width == 0)
		{
			return;
		}

		const std::vector<float> away = Spread(mask);
		const int x0 = static_cast<int>(at.x - static_cast<float>(mask.Width) * 0.5f);
		const int y0 = static_cast<int>(at.y + size * 0.5f) - mask.Baseline;
		const auto far = [&](int x, int y) { return x < 0 || y < 0 || x >= mask.Width || y >= mask.Height ? 1e6f : away[static_cast<std::size_t>(y * mask.Width + x)]; };
		const int drop = static_cast<int>(line * 1.3f);

		// The cloud of paint behind it, with an edge that breathes.
		for (int y = 0; y < mask.Height; ++y)
		{
			for (int x = 0; x < mask.Width; ++x)
			{
				const float ragged = (Fbm(static_cast<float>(x0 + x) / size * 5.0f, static_cast<float>(y0 + y) / size * 5.0f, 3, seed) - 0.5f) * size * 0.16f;
				Blend(x0 + x, y0 + y, halo, 0.92f * glm::clamp((size * 0.2f + ragged - far(x, y)) / (size * 0.05f), 0.0f, 1.0f));
			}
		}

		// The outline, thick, with a block shadow down to the left.
		for (int y = 0; y < mask.Height; ++y)
		{
			for (int x = 0; x < mask.Width; ++x)
			{
				float d = far(x, y);

				for (int k = 1; k <= 4; ++k)
				{
					d = std::min(d, far(x + drop * k / 4, y - drop * k / 4) + 0.3f);
				}

				Blend(x0 + x, y0 + y, outline, glm::clamp(line - d + 0.5f, 0.0f, 1.0f));
			}
		}

		// The letters: a fade, a band of bubbles, a shine along the top.
		for (int y = 0; y < mask.Height; ++y)
		{
			for (int x = 0; x < mask.Width; ++x)
			{
				const float cover = mask.At(x, y);

				if (cover <= 0.0f)
				{
					continue;
				}

				const float t = glm::clamp(static_cast<float>(mask.Baseline - y) / size, 0.0f, 1.0f);
				const float wave = 0.08f * std::sin(static_cast<float>(x) / size * 6.0f + static_cast<float>(seed));
				glm::vec3 c = glm::mix(bottom, top, glm::smoothstep(0.25f, 0.75f, t + wave + 0.18f * (Noise(static_cast<float>(x) * 0.6f, static_cast<float>(y) * 0.6f, seed) - 0.5f)));
				const float shine = mask.At(x + static_cast<int>(line), y - static_cast<int>(line)) < 0.5f && t > 0.45f ? 1.0f : 0.0f;
				c = glm::mix(c, glm::vec3(1.0f), 0.75f * shine);
				Blend(x0 + x, y0 + y, c, cover);
			}
		}

		// Where too much was sprayed it ran.
		for (int k = 0; k < static_cast<int>(text.size()) + 2; ++k)
		{
			const int x = static_cast<int>(Hash(k, 11, seed) * static_cast<float>(mask.Width - 2 * pad)) + pad;
			const int y = mask.Baseline - static_cast<int>(Hash(k, 12, seed) * size * 0.15f);

			if (mask.At(x, y) < 0.5f)
			{
				continue;
			}

			const float length = size * (0.12f + 0.45f * Hash(k, 13, seed));
			const glm::vec2 from(static_cast<float>(x0 + x), static_cast<float>(y0 + y));
			Line(from, from + glm::vec2(0.0f, length), std::max(size * 0.02f, 1.5f), outline, 0.9f);
			Disc(from + glm::vec2(0.0f, length), std::max(size * 0.017f, 1.2f), outline, 0.9f);
		}
	}

	void Picture::Each(const std::function<void(int, int, glm::vec3&, float&)>& shade)
	{
		for (int y = clip.y; y < clip.w; ++y)
		{
			for (int x = clip.x; x < clip.z; ++x)
			{
				const std::size_t i = Index(x, y);
				shade(x, y, pixels[i], alphas[i]);
			}
		}
	}

	void Picture::Weather(float amount, const glm::vec3& under, std::uint32_t seed)
	{
		const float s = 256.0f;
		const glm::vec2 origin(static_cast<float>(clip.x), static_cast<float>(clip.y));
		const float h = static_cast<float>(clip.w - clip.y);
		Each(
			[&](int px, int py, glm::vec3& c, float&)
			{
				const float x = (static_cast<float>(px) - origin.x) / s;
				const float y = (static_cast<float>(py) - origin.y) / s;
				const float v = (static_cast<float>(py) - origin.y) / h;
				const float large = Fbm(x * 3.0f, y * 3.0f, 4, seed);
				const float chip = Fbm(x * 26.0f, y * 26.0f, 3, seed + 5u);
				const float run = Fbm(x * 34.0f, y * 2.2f, 3, seed + 9u);
				c *= 1.0f - amount * 0.3f * glm::smoothstep(0.42f, 0.75f, large);
				// Dirt washed down from the top edge, splashed up from the ground.
				c *= 1.0f - amount * 0.38f * glm::smoothstep(0.55f, 0.8f, run) * (1.0f - 0.55f * v);
				c = glm::mix(c, glm::vec3(0.16f, 0.14f, 0.12f), amount * 0.5f * glm::smoothstep(0.72f, 1.05f, v + 0.25f * (large - 0.5f)));
				const float bare = glm::smoothstep(0.7f - 0.05f * amount, 0.75f - 0.05f * amount, chip * 0.8f + large * 0.26f);
				c = glm::mix(c, under * (0.8f + 0.4f * Hash(px, py, seed)), bare * amount);
				c *= 0.96f + 0.08f * Hash(px, py, seed + 2u);
			});
	}

	TextureImage Picture::ToImage() const
	{
		TextureImage image(width, height);

		for (int y = 0; y < height; ++y)
		{
			for (int x = 0; x < width; ++x)
			{
				image.Set(x, y, pixels[Index(x, y)], alphas[Index(x, y)]);
			}
		}

		return image;
	}

	// --- Shapes -----------------------------------------------------------------------------

	glm::mat3 Yaw(float radians) { return glm::mat3(glm::rotate(glm::mat4(1.0f), radians, glm::vec3(0, 1, 0))); }

	void Tube(FlatMesh& mesh, const glm::vec3& a, const glm::vec3& b, float radius, int segments, int swatch, bool caps)
	{
		const glm::vec3 along = b - a;
		const float length = glm::length(along);

		if (length < 1e-4f)
		{
			return;
		}

		if (caps)
		{
			mesh.Cylinder((a + b) * 0.5f, along / length, radius, length * 0.5f, segments, swatch, swatch, true);
			return;
		}

		const glm::mat3 basis = Engine::Procedural::Basis(along, std::abs(along.y) < 0.9f * length ? glm::vec3(0, 1, 0) : glm::vec3(1, 0, 0));

		for (int i = 0; i < segments; ++i)
		{
			const float t0 = glm::two_pi<float>() * static_cast<float>(i) / static_cast<float>(segments);
			const float t1 = glm::two_pi<float>() * static_cast<float>(i + 1) / static_cast<float>(segments);
			const glm::vec3 d0 = basis[1] * std::cos(t0) + basis[2] * std::sin(t0);
			const glm::vec3 d1 = basis[1] * std::cos(t1) + basis[2] * std::sin(t1);
			mesh.QuadSmooth({ a + d0 * radius, a + d1 * radius, b + d1 * radius, b + d0 * radius }, { d0, d1, d1, d0 }, swatch);
		}
	}

	void Bar(FlatMesh& mesh, const glm::vec3& a, const glm::vec3& b, float half, int swatch)
	{
		const glm::vec3 along = b - a;
		const float length = glm::length(along);

		if (length > 1e-4f)
		{
			mesh.Box((a + b) * 0.5f, { length * 0.5f, half, half }, Engine::Procedural::Basis(along, std::abs(along.y) < 0.95f * length ? glm::vec3(0, 1, 0) : glm::vec3(1, 0, 0)), swatch);
		}
	}

	void Beam(FlatMesh& mesh, const glm::vec3& a, const glm::vec3& b, float width, float height, int swatch, const glm::vec3& up)
	{
		const glm::vec3 along = b - a;
		const float half = glm::length(along) * 0.5f;

		if (half < 1e-4f)
		{
			return;
		}

		const glm::mat3 basis = Engine::Procedural::Basis(along, up);
		const glm::vec3 middle = (a + b) * 0.5f;
		const float plate = std::min(width, height) * 0.09f;
		mesh.Box(middle + basis[1] * (height * 0.5f - plate), { half, plate, width * 0.5f }, basis, swatch);
		mesh.Box(middle - basis[1] * (height * 0.5f - plate), { half, plate, width * 0.5f }, basis, swatch);
		mesh.Box(middle, { half, height * 0.5f - 2.0f * plate, plate * 0.8f }, basis, swatch);
	}

	void Truss(FlatMesh& mesh, const glm::vec3& a, const glm::vec3& b, float half, float bay, float chord, int swatch, const glm::vec3& up)
	{
		const glm::vec3 along = b - a;
		const float length = glm::length(along);

		if (length < 1e-3f)
		{
			return;
		}

		const glm::mat3 basis = Engine::Procedural::Basis(along, up);
		const int bays = std::max(static_cast<int>(std::round(length / bay)), 1);
		const glm::vec3 corners[4] = { (basis[1] + basis[2]) * half, (basis[1] - basis[2]) * half, (-basis[1] - basis[2]) * half, (-basis[1] + basis[2]) * half };

		for (const auto& c : corners)
		{
			Bar(mesh, a + c, b + c, chord, swatch);
		}

		for (int i = 0; i <= bays; ++i)
		{
			const glm::vec3 here = a + along * (static_cast<float>(i) / static_cast<float>(bays));
			const glm::vec3 next = a + along * (static_cast<float>(i + 1) / static_cast<float>(bays));

			for (int k = 0; k < 4; ++k)
			{
				const glm::vec3& c = corners[k];
				const glm::vec3& d = corners[(k + 1) % 4];
				Bar(mesh, here + c, here + d, chord * 0.55f, swatch);

				if (i < bays)
				{
					Bar(mesh, here + (i % 2 ? c : d), next + (i % 2 ? d : c), chord * 0.55f, swatch);
				}
			}
		}
	}

	void Rail(FlatMesh& mesh, const glm::vec3& a, const glm::vec3& b, float height, float spacing, int swatch)
	{
		const glm::vec3 up(0.0f, height, 0.0f);
		Tube(mesh, a + up, b + up, 0.03f, 8, swatch);
		Tube(mesh, a + up * 0.52f, b + up * 0.52f, 0.02f, 6, swatch, false);
		const int posts = std::max(static_cast<int>(std::ceil(glm::length(b - a) / spacing)), 1);

		for (int i = 0; i <= posts; ++i)
		{
			const glm::vec3 at = glm::mix(a, b, static_cast<float>(i) / static_cast<float>(posts));
			Tube(mesh, at, at + up * 0.985f, 0.025f, 6, swatch, false);
		}
	}

	void Chain(FlatMesh& mesh, const glm::vec3& top, float length, float link, int swatch)
	{
		const int links = std::max(static_cast<int>(length / (link * 0.78f)), 1);

		for (int i = 0; i < links; ++i)
		{
			const glm::vec3 centre = top - glm::vec3(0.0f, (static_cast<float>(i) + 0.5f) * link * 0.78f, 0.0f);
			const glm::vec3 side = i % 2 ? glm::vec3(1, 0, 0) : glm::vec3(0, 0, 1);
			const glm::vec3 up(0.0f, link * 0.36f, 0.0f);
			const float r = link * 0.12f;
			const glm::vec3 s = side * link * 0.23f;
			Tube(mesh, centre - up + s, centre + up + s, r, 5, swatch, false);
			Tube(mesh, centre - up - s, centre + up - s, r, 5, swatch, false);
			Tube(mesh, centre + up + s * 1.3f, centre + up - s * 1.3f, r, 5, swatch);
			Tube(mesh, centre - up + s * 1.3f, centre - up - s * 1.3f, r, 5, swatch);
		}
	}

	void Rope(FlatMesh& mesh, const glm::vec3& a, const glm::vec3& b, float sag, float radius, int swatch, int pieces)
	{
		const auto at = [&](int i)
		{
			const float t = static_cast<float>(i) / static_cast<float>(pieces);
			return glm::mix(a, b, t) - glm::vec3(0.0f, sag * 4.0f * t * (1.0f - t), 0.0f);
		};

		for (int i = 0; i < pieces; ++i)
		{
			Tube(mesh, at(i), at(i + 1), radius, 5, swatch, false);
		}
	}

	void Drum(FlatMesh& mesh, const glm::vec3& base, int swatch, float yaw)
	{
		FlatMesh drum;
		const std::vector<glm::vec2> side = { { 0.0f, 0.02f }, { 0.27f, 0.02f }, { 0.29f, 0.0f }, { 0.29f, 0.04f }, { 0.28f, 0.06f }, { 0.28f, 0.27f }, { 0.295f, 0.29f }, { 0.28f, 0.31f }, { 0.28f, 0.56f },
			{ 0.295f, 0.58f }, { 0.28f, 0.6f }, { 0.28f, 0.83f }, { 0.295f, 0.86f }, { 0.27f, 0.88f }, { 0.265f, 0.85f }, { 0.0f, 0.85f } };
		drum.Lathe(side, 18, swatch);
		drum.SmoothNormals(35.0f);
		mesh.Append(drum, glm::translate(glm::mat4(1.0f), base) * glm::rotate(glm::mat4(1.0f), yaw, glm::vec3(0, 1, 0)));
	}

	void Sheet(UvMesh& mesh, const glm::vec3& centre, const glm::vec3& right, const glm::vec3& down, float halfRight, float halfDown, float tile)
	{
		const glm::vec3 r = right * halfRight;
		const glm::vec3 d = down * halfDown;
		const float u = 2.0f * halfRight / tile;
		const float v = 2.0f * halfDown / tile;
		// From the bottom left, counter-clockwise for who reads it.
		mesh.Quad(centre - r + d, centre + r + d, centre + r - d, centre - r - d, { 0.0f, v }, { u, v }, { u, 0.0f }, { 0.0f, 0.0f });
	}

	void Panel(UvMesh& mesh, const glm::vec3& centre, const glm::vec3& right, const glm::vec3& up, float halfRight, float halfUp, const glm::vec2& uvMin, const glm::vec2& uvMax)
	{
		const glm::vec3 r = right * halfRight;
		const glm::vec3 u = up * halfUp;
		mesh.Quad(centre - r - u, centre + r - u, centre + r + u, centre - r + u, { uvMin.x, uvMax.y }, uvMax, { uvMax.x, uvMin.y }, uvMin);
	}

	void Floor(UvMesh& mesh, float x0, float x1, float z0, float z1, float y, float tile, float most)
	{
		if (x1 - x0 < 1e-3f || z1 - z0 < 1e-3f)
		{
			return;
		}

		const int nx = std::max(static_cast<int>(std::ceil((x1 - x0) / most)), 1);
		const int nz = std::max(static_cast<int>(std::ceil((z1 - z0) / most)), 1);

		for (int i = 0; i < nx; ++i)
		{
			for (int k = 0; k < nz; ++k)
			{
				const float a = glm::mix(x0, x1, static_cast<float>(i) / static_cast<float>(nx));
				const float b = glm::mix(x0, x1, static_cast<float>(i + 1) / static_cast<float>(nx));
				const float c = glm::mix(z0, z1, static_cast<float>(k) / static_cast<float>(nz));
				const float d = glm::mix(z0, z1, static_cast<float>(k + 1) / static_cast<float>(nz));
				mesh.Quad({ a, y, d }, { b, y, d }, { b, y, c }, { a, y, c }, glm::vec2(a, d) / tile, glm::vec2(b, d) / tile, glm::vec2(b, c) / tile, glm::vec2(a, c) / tile);
			}
		}
	}

	void FloodBank(FlatMesh& frame, UvMesh& lamps, const Flood& flood)
	{
		const glm::vec3 ahead = glm::normalize(flood.Target - flood.Position);
		const glm::vec3 right = glm::normalize(glm::cross(ahead, glm::vec3(0, 1, 0)));
		const glm::vec3 up = glm::cross(right, ahead);
		const glm::mat3 basis(right, up, -ahead);
		const float w = flood.Panel.x;
		const float h = flood.Panel.y;
		const int columns = std::max(static_cast<int>(std::round(w / 0.42f)), 1);
		const int rows = std::max(static_cast<int>(std::round(h / 0.42f)), 1);
		// Behind the light itself, so that the bank does not stand in its own beam.
		const glm::vec3 back = flood.Position - ahead * 0.45f;

		for (const float side : { -1.0f, 1.0f })
		{
			Bar(frame, back + right * (side * (w + 0.06f)) - up * (h + 0.1f), back + right * (side * (w + 0.06f)) + up * (h + 0.1f), 0.06f, SteelDark);
		}

		for (int r = 0; r <= rows; ++r)
		{
			const glm::vec3 at = back + up * glm::mix(-h, h, static_cast<float>(r) / static_cast<float>(rows)) - ahead * 0.16f;
			Bar(frame, at - right * w, at + right * w, 0.045f, SteelDark);
		}

		for (int r = 0; r < rows; ++r)
		{
			for (int c = 0; c < columns; ++c)
			{
				const glm::vec3 at = back + right * (w * ((static_cast<float>(c) + 0.5f) / static_cast<float>(columns) * 2.0f - 1.0f)) + up * (h * ((static_cast<float>(r) + 0.5f) / static_cast<float>(rows) * 2.0f - 1.0f));
				const float radius = 0.94f * std::min(w / static_cast<float>(columns), h / static_cast<float>(rows));
				// A bowl, its glass set a little inside the rim.
				frame.Cone(at - ahead * 0.14f, ahead, radius * 0.55f, radius, 0.2f, 14, SteelDark);
				const glm::vec3 glass = at + ahead * 0.075f;

				for (int k = 0; k < 14; ++k)
				{
					const auto rim = [&](int i)
					{
						const float a = glm::two_pi<float>() * static_cast<float>(i) / 14.0f;
						return glass + (right * std::cos(a) + up * std::sin(a)) * radius * 0.9f;
					};
					const auto uv = [&](int i)
					{
						const float a = glm::two_pi<float>() * static_cast<float>(i) / 14.0f;
						return glm::vec2(0.5f) + 0.48f * glm::vec2(std::cos(a), -std::sin(a));
					};
					const glm::vec3 dome = glass + ahead * 0.05f;
					const glm::vec3 a = rim(k);
					const glm::vec3 b = rim(k + 1);
					const bool turned = glm::dot(glm::cross(a - dome, b - dome), ahead) < 0.0f;
					turned ? lamps.Tri({ dome, ahead, glm::vec2(0.5f) }, { b, ahead, uv(k + 1) }, { a, ahead, uv(k) }) : lamps.Tri({ dome, ahead, glm::vec2(0.5f) }, { a, ahead, uv(k) }, { b, ahead, uv(k + 1) });
				}
			}
		}
	}

	void NearTerrace(Ground& ground, const std::string& key, float from, float halfLength, int rows, float tile, float fill)
	{
		UvMesh& steps = ground.Uv(key + ":near");
		const float z0 = ground.Z() + from;
		const float depth = 0.95f;

		// Heads stay under the line from the lowest camera to the near touchline.
		for (int r = 0; r < rows; ++r)
		{
			const float z = z0 + static_cast<float>(r) * depth;
			const float top = std::max(NearLimit(ground.P, z) - 2.0f, 0.0f);
			const float before = r == 0 ? 0.0f : std::max(NearLimit(ground.P, z - depth) - 2.0f, 0.0f);

			if (top > before + 1e-3f)
			{
				// The riser faces the pitch: -z.
				Sheet(steps, { 0.0f, (top + before) * 0.5f, z }, { -1, 0, 0 }, { 0, -1, 0 }, halfLength, (top - before) * 0.5f, tile);
			}

			Floor(steps, -halfLength, halfLength, z, z + depth, std::max(top, 0.02f), tile); // Not in one plane with the ground.
			ground.Row({ -halfLength + 0.4f, top, z + 0.5f }, { halfLength - 0.4f, top, z + 0.5f }, { 0.0f, -1.0f }, fill);
		}

		const float back = z0 + static_cast<float>(rows) * depth;
		const float top = std::max(NearLimit(ground.P, back - depth) - 2.0f, 0.0f);
		Sheet(steps, { 0.0f, top * 0.5f, back }, { 1, 0, 0 }, { 0, -1, 0 }, halfLength, top * 0.5f, tile);

		for (const float side : { -1.0f, 1.0f })
		{
			for (int r = 0; r < rows; ++r)
			{
				const float z = z0 + (static_cast<float>(r) + 0.5f) * depth;
				const float h = std::max(NearLimit(ground.P, z - depth * 0.5f) - 2.0f, 0.0f);

				if (h > 1e-3f)
				{
					Sheet(steps, { side * halfLength, h * 0.5f, z }, { 0, 0, -side }, { 0, -1, 0 }, depth * 0.5f, h * 0.5f, tile);
				}
			}
		}

		Rail(ground.Flat("Props:near"), { -halfLength, 0.0f, z0 - 0.35f }, { halfLength, 0.0f, z0 - 0.35f }, 0.95f, 2.4f, Steel);
	}

	Ground BuildGround(int stadium, const Pitch& pitch)
	{
		Ground ground;
		ground.Stadium = std::clamp(stadium, 0, StadiumCount - 1);
		ground.P = pitch;
		ground.Seed = 4711u + static_cast<std::uint32_t>(stadium) * 977u;

		for (int k = 0; k < 29; ++k)
		{
			ground.Pick(1); // The boards were drawn from the same numbers once: the rest stays as it was.
		}

		const float dirt = stadium == 2 ? 0.35f : 0.75f;
		ground.Material("Props", [dirt](const std::string& name) { return MakeProps(name, dirt); });
		ground.Material("Glows", MakeGlows);
		ground.Material("Flood", [](const std::string& name) { return Engine::Procedural::PrepareColorMaterial(name, { 0.55f, 0.57f, 0.6f }, 0.0f, 0.15f, glm::vec3(0.0f)); });
		ground.NoShadow = { "Glows", "Flood" };
		ground.Snowy = { "Props" };

		switch (static_cast<StadiumId>(ground.Stadium))
		{
		case StadiumId::Scrapyard: BuildCrusher(ground); break;
		case StadiumId::Docks: BuildDocks(ground); break;
		case StadiumId::Rooftop: BuildRooftop(ground); break;
		case StadiumId::Foundry: BuildFoundry(ground); break;
		case StadiumId::Colosseum: BuildColosseum(ground); break;
		}

		// Light on the people: lamps hung over the netting, turned to the stands. Without them a
		// floodlit ground is a bright floor in a black hole.
		{
			const auto id = static_cast<StadiumId>(ground.Stadium);
			const glm::vec3 color = id == StadiumId::Foundry ? glm::vec3(1.0f, 0.68f, 0.4f) : id == StadiumId::Rooftop ? glm::vec3(0.78f, 0.82f, 1.0f) : id == StadiumId::Scrapyard ? glm::vec3(1.0f, 0.8f, 0.56f) : glm::vec3(0.95f, 0.93f, 0.9f);
			const float x = pitch.HalfLength;
			const float z = pitch.HalfWidth;
			const float strength = id == StadiumId::Colosseum ? 330.0f : 230.0f;
			const auto lamp = [&](const glm::vec3& at, const glm::vec3& toward, float share)
			{
				Lamp light;
				light.Position = at;
				light.Direction = glm::normalize(toward - at);
				light.Color = color;
				light.Intensity = strength * share;
				light.Range = 34.0f;
				light.Cone = 1.05f;
				light.NightOnly = true;
				ground.Lamps.push_back(light);
			};
			const int along = std::clamp(static_cast<int>(std::round(2.0f * (x + 4.0f) / 13.0f)), 2, 8);

			for (int k = 0; k < along; ++k)
			{
				const float at = (x + 4.0f) * ((2.0f * static_cast<float>(k) + 1.0f) / static_cast<float>(along) - 1.0f);
				lamp({ at, 11.0f, -z + 2.0f }, { at, 4.0f, -z - 11.0f }, 1.0f);
				lamp({ at, 9.0f, z + 1.0f }, { at, 1.5f, z + 15.0f }, 0.6f);
			}

			const int across = std::clamp(static_cast<int>(std::round(2.0f * z / 14.0f)), 1, 5);

			for (int k = 0; k < across; ++k)
			{
				const float at = z * ((2.0f * static_cast<float>(k) + 1.0f) / static_cast<float>(across) - 1.0f);

				for (const float side : { -1.0f, 1.0f })
				{
					lamp({ side * (x - 2.0f), 11.0f, at }, { side * (x + 13.0f), 3.0f, at }, 1.0f);
				}
			}
		}

		// What goes up when a side scores, in its colours: smoke in its half, paper from over both.
		for (const int side : { 0, 1 })
		{
			const float way = side == 0 ? -1.0f : 1.0f;

			for (const float share : { 0.25f, 0.7f })
			{
				ground.Fumes.push_back({ Fume::Confetti, { way * pitch.HalfLength * share, 8.5f, -pitch.HalfWidth - 6.5f }, { 0.0f, 0.75f, 0.7f }, 1.0f, glm::vec3(1.0f), 0.0f, side });
			}

			int found = 0;

			for (const FanRow& row : ground.Fans)
			{
				if (row.Facing.y > 0.9f && row.To.y > 1.5f && found < 2)
				{
					ground.Fumes.push_back({ Fume::Flare, { way * pitch.HalfLength * (found ? 0.8f : 0.38f), row.To.y + 2.1f, row.To.z }, { 0.1f, 1.0f, 0.2f }, 1.0f, glm::vec3(1.0f), 0.0f, side });
					++found;
				}
			}
		}

		return ground;
	}

} // namespace SuperStrikers::Grounds

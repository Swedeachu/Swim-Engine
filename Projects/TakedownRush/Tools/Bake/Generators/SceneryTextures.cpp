#include "Tools/Bake/Generators/SceneryTextures.h"

#include <glm/gtc/constants.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <random>
#include <string_view>

namespace TakedownRush
{

	namespace
	{

		struct Rng
		{
			std::mt19937 Gen;

			explicit Rng(std::uint32_t seed) : Gen(seed) {}

			float Range(float a, float b) { return std::uniform_real_distribution<float>(a, b)(Gen); }

			int Int(int a, int b) { return std::uniform_int_distribution<int>(a, b)(Gen); }
		};

		constexpr int CellSize = 512;

		// Paints into one cell of the atlas; nothing leaks into its neighbours.
		struct CellPainter
		{
			TextureImage& Image;
			int X;
			int Y;

			void Blend(int px, int py, const glm::vec3& color, float alpha)
			{
				if (px < 2 || py < 2 || px >= CellSize - 2 || py >= CellSize - 2 || alpha <= 0.0f)
				{
					return;
				}

				const std::size_t at = (static_cast<std::size_t>(Y + py) * static_cast<std::size_t>(Image.Width) + static_cast<std::size_t>(X + px)) * 4;
				const float was = static_cast<float>(Image.Pixels[at + 3]) / 255.0f;
				const float mix = was > 0.0f ? alpha : 1.0f;
				Image.Set(X + px, Y + py, glm::mix(Image.Get(X + px, Y + py), color, mix), std::max(was, alpha));
			}

			// A leaf: a lens along `angle` from its stem at `at`, lit along the rib.
			void Leaf(const glm::vec2& at, float angle, float length, float width, const glm::vec3& color)
			{
				const glm::vec2 dir(std::cos(angle), std::sin(angle));
				const glm::vec2 side(-dir.y, dir.x);
				const glm::vec2 end = at + dir * length;
				const glm::vec2 lo = glm::min(at, end) - width - 1.0f;
				const glm::vec2 hi = glm::max(at, end) + width + 1.0f;

				for (int y = static_cast<int>(lo.y); y <= static_cast<int>(hi.y); ++y)
				{
					for (int x = static_cast<int>(lo.x); x <= static_cast<int>(hi.x); ++x)
					{
						const glm::vec2 d = glm::vec2(static_cast<float>(x) + 0.5f, static_cast<float>(y) + 0.5f) - at;
						const float along = glm::dot(d, dir) / length;

						if (along <= 0.0f || along >= 1.0f)
						{
							continue;
						}

						const float half = width * 0.5f * std::pow(std::sin(std::pow(along, 0.8f) * glm::pi<float>()), 0.7f);
						const float across = glm::dot(d, side);
						const float cover = std::clamp(half - std::abs(across) + 0.5f, 0.0f, 1.0f);
						const float rib = 1.0f - glm::smoothstep(0.0f, 1.6f, std::abs(across));
						const float shade = 0.86f + 0.2f * (across > 0.0f ? 1.0f : 0.0f) + 0.16f * rib - 0.16f * (1.0f - along);
						Blend(x, y, color * shade, cover);
					}
				}
			}

			void Stroke(const glm::vec2& a, const glm::vec2& b, float widthA, float widthB, const glm::vec3& color)
			{
				const float w = std::max(widthA, widthB);
				const glm::vec2 lo = glm::min(a, b) - w - 1.0f;
				const glm::vec2 hi = glm::max(a, b) + w + 1.0f;
				const glm::vec2 ab = b - a;
				const float len2 = std::max(glm::dot(ab, ab), 1e-4f);

				for (int y = static_cast<int>(lo.y); y <= static_cast<int>(hi.y); ++y)
				{
					for (int x = static_cast<int>(lo.x); x <= static_cast<int>(hi.x); ++x)
					{
						const glm::vec2 p(static_cast<float>(x) + 0.5f, static_cast<float>(y) + 0.5f);
						const float t = std::clamp(glm::dot(p - a, ab) / len2, 0.0f, 1.0f);
						const float d = glm::length(p - (a + ab * t));
						Blend(x, y, color, std::clamp(glm::mix(widthA, widthB, t) * 0.5f - d + 0.5f, 0.0f, 1.0f));
					}
				}
			}
		};

		glm::vec3 Vary(Rng& rng, const glm::vec3& color, float depth)
		{
			const float tone = glm::mix(0.5f, 1.22f, depth) * rng.Range(0.86f, 1.14f);
			return glm::clamp(color * tone * glm::vec3(rng.Range(0.92f, 1.1f), 1.0f, rng.Range(0.85f, 1.05f)), glm::vec3(0.0f), glm::vec3(1.0f));
		}

		// Leaves spread over an ellipse, the shaded ones first.
		void Clump(CellPainter& c, Rng& rng, const glm::vec3& color, int count, const glm::vec2& centre, const glm::vec2& radius, float length, float width, const glm::vec3& twig)
		{
			for (int k = 0; k < 9; ++k)
			{
				const float a = rng.Range(0.0f, glm::two_pi<float>());
				const glm::vec2 tip = centre + glm::vec2(std::cos(a), std::sin(a)) * radius * rng.Range(0.55f, 0.9f);
				c.Stroke(centre + glm::vec2(0.0f, radius.y * 0.5f), tip, 5.0f, 1.5f, twig);
			}

			for (int k = 0; k < count; ++k)
			{
				const float depth = static_cast<float>(k) / static_cast<float>(count);
				const float a = rng.Range(0.0f, glm::two_pi<float>());
				const float r = std::sqrt(rng.Range(0.0f, 1.0f)) * (0.8f + 0.2f * std::sin(a * 5.0f + 1.0f));
				const glm::vec2 out(std::cos(a), std::sin(a));
				const glm::vec2 at = centre + out * radius * r;
				// Lit from above: the lower leaves sit in the crown's own shade.
				const float light = depth * (0.65f + 0.35f * (1.0f - (at.y - centre.y + radius.y) / (2.0f * radius.y)) * 1.4f);
				c.Leaf(at, a + rng.Range(-1.1f, 1.1f), length * rng.Range(0.7f, 1.2f), width * rng.Range(0.8f, 1.2f), Vary(rng, color, light));
			}
		}

		// Spectators, shoulder to shoulder: seen from the road at speed, so shapes and shades and no faces.
		void Crowd(CellPainter& c, Rng& rng, const glm::vec3& accent, float base, float beat)
		{
			const float metre = static_cast<float>(CellSize) / CrowdWidth;
			const glm::vec3 coats[] = { { 0.62f, 0.12f, 0.1f }, { 0.13f, 0.2f, 0.42f }, { 0.82f, 0.81f, 0.77f }, { 0.12f, 0.12f, 0.14f }, { 0.42f, 0.44f, 0.46f },
				{ 0.72f, 0.52f, 0.16f }, { 0.2f, 0.36f, 0.24f }, { 0.36f, 0.25f, 0.18f }, { 0.5f, 0.56f, 0.62f }, accent };
			const glm::vec3 skins[] = { { 0.86f, 0.66f, 0.54f }, { 0.72f, 0.5f, 0.37f }, { 0.5f, 0.33f, 0.24f }, { 0.34f, 0.22f, 0.16f } };
			const glm::vec3 hairs[] = { { 0.1f, 0.08f, 0.07f }, { 0.27f, 0.17f, 0.1f }, { 0.55f, 0.42f, 0.25f }, { 0.45f, 0.44f, 0.43f } };

			for (float x = 0.36f; x < CrowdWidth - 0.3f; x += rng.Range(0.52f, 0.66f))
			{
				if (rng.Range(0.0f, 1.0f) < 0.1f)
				{
					continue; // An empty seat.
				}

				const bool standing = rng.Range(0.0f, 1.0f) < 0.55f;
				const float own = rng.Range(0.0f, 1.0f); // Nobody keeps quite the same time.
				const float swing = std::sin((beat + own) * glm::two_pi<float>());
				const float hop = standing ? 0.13f * std::max(swing, 0.0f) : 0.02f * swing;
				const float up = (standing ? rng.Range(0.36f, 0.5f) : rng.Range(-0.05f, 0.06f)) + hop; // On their feet, or sat down.
				const glm::vec3 coat = coats[rng.Int(0, 9)] * rng.Range(0.8f, 1.12f);
				const glm::vec3 skin = skins[rng.Int(0, 3)] * rng.Range(0.92f, 1.06f);
				const glm::vec3 hair = rng.Range(0.0f, 1.0f) < 0.25f ? coats[rng.Int(0, 9)] : hairs[rng.Int(0, 3)];
				const auto at = [&](float dx, float dy) { return glm::vec2((x + dx) * metre, base - (dy + up) * metre); };
				const float lean = rng.Range(-0.05f, 0.05f) + 0.045f * swing;
				// Legs, down behind the row in front; the body in two shades; shoulders.
				c.Stroke(at(0.0f, 0.2f - up), at(0.0f, 0.25f), 0.34f * metre, 0.34f * metre, glm::vec3(0.12f, 0.13f, 0.17f) * rng.Range(0.7f, 1.6f));
				c.Stroke(at(0.0f, 0.2f), at(lean, 0.6f), 0.32f * metre, 0.4f * metre, coat * 0.78f);
				c.Stroke(at(-0.04f, 0.26f), at(lean - 0.04f, 0.62f), 0.22f * metre, 0.27f * metre, coat);

				for (const float side : { -1.0f, 1.0f })
				{
					const glm::vec2 shoulder = at(lean + side * 0.19f, 0.66f);
					const float pose = rng.Range(0.0f, 1.0f);
					const bool raised = standing && pose < 0.75f;
					const float wave = 0.15f * std::sin((beat + own + 0.2f * side) * glm::two_pi<float>());
					const glm::vec2 elbow = raised ? at(lean + side * 0.33f, 0.9f) : at(lean + side * 0.27f, 0.4f);
					const glm::vec2 hand = raised ? at(lean + side * rng.Range(0.16f, 0.36f) + wave, 1.2f) : at(lean + side * (0.09f + 0.5f * std::abs(wave)), 0.34f + 0.4f * std::abs(wave));
					c.Stroke(shoulder, elbow, 0.13f * metre, 0.11f * metre, coat * (side < 0.0f ? 1.0f : 0.72f));
					c.Stroke(elbow, hand, 0.1f * metre, 0.08f * metre, skin * (side < 0.0f ? 1.0f : 0.8f));
				}

				c.Stroke(at(lean, 0.68f), at(lean, 0.8f), 0.11f * metre, 0.1f * metre, skin * 0.7f);
				c.Stroke(at(lean, 0.86f), at(lean, 0.96f), 0.19f * metre, 0.2f * metre, skin);
				c.Stroke(at(lean + 0.05f, 0.86f), at(lean + 0.05f, 0.95f), 0.08f * metre, 0.09f * metre, skin * 0.78f);
				c.Stroke(at(lean - 0.05f, 1.02f), at(lean + 0.05f, 1.01f), 0.13f * metre, 0.14f * metre, hair);
			}
		}

	} // namespace

	SignRect CrowdCell(int strip)
	{
		const glm::vec2 size(2.0f / static_cast<float>(CrowdStrips), 0.5f);
		const glm::vec2 lo(static_cast<float>(strip / 2) * size.x, static_cast<float>(strip % 2) * size.y);
		return { lo + 0.0015f, lo + size - 0.0015f };
	}

	TextureImage MakeFoliageAtlas(const TrackTheme& theme, std::uint32_t seed)
	{
		TextureImage image(CellSize * FoliageColumns, CellSize * FoliageRows);
		glm::vec3 leaf(0.36f, 0.41f, 0.2f);
		glm::vec3 needle(0.2f, 0.28f, 0.17f);
		glm::vec3 grass(0.46f, 0.46f, 0.25f);

		switch (theme.Kind)
		{
		case Scenery::Tropical:
			leaf = { 0.32f, 0.44f, 0.17f };
			break;
		case Scenery::Italian:
			leaf = { 0.43f, 0.46f, 0.26f };
			grass = { 0.62f, 0.55f, 0.3f };
			break;
		case Scenery::Alpine:
			needle = { 0.19f, 0.28f, 0.2f };
			break;
		case Scenery::Forest:
			leaf = { 0.4f, 0.42f, 0.16f };
			break;
		case Scenery::Canyon:
		case Scenery::Refinery:
			leaf = { 0.44f, 0.43f, 0.26f };
			grass = { 0.63f, 0.53f, 0.33f };
			break;
		default:
			break;
		}

		// Crowns shade themselves: the leaves themselves are painted lighter than a crown looks.
		leaf *= 1.45f;
		needle *= 1.45f;
		const bool snowy = theme.Kind == Scenery::Alpine;
		const glm::vec3 twig(0.3f, 0.24f, 0.18f);
		const glm::vec3 fill[LeafCellCount] = { leaf, needle, { 0.38f, 0.45f, 0.2f }, needle * 1.1f, grass, { 0.88f, 0.62f, 0.68f }, leaf * 0.9f, { 0.58f, 0.49f, 0.32f } };

		for (int cell = 0; cell < LeafCellCount; ++cell)
		{
			CellPainter c{ image, (cell % FoliageColumns) * CellSize, (cell / FoliageColumns) * CellSize };
			Rng rng(seed * 131u + static_cast<std::uint32_t>(cell) * 7919u);

			// Clear, but coloured like its leaves: smaller mips must not fringe black.
			for (int y = 0; y < CellSize; ++y)
			{
				for (int x = 0; x < CellSize; ++x)
				{
					image.Set(c.X + x, c.Y + y, fill[cell] * 0.8f, 0.0f);
				}
			}

			const float s = static_cast<float>(CellSize);

			switch (cell)
			{
			case LeafClump:
				Clump(c, rng, fill[cell], 1700, { s * 0.5f, s * 0.5f }, { s * 0.44f, s * 0.44f }, 25.0f, 12.0f, twig);
				break;
			case LeafBlossom:
				Clump(c, rng, fill[cell], 900, { s * 0.5f, s * 0.5f }, { s * 0.43f, s * 0.42f }, 24.0f, 21.0f, twig);
				break;
			case LeafShrub:
				Clump(c, rng, fill[cell], 1300, { s * 0.5f, s * 0.6f }, { s * 0.46f, s * 0.4f }, 24.0f, 10.0f, twig);
				break;
			case LeafColumn:
				for (int k = 0; k < 1500; ++k)
				{
					const float v = rng.Range(0.02f, 0.97f);
					const float half = s * 0.36f * std::pow(std::sin(std::pow(v, 0.62f) * glm::pi<float>()), 0.55f);
					const float x = rng.Range(-1.0f, 1.0f);
					c.Leaf({ s * 0.5f + x * half, v * s + 12.0f }, -glm::half_pi<float>() + x * 0.5f + rng.Range(-0.3f, 0.3f), rng.Range(22.0f, 44.0f), 9.0f,
						Vary(rng, fill[cell], static_cast<float>(k) / 1500.0f * (1.0f - 0.35f * std::abs(x))));
				}
				break;
			case LeafBough:
			{
				const glm::vec2 root(s * 0.5f, s - 4.0f);
				const glm::vec2 tip(s * 0.5f, 26.0f);
				c.Stroke(root, tip, 9.0f, 2.0f, twig);

				for (int pass = 0; pass < 2; ++pass)
				{
					for (int k = 0; k < 21; ++k)
					{
						const float t = (static_cast<float>(k) + 0.4f * static_cast<float>(pass)) / 21.0f;
						const float side = (k + pass) % 2 == 0 ? 1.0f : -1.0f;
						const glm::vec2 at = glm::mix(root, tip, t * 0.97f);
						const float length = s * 0.46f * std::pow(1.0f - t, 0.75f) * rng.Range(0.5f, 1.08f) + 20.0f;
						const float angle = -glm::half_pi<float>() + side * rng.Range(0.85f, 1.1f);
						const glm::vec2 dir(std::cos(angle), std::sin(angle));
						c.Stroke(at, at + dir * length, 3.5f, 1.0f, twig);

						for (float d = 4.0f; d < length; d += 3.4f)
						{
							for (const float ns : { -1.0f, 1.0f })
							{
								c.Leaf(at + dir * d, angle + ns * rng.Range(0.45f, 0.85f), rng.Range(16.0f, 26.0f), 3.6f,
									snowy && rng.Range(0.0f, 1.0f) < 0.2f + 0.5f * static_cast<float>(pass) ? glm::vec3(rng.Range(0.78f, 0.95f)) * glm::vec3(0.94f, 0.97f, 1.0f)
																											: Vary(rng, fill[cell], 0.25f + 0.45f * static_cast<float>(pass) + 0.3f * d / length));
							}
						}
					}
				}
				break;
			}
			case LeafFrond:
			{
				const glm::vec2 root(s * 0.5f, s - 3.0f);
				const glm::vec2 tip(s * 0.5f, 14.0f);

				for (int k = 0; k < 96; ++k)
				{
					const float t = 0.08f + 0.9f * static_cast<float>(k) / 96.0f;
					const float length = s * 0.5f * std::pow(std::sin(std::pow(t, 0.6f) * glm::pi<float>() * 0.94f), 0.6f) + 12.0f;

					for (const float side : { -1.0f, 1.0f })
					{
						c.Leaf(glm::mix(root, tip, t), -glm::half_pi<float>() + side * glm::mix(1.15f, 0.42f, t) + rng.Range(-0.08f, 0.08f), length * rng.Range(0.85f, 1.0f), 11.0f,
							Vary(rng, fill[cell], rng.Range(0.4f, 0.95f)));
					}
				}

				c.Stroke(root, tip, 9.0f, 2.0f, glm::vec3(0.55f, 0.53f, 0.3f));
				break;
			}
			case LeafGrass:
			case LeafWeeds:
				for (int k = 0; k < (cell == LeafGrass ? 190 : 80); ++k)
				{
					const float x = s * 0.5f + rng.Range(-0.36f, 0.36f) * s;
					const float h = s * rng.Range(0.35f, 0.95f) * (1.0f - 0.5f * std::abs(x / s - 0.5f));
					const float bend = rng.Range(-0.32f, 0.32f) + (x / s - 0.5f) * 0.6f;
					glm::vec2 a(x, s - 2.0f);
					const glm::vec3 color = Vary(rng, fill[cell], static_cast<float>(k) / 190.0f + 0.2f);

					for (int i = 0; i < 6; ++i)
					{
						const float t0 = static_cast<float>(i) / 6.0f;
						const float t1 = static_cast<float>(i + 1) / 6.0f;
						const glm::vec2 b(x + bend * t1 * t1 * h, s - 2.0f - h * t1 * (1.0f - 0.12f * t1));
						c.Stroke(a, b, 7.0f * (1.0f - t0) + 1.0f, 7.0f * (1.0f - t1) + 1.0f, color * (0.65f + 0.45f * t1));
						a = b;
					}

					if (cell == LeafWeeds)
					{
						for (int i = 0; i < 9; ++i)
						{
							c.Leaf(a + glm::vec2(rng.Range(-7.0f, 7.0f), rng.Range(-4.0f, 30.0f)), rng.Range(-2.4f, -0.7f), 13.0f, 6.0f, color * 1.15f);
						}
					}
				}
				break;
			default:
				break;
			}
		}

		return image;
	}

	namespace
	{

		// A 5 x 7 capital alphabet: rows top to bottom, five bits each.
		const std::uint8_t* Glyph(char c)
		{
			static const std::uint8_t letters[26][7] = { { 14, 17, 17, 31, 17, 17, 17 }, { 30, 17, 17, 30, 17, 17, 30 }, { 14, 17, 16, 16, 16, 17, 14 }, { 30, 17, 17, 17, 17, 17, 30 },
				{ 31, 16, 16, 30, 16, 16, 31 }, { 31, 16, 16, 30, 16, 16, 16 }, { 14, 17, 16, 23, 17, 17, 14 }, { 17, 17, 17, 31, 17, 17, 17 }, { 14, 4, 4, 4, 4, 4, 14 },
				{ 7, 2, 2, 2, 2, 18, 12 }, { 17, 18, 20, 24, 20, 18, 17 }, { 16, 16, 16, 16, 16, 16, 31 }, { 17, 27, 21, 21, 17, 17, 17 }, { 17, 25, 21, 19, 17, 17, 17 },
				{ 14, 17, 17, 17, 17, 17, 14 }, { 30, 17, 17, 30, 16, 16, 16 }, { 14, 17, 17, 17, 21, 18, 13 }, { 30, 17, 17, 30, 20, 18, 17 }, { 15, 16, 16, 14, 1, 1, 30 },
				{ 31, 4, 4, 4, 4, 4, 4 }, { 17, 17, 17, 17, 17, 17, 14 }, { 17, 17, 17, 17, 17, 10, 4 }, { 17, 17, 17, 21, 21, 21, 10 }, { 17, 17, 10, 4, 10, 17, 17 },
				{ 17, 17, 10, 4, 4, 4, 4 }, { 31, 1, 2, 4, 8, 16, 31 } };
			static const std::uint8_t digits[10][7] = { { 14, 17, 19, 21, 25, 17, 14 }, { 4, 12, 4, 4, 4, 4, 14 }, { 14, 17, 1, 2, 4, 8, 31 }, { 31, 2, 4, 2, 1, 17, 14 },
				{ 2, 6, 10, 18, 31, 2, 2 }, { 31, 16, 30, 1, 1, 17, 14 }, { 6, 8, 16, 30, 17, 17, 14 }, { 31, 1, 2, 4, 8, 8, 8 }, { 14, 17, 17, 14, 17, 17, 14 },
				{ 14, 17, 17, 15, 1, 2, 12 } };

			if (c >= 'A' && c <= 'Z')
			{
				return letters[c - 'A'];
			}

			if (c >= '0' && c <= '9')
			{
				return digits[c - '0'];
			}

			return nullptr;
		}

		// How much of the letter covers a point (x 0..5, y 0..7): the grid read smoothly and cut, so
		// the strokes come out round-cornered and heavy at any size.
		float GlyphInk(const std::uint8_t* glyph, float x, float y, float soft)
		{
			const auto bit = [&](int gx, int gy)
			{
				return gx >= 0 && gx < 5 && gy >= 0 && gy < 7 && (glyph[gy] >> (4 - gx) & 1) ? 1.0f : 0.0f;
			};
			const float fx = x - 0.5f;
			const float fy = y - 0.5f;
			const int ix = static_cast<int>(std::floor(fx));
			const int iy = static_cast<int>(std::floor(fy));
			const float tx = fx - static_cast<float>(ix);
			const float ty = fy - static_cast<float>(iy);
			const float v = glm::mix(glm::mix(bit(ix, iy), bit(ix + 1, iy), tx), glm::mix(bit(ix, iy + 1), bit(ix + 1, iy + 1), tx), ty);
			return glm::smoothstep(0.42f - soft, 0.42f + soft, v);
		}

		struct Panel
		{
			TextureImage& Image;
			int X, Y, W, H;

			template <typename F> void Each(F&& f)
			{
				for (int y = 0; y < H; ++y)
				{
					for (int x = 0; x < W; ++x)
					{
						const glm::vec2 uv((static_cast<float>(x) + 0.5f) / static_cast<float>(W), (static_cast<float>(y) + 0.5f) / static_cast<float>(H));
						Image.Set(X + x, Y + y, f(uv, Image.Get(X + x, Y + y)));
					}
				}
			}

			// `text` in capitals, its left edge and top in 0..1 of the panel, `height` of the panel's
			// height; `lean` slants it. Returns its right edge.
			float Text(std::string_view text, float left, float top, float height, const glm::vec3& color, float lean = 0.0f, float stretch = 1.0f)
			{
				const float cell = height * static_cast<float>(H) / 7.0f;
				const float advance = cell * 6.0f * stretch;
				const float x0 = left * static_cast<float>(W);
				const float y0 = top * static_cast<float>(H);
				const float soft = std::clamp(0.8f / cell, 0.02f, 0.4f);

				for (std::size_t k = 0; k < text.size(); ++k)
				{
					const std::uint8_t* glyph = Glyph(text[k]);

					if (!glyph)
					{
						continue;
					}

					const float gx = x0 + advance * static_cast<float>(k);

					for (int y = 0; y < static_cast<int>(cell * 7.0f); ++y)
					{
						const float shift = lean * (7.0f - static_cast<float>(y) / cell) * cell;

						for (int x = 0; x < static_cast<int>(advance + std::abs(lean) * cell * 7.0f); ++x)
						{
							const float ink = GlyphInk(glyph, (static_cast<float>(x) - shift) / (cell * stretch), static_cast<float>(y) / cell, soft);
							const int px = static_cast<int>(gx) + x;
							const int py = static_cast<int>(y0) + y;

							if (ink > 0.0f && px >= 0 && py >= 0 && px < W && py < H)
							{
								Image.Set(X + px, Y + py, glm::mix(Image.Get(X + px, Y + py), color, ink));
							}
						}
					}
				}

				return (x0 + advance * static_cast<float>(text.size())) / static_cast<float>(W);
			}

			// The same, drawn narrower where it would pass `right`.
			void Fit(std::string_view text, float left, float right, float top, float height, const glm::vec3& color, float lean = 0.0f)
			{
				const float slant = std::abs(lean) * height * static_cast<float>(H) / static_cast<float>(W);
				const float wide = static_cast<float>(text.size()) * 6.0f / 7.0f * height * static_cast<float>(H) / static_cast<float>(W);
				Text(text, left, top, height, color, lean, std::min(1.0f, (right - left - slant) / wide));
			}
		};

		float TextWidth(std::string_view text, float height, float stretch = 1.0f)
		{
			return static_cast<float>(text.size()) * 6.0f / 7.0f * height * 0.5f * stretch; // Panels are 2:1.
		}

		float Noise(float x, float y)
		{
			return glm::fract(std::sin(std::floor(x) * 127.1f + std::floor(y) * 311.7f) * 43758.5453f);
		}

		// A low coupe side on, for the car advert: 0..1 inside.
		float CoupeShape(const glm::vec2& p)
		{
			const float x = p.x;
			const float roof = x > 0.28f && x < 0.8f ? 0.62f - 0.27f * std::pow(std::sin((x - 0.28f) / 0.52f * glm::pi<float>()), 0.65f) : 0.62f;
			const float deck = 0.62f - 0.07f * std::sin(std::clamp(x, 0.0f, 1.0f) * glm::pi<float>());
			const bool body = x > 0.02f && x < 0.98f && p.y > std::min(roof, deck) && p.y < 0.84f;
			const bool arch = glm::length(p - glm::vec2(0.2f, 0.84f)) < 0.105f || glm::length(p - glm::vec2(0.8f, 0.84f)) < 0.105f;
			return body && !arch ? 1.0f : 0.0f;
		}

	} // namespace

	SignRect SignCell(int cell)
	{
		// Two columns of 1024 x 512 panels, eight rows. Kept off the edges so mips never bleed.
		const glm::vec2 size(0.5f, 1.0f / 8.0f);
		const glm::vec2 lo = glm::vec2(static_cast<float>(cell % 2), static_cast<float>(cell / 2)) * size;
		const glm::vec2 inset(0.003f, 0.002f);
		return { lo + inset, lo + size - inset };
	}

	TextureImage MakeSignAtlas(const TrackTheme& theme, std::uint32_t seed)
	{
		TextureImage image(2048, 4096);
		const glm::vec3 white(0.93f, 0.91f, 0.85f);
		const glm::vec3 black(0.05f, 0.05f, 0.055f);
		const auto panel = [&](int cell)
		{
			return Panel{ image, (cell % 2) * 1024, (cell / 2) * 512, 1024, 512 };
		};

		{
			// Tyres: black, a fat tread arc, yellow type.
			Panel p = panel(0);
			p.Each(
				[&](const glm::vec2& uv, const glm::vec3&)
				{
					const glm::vec2 d = (uv - glm::vec2(0.9f, 0.66f)) * glm::vec2(2.0f, 1.0f);
					const float r = glm::length(d) * 1.25f;
					const float a = std::atan2(d.y, d.x);
					glm::vec3 c = glm::mix(glm::vec3(0.93f, 0.7f, 0.06f), glm::vec3(0.82f, 0.5f, 0.03f), uv.y);

					if (r < 0.66f)
					{
						c = glm::vec3(0.07f);

						if (r > 0.52f && std::fmod(std::abs(a * 9.0f + (r > 0.59f ? 0.5f : 0.0f)), 1.0f) < 0.24f)
						{
							c = glm::vec3(0.2f);
						}

						if (r < 0.36f)
						{
							c = std::fmod(std::abs(a / glm::two_pi<float>() * 5.0f + 5.0f), 1.0f) < 0.42f || r < 0.09f || r > 0.32f ? glm::vec3(0.62f) : glm::vec3(0.12f);
						}
					}

					return c;
				});
			p.Fit("GRIPMAX", 0.05f, 0.64f, 0.18f, 0.25f, black, 0.18f);
			p.Fit("HOLD ON TIGHT", 0.055f, 0.61f, 0.6f, 0.11f, black);
		}
		{
			// Cola: a red field with a swoosh.
			Panel p = panel(1);
			p.Each(
				[&](const glm::vec2& uv, const glm::vec3&)
				{
					const float wave = 0.7f + 0.1f * std::sin(uv.x * 7.0f);
					const float d = uv.y - wave;
					glm::vec3 c = glm::mix(glm::vec3(0.74f, 0.05f, 0.04f), glm::vec3(0.5f, 0.02f, 0.03f), uv.y);
					return d > 0.0f && d < 0.07f + 0.05f * uv.x ? white : c;
				});
			p.Fit("FIZZARD", 0.06f, 0.97f, 0.16f, 0.38f, white, 0.22f);
		}
		{
			// The car.
			Panel p = panel(2);
			p.Each(
				[&](const glm::vec2& uv, const glm::vec3&)
				{
					glm::vec3 c = glm::mix(glm::vec3(0.1f, 0.13f, 0.17f), glm::vec3(0.62f, 0.66f, 0.68f), std::pow(1.0f - std::abs(uv.y - 0.72f), 3.0f));
					const glm::vec2 q((uv.x - 0.36f) / 0.6f, (uv.y - 0.22f) / 0.68f);

					if (CoupeShape(q) > 0.5f)
					{
						const bool glass = q.x > 0.36f && q.x < 0.73f && q.y < 0.53f;
						c = glass ? glm::vec3(0.05f, 0.06f, 0.08f) : glm::mix(glm::vec3(0.85f, 0.14f, 0.05f), glm::vec3(0.2f, 0.02f, 0.02f), glm::smoothstep(0.55f, 0.84f, q.y));
						c += glm::vec3(0.5f) * (glass ? 0.0f : glm::smoothstep(0.02f, 0.0f, std::abs(q.y - 0.61f)));
					}

					for (const float wx : { 0.2f, 0.8f })
					{
						const float r = glm::length((q - glm::vec2(wx, 0.84f)) * glm::vec2(1.76f, 1.0f));
						c = r < 0.15f ? (r < 0.1f ? glm::vec3(0.6f) * (0.5f + r * 5.0f) : glm::vec3(0.03f)) : c;
					}

					return c;
				});
			p.Text("VANTORA", 0.05f, 0.1f, 0.17f, white, 0.0f, 1.2f);
			p.Text("NOTHING BEHIND YOU", 0.05f, 0.9f, 0.065f, white, 0.0f, 1.1f);
		}
		{
			// Radio.
			Panel p = panel(3);
			p.Each(
				[&](const glm::vec2& uv, const glm::vec3&)
				{
					const float bar = Noise(uv.x * 40.0f, 3.0f);
					const float h = std::abs(uv.y - 0.72f) / 0.24f;
					const bool on = h < 0.25f + 0.75f * bar && std::fmod(uv.x * 40.0f, 1.0f) < 0.66f;
					const glm::vec3 ground = glm::mix(glm::vec3(0.1f, 0.07f, 0.2f), glm::vec3(0.24f, 0.05f, 0.2f), uv.x);
					return on ? glm::mix(glm::vec3(0.95f, 0.4f, 0.1f), glm::vec3(0.95f, 0.1f, 0.35f), uv.x) : ground;
				});
			p.Fit("CRASH FM", 0.05f, 0.75f, 0.12f, 0.24f, white, 0.1f);
			p.Fit("101", 0.77f, 0.96f, 0.16f, 0.17f, glm::vec3(0.96f, 0.6f, 0.15f));
		}
		{
			// Insurance.
			Panel p = panel(4);
			p.Each(
				[&](const glm::vec2& uv, const glm::vec3&)
				{
					const glm::vec2 d = (uv - glm::vec2(0.86f, 0.5f)) * glm::vec2(2.0f, 1.0f);
					const float shield = std::max(std::abs(d.x) - 0.2f + std::max(d.y, 0.0f) * 0.45f, std::abs(d.y) - 0.32f);
					glm::vec3 c = glm::mix(glm::vec3(0.82f, 0.82f, 0.78f), glm::vec3(0.62f, 0.66f, 0.68f), uv.y);
					return shield < 0.0f ? (shield < -0.035f ? glm::vec3(0.05f, 0.2f, 0.36f) : glm::vec3(0.9f)) : c;
				});
			p.Fit("WRECKED", 0.05f, 0.74f, 0.2f, 0.26f, glm::vec3(0.05f, 0.2f, 0.36f));
			p.Fit("WE COVER IT", 0.055f, 0.74f, 0.6f, 0.15f, glm::vec3(0.62f, 0.12f, 0.06f));
		}
		{
			// Fuel.
			Panel p = panel(5);
			p.Each(
				[&](const glm::vec2& uv, const glm::vec3&)
				{
					const float slash = uv.x + uv.y * 0.35f;
					return slash < 0.2f ? glm::vec3(0.9f, 0.45f, 0.04f) : (slash < 0.25f ? white : glm::mix(glm::vec3(0.03f, 0.2f, 0.16f), glm::vec3(0.02f, 0.12f, 0.1f), uv.y));
				});
			p.Fit("OKTANE", 0.27f, 0.97f, 0.18f, 0.34f, white, 0.16f);
			p.Text("NEXT EXIT", 0.3f, 0.7f, 0.13f, glm::vec3(0.93f, 0.5f, 0.06f));
		}
		{
			// Film poster.
			Panel p = panel(6);
			p.Each(
				[&](const glm::vec2& uv, const glm::vec3&)
				{
					const float sun = glm::length((uv - glm::vec2(0.72f, 0.55f)) * glm::vec2(2.0f, 1.0f));
					const float ridge = 0.68f + 0.06f * std::sin(uv.x * 11.0f) + 0.04f * std::sin(uv.x * 29.0f);
					const glm::vec3 c = glm::mix(glm::vec3(0.35f, 0.07f, 0.05f), glm::vec3(0.94f, 0.48f, 0.12f), uv.y);
					return uv.y > ridge ? glm::vec3(0.045f, 0.03f, 0.035f) : (sun < 0.32f ? glm::vec3(0.98f, 0.82f, 0.45f) : c);
				});
			p.Fit("LAST LANE", 0.05f, 0.97f, 0.13f, 0.26f, white);
			p.Text("IN CINEMAS NOW", 0.05f, 0.84f, 0.09f, glm::vec3(0.94f, 0.6f, 0.2f));
		}
		{
			// Noodles.
			Panel p = panel(7);
			p.Each(
				[&](const glm::vec2& uv, const glm::vec3&)
				{
					const glm::vec2 d = (uv - glm::vec2(0.83f, 0.5f)) * glm::vec2(2.0f, 1.0f);
					const bool bowl = d.y > 0.02f && glm::length(d - glm::vec2(0.0f, 0.02f)) < 0.3f && d.y < 0.24f;
					const bool steam = d.y < -0.02f && d.y > -0.34f && std::abs(std::fmod(std::abs(d.x + 0.03f * std::sin(d.y * 26.0f)) + 0.05f, 0.1f) - 0.05f) < 0.014f && std::abs(d.x) < 0.2f;
					return bowl ? glm::vec3(0.75f, 0.08f, 0.05f) : (steam ? white : glm::mix(glm::vec3(0.16f, 0.45f, 0.44f), glm::vec3(0.08f, 0.3f, 0.32f), uv.y));
				});
			p.Fit("HOT WOK", 0.05f, 0.7f, 0.2f, 0.28f, glm::vec3(0.97f, 0.83f, 0.3f), 0.1f);
			p.Fit("OPEN ALL NIGHT", 0.055f, 0.67f, 0.66f, 0.11f, white);
		}

		// Direction signs over the road.
		const char* places[4][2] = { { "CENTRAL", "AIRPORT" }, { "HARBOR", "NORTH" }, { "STADIUM", "OLD TOWN" }, { "INTERSTATE", "9 WEST" } };

		for (int k = 0; k < SignPanelCount; ++k)
		{
			Panel p = panel(SignAdCount + k);
			const glm::vec3 field = k % 2 == 0 ? glm::vec3(0.03f, 0.27f, 0.16f) : glm::vec3(0.04f, 0.15f, 0.36f);
			p.Each(
				[&](const glm::vec2& uv, const glm::vec3&)
				{
					const glm::vec2 e = glm::min(uv, 1.0f - uv) * glm::vec2(2.0f, 1.0f);
					const float edge = std::min(e.x, e.y);
					glm::vec3 c = edge > 0.025f && edge < 0.05f ? white : field;
					// The arrow down onto its lane.
					const glm::vec2 a((uv.x - 0.86f) * 2.0f, uv.y - 0.5f);
					const bool shaft = std::abs(a.x) < 0.035f && a.y > -0.26f && a.y < 0.1f;
					const bool head = a.y > 0.04f && a.y < 0.27f && std::abs(a.x) < (0.27f - a.y) * 0.75f;
					return shaft || head ? white : c;
				});
			const float h = 0.2f;
			const float fit = std::min(1.0f, 0.7f / std::max(TextWidth(places[k][0], h), 0.01f));
			p.Text(places[k][0], 0.06f, 0.2f, h, white, 0.0f, fit);
			p.Text(places[k][1], 0.06f, 0.56f, h, white, 0.0f, std::min(1.0f, 0.7f / TextWidth(places[k][1], h)));
		}

		const glm::vec3 warning(0.98f, 0.7f, 0.02f);
		panel(SignStripes).Each(
			[&](const glm::vec2& uv, const glm::vec3&) { return glm::fract(uv.x * 4.0f + uv.y * 1.0f) < 0.5f ? warning : black; });
		panel(SignFork).Each(
			[&](const glm::vec2& uv, const glm::vec3&)
			{
				const glm::vec2 e = glm::min(uv, 1.0f - uv) * glm::vec2(2.0f, 1.0f);
				const glm::vec2 q(std::abs(uv.x - 0.5f) * 2.0f, std::abs(uv.y - 0.5f));
				const bool shaft = q.x > 0.1f && q.x < 0.55f && q.y < 0.11f;
				const bool head = q.x > 0.5f && q.x < 0.86f && q.y < (0.86f - q.x) * 0.95f;
				return shaft || head || std::min(e.x, e.y) < 0.04f ? warning : black;
			});
		{
			Panel p = panel(SignTarget);
			p.Each(
				[&](const glm::vec2& uv, const glm::vec3&)
				{
					const glm::vec2 d = (uv - 0.5f) * glm::vec2(2.0f, 1.0f);
					const float ray = glm::fract(std::atan2(d.y, d.x) / glm::two_pi<float>() * 14.0f);
					const glm::vec2 e = glm::min(uv, 1.0f - uv) * glm::vec2(2.0f, 1.0f);
					return std::min(e.x, e.y) < 0.045f ? black : ray < 0.5f ? glm::vec3(0.86f, 0.06f, 0.04f) : glm::vec3(0.98f, 0.62f, 0.03f);
				});
			p.Text("SMASH", 0.12f, 0.24f, 0.5f, white, 0.14f, 0.68f);
		}
		panel(SignWorks).Each(
			[&](const glm::vec2& uv, const glm::vec3&) { return glm::fract(uv.x * 4.0f + std::abs(uv.y - 0.5f) * 1.4f) < 0.5f ? warning : black; });

		// Weather: sun-faded, streaked, with paper seams.
		(void)theme;

		for (int y = 0; y < image.Height; ++y)
		{
			for (int x = 0; x < image.Width; ++x)
			{
				const float streak = Noise(static_cast<float>(x) * 0.11f, static_cast<float>(seed % 97u));
				const float fine = Noise(static_cast<float>(x), static_cast<float>(y));
				const int seam = std::min(x % 256, y % 256);
				const float down = static_cast<float>(y % 512) / 512.0f;
				image.Set(x, y, image.Get(x, y) * (0.96f + 0.06f * fine) * (1.0f - 0.16f * streak * down) * (seam == 0 ? 0.86f : 1.0f));
			}
		}

		return image;
	}

	TextureImage MakeCrowdFrame(const TrackTheme& theme, std::uint32_t seed, int frame)
	{
		TextureImage big(CellSize * CrowdStrips / 2, CellSize);

		for (int strip = 0; strip < CrowdStrips; strip += 2)
		{
			CellPainter c{ big, strip / 2 * CellSize, 0 };
			Rng rng(seed * 577u + static_cast<std::uint32_t>(strip)); // The same people in every picture.

			for (int y = 0; y < CellSize; ++y)
			{
				for (int x = 0; x < CellSize; ++x)
				{
					big.Set(c.X + x, c.Y + y, glm::vec3(0.3f, 0.29f, 0.3f), 0.0f);
				}
			}

			const float beat = static_cast<float>(frame) / CrowdFrames;
			Crowd(c, rng, theme.Accent, static_cast<float>(CellSize) * 0.5f - 3.0f, beat);
			Crowd(c, rng, theme.Accent, static_cast<float>(CellSize) - 3.0f, beat);
		}

		TextureImage image(big.Width / 2, big.Height / 2);

		for (int y = 0; y < image.Height; ++y)
		{
			for (int x = 0; x < image.Width; ++x)
			{
				glm::vec3 color(0.0f);
				float cover = 0.0f;

				for (int k = 0; k < 4; ++k)
				{
					const int px = x * 2 + k % 2;
					const int py = y * 2 + k / 2;
					const float a = static_cast<float>(big.Pixels[(static_cast<std::size_t>(py) * static_cast<std::size_t>(big.Width) + static_cast<std::size_t>(px)) * 4 + 3]) / 255.0f;
					color += big.Get(px, py) * (a + 0.01f);
					cover += a;
				}

				image.Set(x, y, color / (cover + 0.04f), cover * 0.25f);
			}
		}

		return image;
	}

	TextureImage MakeArrowFrame(int frame)
	{
		TextureImage image(1024, 256);
		constexpr float Bulb = 14.0f; // Texels from one to the next.
		const float t = static_cast<float>(frame) / ArrowFrames;

		for (int y = 0; y < image.Height; ++y)
		{
			for (int x = 0; x < image.Width; ++x)
			{
				image.Set(x, y, glm::vec3(1.0f, 0.62f, 0.05f), 0.0f);
			}
		}

		for (int arrow = 0; arrow < ArrowsAcross; ++arrow)
		{
			// A wave of light runs along the wall.
			const float after = glm::fract(t - static_cast<float>(arrow) / ArrowsAcross);
			const float lit = 0.16f + 0.84f * std::pow(1.0f - after, 1.6f);

			for (int row = -8; row <= 8; ++row)
			{
				for (int column = 0; column < 5; ++column)
				{
					const glm::vec2 at(static_cast<float>(arrow) * 256.0f + 150.0f + static_cast<float>(column) * Bulb - std::abs(static_cast<float>(row)) * Bulb, 128.0f + static_cast<float>(row) * Bulb);

					for (int y = static_cast<int>(at.y) - 8; y <= static_cast<int>(at.y) + 8; ++y)
					{
						for (int x = static_cast<int>(at.x) - 8; x <= static_cast<int>(at.x) + 8; ++x)
						{
							const float d = glm::length(glm::vec2(static_cast<float>(x), static_cast<float>(y)) - at);

							if (d < 7.0f)
							{
								const glm::vec3 color = glm::mix(glm::vec3(1.0f, 0.94f, 0.55f), glm::vec3(1.0f, 0.6f, 0.03f), glm::smoothstep(1.0f, 6.0f, d));
								image.Set((x + image.Width) % image.Width, y, color * lit, std::clamp(7.0f - d, 0.0f, 1.0f));
							}
						}
					}
				}
			}
		}

		return image;
	}

	SignRect ScreenCell(int cell)
	{
		const glm::vec2 lo(static_cast<float>(cell % 2) * 0.5f, static_cast<float>(cell / 2 % 2) * 0.5f);
		return { lo + glm::vec2(0.002f), lo + glm::vec2(0.498f) };
	}

	TextureImage MakeScreenFrame(const TrackTheme& theme, int frame)
	{
		// Drawn at one texel a lamp (128 x 64 a screen), then every lamp is made a dot.
		TextureImage lamps(256, 128);
		const float t = static_cast<float>(frame) / ScreenFrames; // Every screen is back where it began at 1.
		const float turn = t * glm::two_pi<float>();
		const glm::vec3 pink(1.0f, 0.12f, 0.5f);
		const glm::vec3 cyan(0.1f, 0.85f, 1.0f);
		const glm::vec3 gold(1.0f, 0.75f, 0.1f);
		const auto panel = [&](int cell) { return Panel{ lamps, (cell % 2) * 128, (cell / 2) * 64, 128, 64 }; };
		// Text running to the left, coming round again at the far side.
		const auto run = [&](Panel& p, std::string_view text, float top, float height, const glm::vec3& color)
		{
			const float width = static_cast<float>(text.size()) * 6.0f / 7.0f * height * 0.5f;

			for (float x = -width * t; x < 1.0f; x += width)
			{
				p.Text(text, x, top, height, color);
			}
		};
		{
			// Takedown: chevrons racing past under the word.
			Panel p = panel(0);
			p.Each(
				[&](const glm::vec2& uv, const glm::vec3&)
				{
					const float a = glm::fract(uv.x * 4.0f - std::abs(uv.y - 0.74f) * 2.2f - t * 2.0f);
					const bool arrow = uv.y > 0.54f && uv.y < 0.94f && a < 0.5f;
					return arrow ? glm::mix(gold, pink, uv.x) : glm::vec3(0.02f, 0.01f, 0.05f);
				});
			p.Text("BOOST", 0.08f, 0.08f, 0.38f, frame / 4 % 2 ? glm::vec3(1.0f) : gold, 0.0f, 1.15f);
		}
		{
			// The radio station: bars that dance.
			Panel p = panel(1);
			p.Each(
				[&](const glm::vec2& uv, const glm::vec3&)
				{
					const float column = std::floor(uv.x * 16.0f);
					const float level = 0.3f + 0.24f * std::sin(turn * (1.0f + static_cast<float>(static_cast<int>(column) % 3)) + column * 1.7f) + 0.14f * std::sin(turn * 2.0f + column * 0.6f);
					const bool on = 1.0f - uv.y < level && glm::fract(uv.x * 16.0f) < 0.75f && glm::fract(uv.y * 16.0f) < 0.75f;
					return on ? glm::mix(cyan, pink, std::clamp((1.0f - uv.y) * 1.6f, 0.0f, 1.0f)) : glm::vec3(0.01f, 0.02f, 0.05f);
				});
			run(p, "CRASH FM 101  ", 0.06f, 0.2f, glm::vec3(1.0f));
		}
		{
			// A car on an endless road into the sun.
			Panel p = panel(2);
			p.Each(
				[&](const glm::vec2& uv, const glm::vec3&)
				{
					const glm::vec2 d = (uv - glm::vec2(0.5f, 0.45f)) * glm::vec2(2.0f, 1.0f);
					glm::vec3 c = glm::mix(glm::vec3(0.1f, 0.02f, 0.25f), glm::vec3(0.9f, 0.15f, 0.4f), glm::smoothstep(0.0f, 0.5f, uv.y));

					if (glm::length(d) < 0.32f && (uv.y < 0.3f || std::fmod(uv.y * 24.0f, 1.0f) < 0.65f))
					{
						c = glm::mix(gold, pink, glm::smoothstep(0.15f, 0.5f, uv.y));
					}

					if (uv.y > 0.5f)
					{
						const float depth = 0.12f / (uv.y - 0.46f);
						const float x = (uv.x - 0.5f) * depth * 9.0f;
						const bool line = std::abs(glm::fract(x) - 0.5f) > 0.5f - 0.05f * depth || glm::fract(depth * 1.6f + t * 2.0f) < 0.14f;
						c = line ? cyan : glm::vec3(0.03f, 0.0f, 0.1f);
					}

					const glm::vec2 q((uv.x - 0.32f) / 0.36f, (uv.y - 0.5f + 0.012f * std::sin(turn * 2.0f)) / 0.44f);
					const bool car = std::abs(q.x - 0.5f) < (q.y < 0.45f ? 0.3f + 0.25f * q.y : 0.48f) && q.y > 0.05f && q.y < 0.92f;

					if (car)
					{
						c = q.y < 0.42f && q.y > 0.12f ? glm::vec3(0.05f, 0.08f, 0.15f) : glm::vec3(0.75f, 0.06f, 0.08f);

						if (q.y > 0.5f && q.y < 0.66f && std::abs(q.x - 0.5f) > 0.22f)
						{
							c = glm::vec3(1.0f, 0.35f, 0.1f);
						}
					}

					return c;
				});
		}
		{
			// News of the race, over the course's own colour.
			Panel p = panel(3);
			p.Each(
				[&](const glm::vec2& uv, const glm::vec3&)
				{
					const float r = glm::length((uv - glm::vec2(0.5f, 0.36f)) * glm::vec2(2.0f, 1.0f));
					const float ring = glm::fract(r * 3.0f - t * 2.0f);
					return uv.y > 0.68f ? glm::vec3(0.03f) : theme.Accent * (ring < 0.4f ? 0.9f : 0.12f);
				});
			const int left = 3 - frame / 4;
			p.Text(left > 0 ? std::string(1, static_cast<char>('0' + left)) : std::string("GO"), left > 0 ? 0.42f : 0.33f, 0.1f, 0.5f, glm::vec3(1.0f));
			run(p, "RACE TONIGHT  ", 0.76f, 0.18f, gold);
		}

		TextureImage image(1024, 512);

		for (int y = 0; y < image.Height; ++y)
		{
			for (int x = 0; x < image.Width; ++x)
			{
				const float dx = (static_cast<float>(x % 4) - 1.5f) / 2.0f;
				const float dy = (static_cast<float>(y % 4) - 1.5f) / 2.0f;
				const float lamp = glm::smoothstep(1.15f, 0.55f, std::sqrt(dx * dx + dy * dy));
				image.Set(x, y, lamps.Get(x / 4, y / 4) * (0.35f + 0.65f * lamp));
			}
		}

		return image;
	}

} // namespace TakedownRush

#include "Tools/Bake/Bake.h"
#include "Tools/Bake/Kit.h"

#include "Art/PitchLayout.h"

#include "Engine/Jobs/HelperTasks.h"
#include "Sim/Teams.h"

#include <glm/gtc/constants.hpp>
#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <memory>

// The pitch: pictures of its floor for three sizes, tiles of what is painted on it, and a kit of
// boards, fences and goals. The game lays them to the measure of a match (Art/PitchLayout.cpp).
namespace SuperStrikers::Bake
{

	using namespace Grounds;

	namespace
	{

		// --- The floor ------------------------------------------------------------------------

		struct Spot
		{
			glm::vec3 Color{ 0.3f };
			float Rough = 0.9f;
			float Metal = 0.0f;
			float Height = 0.0f; // Metres, for the relief.
			float Paint = 0.0f;	 // How much of a line is left.
		};

		float Box(float v, float a, float b, float soft) { return glm::smoothstep(a - soft, a + soft, v) * (1.0f - glm::smoothstep(b - soft, b + soft, v)); }

		// Where boots have been: goalmouths, the middle, a lane down each side.
		float Trodden(const Pitch& p, float x, float z)
		{
			const float ax = std::abs(x);
			const float mouth = std::exp(-std::pow((p.HalfLength - ax) / 4.5f, 2.0f) - std::pow(z / (p.GoalHalfWidth * 1.7f), 2.0f));
			const float middle = std::exp(-(x * x + z * z) / (p.CircleRadius * p.CircleRadius * 1.2f));
			return std::min(mouth + 0.55f * middle + 0.18f, 1.0f);
		}

		// Blots scattered one to a cell; 1 in the middle of one.
		float Blots(float x, float z, float cell, float share, float least, float most, std::uint32_t seed)
		{
			const int cx = static_cast<int>(std::floor(x / cell));
			const int cz = static_cast<int>(std::floor(z / cell));
			float found = 0.0f;

			for (int dz = -1; dz <= 1; ++dz)
			{
				for (int dx = -1; dx <= 1; ++dx)
				{
					const int ix = cx + dx;
					const int iz = cz + dz;

					if (Hash(ix, iz, seed) > share)
					{
						continue;
					}

					const glm::vec2 at((static_cast<float>(ix) + Hash(ix, iz, seed + 1u)) * cell, (static_cast<float>(iz) + Hash(ix, iz, seed + 2u)) * cell);
					const float radius = glm::mix(least, most, Hash(ix, iz, seed + 3u));
					const float ragged = 1.0f + 0.7f * (Fbm(x * 1.6f / radius, z * 1.6f / radius, 3, seed + 4u) - 0.5f);
					found = std::max(found, 1.0f - Dist({ x, z }, at) / (radius * ragged));
				}
			}

			return std::max(found, 0.0f);
		}

		// Rubber laid down in arcs.
		float Skids(float x, float z, std::uint32_t seed, int count, const Pitch& p)
		{
			float dark = 0.0f;

			for (int k = 0; k < count; ++k)
			{
				const glm::vec2 centre((Hash(k, 1, seed) * 2.0f - 1.0f) * p.HalfLength * 1.1f, (Hash(k, 2, seed) * 2.0f - 1.0f) * p.HalfWidth * 1.4f);
				const float radius = 4.0f + 11.0f * Hash(k, 3, seed);
				const glm::vec2 d(x - centre.x, z - centre.y);
				const float r = Length(d) - radius;

				if (std::abs(r) > 1.2f)
				{
					continue;
				}

				const float turn = WrapAngle(std::atan2(d.y, d.x) - Hash(k, 4, seed) * 2.0f * Pi);
				const float span = 0.4f + 0.9f * Hash(k, 5, seed);
				const float ends = 1.0f - glm::smoothstep(span * 0.5f, span, std::abs(turn));
				const float tread = 0.6f + 0.4f * Noise(turn * radius * 9.0f, r * 40.0f, seed);

				for (const float side : { -0.72f, 0.72f })
				{
					dark = std::max(dark, ends * tread * (1.0f - glm::smoothstep(0.07f, 0.13f, std::abs(r - side))));
				}
			}

			return dark;
		}

		// How worn the paint of a ground is.
		float WearOf(int stadium)
		{
			constexpr std::array<float, StadiumCount> wears{ 0.62f, 0.42f, 0.34f, 0.55f, 0.3f };
			return wears[static_cast<std::size_t>(stadium)];
		}

		// How much of a coat of paint is still there.
		float Eaten(float wear, float trod, float fine, float mid, float grit) { return glm::smoothstep(0.32f + 0.36f * wear, 0.42f + 0.36f * wear, 1.0f - (0.5f * fine + 0.32f * mid + 0.18f * grit) + 0.12f - 0.2f * wear * trod); }

		// What of a floor a picture is of. The game lays the painted parts over the bare one.
		enum class Layer
		{
			Bare,
			Line,
			Box,	// The court's own colours (Rooftop).
			Circle,
		};

		struct Painter
		{
			Pitch P;
			int Stadium;
			Layer What = Layer::Bare;

			Spot Paint(float x, float z, float metres) const;
		};

		Spot Painter::Paint(float x, float z, float metres) const
		{
			Spot out;
			const float grain = Hash(static_cast<int>(std::floor(x / metres)), static_cast<int>(std::floor(z / metres)), 3u) - 0.5f;
			const float large = Fbm(x * 0.16f + 9.0f, z * 0.16f, 4, 11u);
			const float mid = Fbm(x * 0.9f, z * 0.9f, 4, 12u);
			const float fine = Fbm(x * 9.0f, z * 9.0f, 3, 13u);
			const float grit = Noise(x * 70.0f, z * 70.0f, 14u);
			const float trod = Trodden(P, x, z);
			glm::vec3 lines(0.86f, 0.85f, 0.8f);
			// What spoils the ground is half as strong where it is played on: a stain or a tyre mark
			// must not hide a player or pass for a shadow.
			const float inside = std::min(P.HalfLength - std::abs(x), P.HalfWidth - std::abs(z));
			const float mark = 1.0f - 0.55f * glm::smoothstep(-1.2f, 0.6f, inside);
			const float wear = WearOf(Stadium);

			switch (static_cast<StadiumId>(Stadium))
			{
			case StadiumId::Scrapyard:
			{
				// Old asphalt: stones showing, patched, cracked, forty years of sumps emptied on it.
				glm::vec3 c = glm::mix(glm::vec3(0.255f, 0.245f, 0.235f), glm::vec3(0.37f, 0.35f, 0.32f), large) * (0.86f + 0.3f * mid);
				const float stone = glm::smoothstep(0.62f, 0.8f, grit);
				c = glm::mix(c, glm::vec3(0.5f, 0.48f, 0.45f) * (0.8f + 0.5f * Hash(static_cast<int>(std::floor(x * 35.0f)), static_cast<int>(std::floor(z * 35.0f)), 15u)), stone * 0.5f);
				float height = 0.004f * grit + 0.003f * fine;
				float rough = 0.93f - 0.1f * stone;

				// Repairs: straight-edged, darker, sealed round with tar.
				const float cell = 7.3f;
				const int cx = static_cast<int>(std::floor(x / cell));
				const int cz = static_cast<int>(std::floor(z / cell));

				if (Hash(cx, cz, 21u) < 0.36f)
				{
					const glm::vec2 half(cell * (0.14f + 0.26f * Hash(cx, cz, 22u)), cell * (0.12f + 0.24f * Hash(cx, cz, 23u)));
					const glm::vec2 at = glm::abs(glm::vec2(x - (static_cast<float>(cx) + 0.5f) * cell, z - (static_cast<float>(cz) + 0.5f) * cell)) - half;
					const float edge = std::max(at.x, at.y) + 0.05f * (mid - 0.5f);
					const float in = 1.0f - glm::smoothstep(-0.02f, 0.02f, edge);
					c = glm::mix(c, c * 0.62f + glm::vec3(0.01f), in * mark);
					const float tar = 1.0f - glm::smoothstep(0.02f, 0.05f, std::abs(edge));
					c = glm::mix(c, glm::vec3(0.055f, 0.053f, 0.055f), tar * 0.9f * mark);
					rough = glm::mix(rough, 0.6f, tar);
					height += 0.004f * tar + 0.002f * in;
				}

				const float crackField = std::abs(Fbm(x * 0.55f + 3.0f * mid, z * 0.55f, 4, 25u) - 0.5f);
				const float crack = (1.0f - glm::smoothstep(0.004f, 0.012f, crackField)) * glm::smoothstep(0.45f, 0.6f, large);
				c *= 1.0f - 0.72f * crack * mark;
				height -= 0.009f * crack;

				// Oil: black and slick in the middle, brown at the rim, a hint of the rainbow.
				const float oil = Blots(x, z, 5.1f, 0.5f, 0.3f, 1.25f, 31u);
				const float soaked = glm::smoothstep(0.02f, 0.75f, oil);
				c = glm::mix(c, glm::vec3(0.07f, 0.06f, 0.055f), soaked * 0.75f * mark);
				rough = glm::mix(rough, 0.62f, glm::smoothstep(0.25f, 0.6f, oil));
				const float film = glm::smoothstep(0.3f, 0.45f, oil) * (1.0f - glm::smoothstep(0.6f, 0.8f, oil));
				c += film * 0.045f * mark * mark * glm::vec3(std::sin(oil * 40.0f), std::sin(oil * 40.0f + 2.1f), std::sin(oil * 40.0f + 4.2f));
				c *= 1.0f - 0.5f * mark * Skids(x, z, 41u, 14, P);

				// Rust washed out of the heaps, blown in from the sides.
				const float edge = glm::smoothstep(P.HalfWidth * 0.55f, P.HalfWidth + 1.5f, std::abs(z)) + glm::smoothstep(P.HalfLength * 0.75f, P.HalfLength + 1.5f, std::abs(x));
				c = glm::mix(c, glm::vec3(0.36f, 0.23f, 0.14f), 0.4f * std::min(edge, 1.0f) * glm::smoothstep(0.35f, 0.7f, mid));
				out = { c, rough, 0.0f, height };
				lines = { 0.9f, 0.78f, 0.36f };
				break;
			}
			case StadiumId::Docks:
			{
				// Cast slabs four metres square, with the yard's own bays still showing through.
				const float slab = 4.0f;
				const int sx = static_cast<int>(std::floor(x / slab));
				const int sz = static_cast<int>(std::floor(z / slab));
				const float tone = Hash(sx, sz, 51u);
				glm::vec3 c = glm::mix(glm::vec3(0.36f, 0.375f, 0.38f), glm::vec3(0.47f, 0.47f, 0.45f), 0.55f * tone + 0.45f * large) * (0.88f + 0.24f * mid);
				c *= 0.94f + 0.12f * fine + 0.05f * grain;
				float rough = 0.78f - 0.25f * large;
				float height = 0.0012f * fine + 0.002f * tone;
				const float pits = glm::smoothstep(0.8f, 0.88f, grit) * glm::smoothstep(0.45f, 0.6f, mid);
				c *= 1.0f - 0.35f * pits;
				height -= 0.003f * pits;
				const float jx = std::abs(glm::fract(x / slab + 0.5f) - 0.5f) * slab;
				const float jz = std::abs(glm::fract(z / slab + 0.5f) - 0.5f) * slab;
				const float joint = std::min(jx, jz);
				const float gap = 1.0f - glm::smoothstep(0.012f, 0.024f, joint);
				c = glm::mix(c, glm::vec3(0.1f, 0.1f, 0.095f), gap * 0.92f * std::min(mark + 0.15f, 1.0f));
				c *= 1.0f - 0.22f * mark * (1.0f - glm::smoothstep(0.02f, 0.3f, joint));
				height -= 0.012f * gap;

				// Container bays.
				const float bay = 6.4f;
				const float bx = std::abs(glm::fract(x / bay + 0.27f) - 0.5f) * bay;
				const float yellow = std::max(1.0f - glm::smoothstep(0.06f, 0.08f, bx), 1.0f - glm::smoothstep(0.06f, 0.08f, std::abs(std::abs(z) - P.HalfWidth * 0.62f)));
				c = glm::mix(c, glm::vec3(0.6f, 0.47f, 0.16f), yellow * 0.42f * glm::smoothstep(0.42f, 0.62f, fine * 0.6f + mid * 0.4f));

				// Rust rings where containers stood, salt, green in the corners.
				const float rust = Blots(x, z, 6.3f, 0.42f, 0.2f, 0.9f, 53u);
				c = glm::mix(c, glm::vec3(0.4f, 0.24f, 0.13f), 0.55f * glm::smoothstep(0.05f, 0.5f, rust) * glm::smoothstep(0.35f, 0.6f, mid));
				const float standing = glm::smoothstep(0.57f, 0.7f, Fbm(x * 0.3f + 20.0f, z * 0.3f, 4, 55u));
				// Damp, not dark: a stain must not pass for a player's shadow.
				c *= 1.0f - 0.15f * standing;
				rough = glm::mix(rough, 0.48f, standing);
				c *= 1.0f - 0.4f * mark * Skids(x, z, 57u, 9, P);
				out = { c, rough, 0.0f, height };
				lines = { 0.9f, 0.91f, 0.9f };
				break;
			}
			case StadiumId::Rooftop:
			{
				// A painted court, coat over coat, down to the screed where it is played on most.
				const float ax = std::abs(x);
				const float az = std::abs(z);
				const bool in = ax < P.HalfLength && az < P.HalfWidth;
				glm::vec3 paint = in ? glm::vec3(0.095f, 0.265f, 0.36f) : glm::vec3(0.14f, 0.115f, 0.24f);

				if (What == Layer::Box)
				{
					paint = { 0.43f, 0.12f, 0.31f };
				}
				else if (What == Layer::Circle)
				{
					paint = { 0.62f, 0.33f, 0.1f };
				}
				else if (in)
				{
					// Broad diagonals, a shade apart.
					const float band = glm::fract((x + z * 0.6f) / 7.0f);
					paint = glm::mix(paint, glm::vec3(0.075f, 0.33f, 0.37f), Box(band, 0.0f, 0.5f, 0.006f));
				}

				const glm::vec3 screed = glm::vec3(0.4f, 0.39f, 0.385f) * (0.8f + 0.35f * mid);
				const float bare = glm::smoothstep(0.69f - 0.17f * trod, 0.75f - 0.17f * trod, fine * 0.55f + mid * 0.45f + 0.1f * grain);
				glm::vec3 c = paint * (0.86f + 0.2f * large + 0.12f * (fine - 0.5f));
				c = glm::mix(c, glm::mix(paint, screed, 0.5f), 0.55f * glm::smoothstep(0.45f, 0.8f, mid * 0.6f + trod * 0.5f));
				c = glm::mix(c, screed, bare * 0.85f);
				// Scuffs from soles.
				const float scuff = glm::smoothstep(0.68f, 0.78f, Noise(x * 1.4f + 6.0f * mid, z * 22.0f, 61u)) * glm::smoothstep(0.35f, 0.7f, trod + 0.4f * large);
				c *= 1.0f - 0.35f * scuff * mark;
				// The roof's expansion joints.
				const float joint = std::min(std::abs(glm::fract(x / 9.0f + 0.5f) - 0.5f) * 9.0f, std::abs(glm::fract(z / 9.0f + 0.5f) - 0.5f) * 9.0f);
				const float gap = 1.0f - glm::smoothstep(0.012f, 0.022f, joint);
				c *= 1.0f - 0.65f * gap;
				out = { c, glm::mix(0.56f + 0.2f * fine, 0.85f, bare), 0.0f, 0.0011f * (1.0f - bare) + 0.0008f * fine + 0.0005f * grit - 0.006f * gap };
				lines = { 0.93f, 0.94f, 0.9f };
				break;
			}
			case StadiumId::Foundry:
			{
				// Cinder rolled hard, dusted with filings, scorched along the channels.
				glm::vec3 c = glm::mix(glm::vec3(0.215f, 0.2f, 0.195f), glm::vec3(0.34f, 0.315f, 0.295f), 0.5f * large + 0.5f * mid);
				const float lump = Noise(x * 26.0f, z * 26.0f, 71u);
				c *= 0.78f + 0.4f * lump + 0.15f * grain;
				const float ember = glm::smoothstep(0.86f, 0.93f, lump) * glm::smoothstep(0.4f, 0.6f, mid);
				c = glm::mix(c, glm::vec3(0.4f, 0.22f, 0.13f), 0.5f * ember);
				float rough = 0.9f;
				float metal = 0.0f;
				const float filings = Hash(static_cast<int>(std::floor(x * 95.0f)), static_cast<int>(std::floor(z * 95.0f)), 73u);
				const float dust = glm::smoothstep(0.42f, 0.7f, Fbm(x * 0.5f, z * 0.5f, 3, 74u));

				if (filings > 0.985f - 0.03f * dust)
				{
					c = glm::vec3(0.66f, 0.67f, 0.7f);
					rough = 0.3f;
					metal = 1.0f;
				}

				c = glm::mix(c, glm::vec3(0.42f, 0.42f, 0.43f), 0.22f * dust);
				const float scorch = glm::smoothstep(P.HalfWidth * 0.72f, P.HalfWidth + 1.0f, std::abs(z) + 1.4f * (mid - 0.5f));
				c = glm::mix(c, glm::vec3(0.12f, 0.095f, 0.085f), 0.62f * scorch * mark);
				// Drops that fell and froze.
				const float splash = Blots(x, z, 2.6f, 0.3f * (0.25f + scorch), 0.05f, 0.2f, 76u);
				const float slag = glm::smoothstep(0.05f, 0.25f, splash);
				c = glm::mix(c, glm::vec3(0.13f, 0.125f, 0.14f), slag * mark);
				rough = glm::mix(rough, 0.55f, slag);
				metal = std::max(metal, 0.6f * slag);
				c *= 1.0f - 0.25f * mark * Skids(x, z, 78u, 6, P);
				out = { c, rough, metal, 0.007f * lump + 0.003f * grit + 0.012f * slag };
				lines = { 0.88f, 0.86f, 0.82f };
				break;
			}
			case StadiumId::Colosseum:
			{
				// Turf that has seen every final: mown in bands, worn to its backing in the goalmouths.
				const float bands = std::max(std::round(P.HalfLength * 2.0f / 4.4f), 2.0f);
				const float band = glm::fract((x + P.HalfLength) / (P.HalfLength * 2.0f) * bands * 0.5f);
				const float light = Box(band, 0.0f, 0.5f, 0.004f);
				glm::vec3 c = glm::mix(glm::vec3(0.115f, 0.235f, 0.085f), glm::vec3(0.165f, 0.315f, 0.105f), light);
				// Blades: streaks a few millimetres wide, combed one way and the other.
				const float blade = Noise(x * 130.0f, z * 30.0f + 40.0f * light, 81u);
				const float tuft = Noise(x * 34.0f, z * 21.0f, 82u);
				c *= 0.62f + 0.42f * blade + 0.34f * tuft + 0.22f * (large - 0.5f);
				c = glm::mix(c, c * glm::vec3(1.35f, 1.05f, 0.72f), glm::smoothstep(0.45f, 0.75f, mid) * 0.5f);
				const float worn = glm::smoothstep(0.62f, 0.95f, trod * 0.85f + 0.35f * mid + 0.15f * (tuft - 0.5f));
				const glm::vec3 infill = glm::vec3(0.27f, 0.235f, 0.175f) * (0.7f + 0.5f * grit);
				c = glm::mix(c, infill, worn * 0.82f);
				// Rubber crumb kicked up.
				const float crumb = glm::smoothstep(0.82f, 0.9f, Hash(static_cast<int>(std::floor(x * 80.0f)), static_cast<int>(std::floor(z * 80.0f)), 84u)) * glm::smoothstep(0.35f, 0.65f, mid + 0.3f * trod);
				c = glm::mix(c, glm::vec3(0.06f), crumb * 0.6f);
				const float seam = 1.0f - glm::smoothstep(0.008f, 0.02f, std::abs(glm::fract(x / 4.0f + 0.5f) - 0.5f) * 4.0f);
				c *= 1.0f - 0.25f * seam;
				out = { c, 0.88f, 0.0f, (0.009f * tuft + 0.006f * blade) * (1.0f - 0.7f * worn) };
				lines = { 0.9f, 0.92f, 0.88f };
				break;
			}
			}

			// Boots, rain and wheels have been at the paint too.
			if (What == Layer::Line)
			{
				const float line = glm::mix(Eaten(wear, trod, fine, mid, grit), 1.0f, 0.22f);
				const float shade = Stadium == static_cast<int>(StadiumId::Colosseum) ? 0.72f + 0.4f * Noise(x * 130.0f, z * 30.0f, 81u) : 0.88f + 0.16f * mid;
				out.Color = lines * shade;
				out.Paint = line * 0.95f;
			}

			return out;
		}

		struct FloorTile
		{
			glm::vec2 From{ 0.0f }; // x and z.
			glm::vec2 To{ 0.0f };
			int Width = 0; // Texels.
			int Height = 0;
		};

		PreparedMaterial PaintTile(const std::string& name, const Painter& painter, const FloorTile& tile)
		{
			TextureImage color(tile.Width, tile.Height);
			const int hw = tile.Width / 2;
			const int hh = tile.Height / 2;
			TextureImage surface(hw, hh);
			TextureImage normal(hw, hh);
			std::vector<float> heights(static_cast<std::size_t>(tile.Width) * static_cast<std::size_t>(tile.Height));
			std::vector<glm::vec2> sheen(heights.size());
			const glm::vec2 metres((tile.To.x - tile.From.x) / static_cast<float>(tile.Width), (tile.To.y - tile.From.y) / static_cast<float>(tile.Height));
			constexpr int Batch = 16;
			Swim::Jobs::ForEachTask((tile.Height + Batch - 1) / Batch,
				[&](int batch)
				{
					for (int y = batch * Batch; y < std::min((batch + 1) * Batch, tile.Height); ++y)
					{
						for (int x = 0; x < tile.Width; ++x)
						{
							const float wx = tile.From.x + (static_cast<float>(x) + 0.5f) * metres.x;
							const float wz = tile.From.y + (static_cast<float>(y) + 0.5f) * metres.y;
							const Spot spot = painter.Paint(wx, wz, metres.x);
							const std::size_t i = static_cast<std::size_t>(y) * static_cast<std::size_t>(tile.Width) + static_cast<std::size_t>(x);
							color.Set(x, y, spot.Color);
							heights[i] = spot.Height;
							sheen[i] = { spot.Rough, spot.Metal };
						}
					}
				});

			for (int y = 0; y < hh; ++y)
			{
				for (int x = 0; x < hw; ++x)
				{
					const auto h = [&](int px, int py)
					{
						px = std::clamp(px, 0, hw - 1) * 2;
						py = std::clamp(py, 0, hh - 1) * 2;
						const std::size_t i = static_cast<std::size_t>(py) * static_cast<std::size_t>(tile.Width) + static_cast<std::size_t>(px);
						return 0.25f * (heights[i] + heights[i + 1] + heights[i + static_cast<std::size_t>(tile.Width)] + heights[i + static_cast<std::size_t>(tile.Width) + 1]);
					};
					const float step = 4.0f * metres.x;
					// u runs along x, v along z: the picture's down is towards the camera.
					const glm::vec3 n = glm::normalize(glm::vec3(-(h(x + 1, y) - h(x - 1, y)) / step, (h(x, y + 1) - h(x, y - 1)) / step, 1.0f));
					normal.Set(x, y, n * 0.5f + 0.5f);
					const std::size_t i = static_cast<std::size_t>(y * 2) * static_cast<std::size_t>(tile.Width) + static_cast<std::size_t>(x * 2);
					const glm::vec2 s = 0.25f * (sheen[i] + sheen[i + 1] + sheen[i + static_cast<std::size_t>(tile.Width)] + sheen[i + static_cast<std::size_t>(tile.Width) + 1]);
					surface.Set(x, y, { 1.0f, s.x, s.y });
				}
			}

			MaterialSpec spec;
			spec.Name = name;
			spec.Color = &color;
			spec.Surface = &surface;
			spec.Normal = &normal;
			spec.Metallic = 1.0f;
			spec.Roughness = 1.0f;
			return Engine::Procedural::PrepareMaterial(spec);
		}

		int Texels(float metres, float density) { return (static_cast<int>(metres * density) + 3) / 4 * 4; }

		// --- Snow -----------------------------------------------------------------------------

		// A thin sheet over the pitch. Its alpha says how soon snow lies there: MatchLook's amount is
		// the cut, so it creeps in from the edges. The lines are laid over it: somebody sweeps them.
		PreparedMaterial PaintPitchSnow(const std::string& name, const Pitch& p)
		{
			const float x = p.HalfLength + Margin;
			const float z = p.HalfWidth + Margin;
			constexpr int W = 1024;
			const int H = Texels(2.0f * z, static_cast<float>(W) / (2.0f * x));
			TextureImage color(W, H);

			for (int py = 0; py < H; ++py)
			{
				for (int px = 0; px < W; ++px)
				{
					const float wx = (static_cast<float>(px) + 0.5f) / W * 2.0f * x - x;
					const float wz = (static_cast<float>(py) + 0.5f) / static_cast<float>(H) * 2.0f * z - z;
					const float n = Fbm(wx * 0.7f, wz * 0.7f, 5, 91u);
					const float tracks = Fbm(wx * 3.2f, wz * 3.2f, 3, 92u);
					float lies = 0.74f + 0.75f * (n - 0.5f) + 0.55f * (tracks - 0.5f) - 0.42f * Trodden(p, wx, wz);
					const float inside = std::min(p.HalfLength - std::abs(wx), p.HalfWidth - std::abs(wz));
					lies += 0.3f * (1.0f - glm::smoothstep(0.0f, 2.2f, inside));
					const float shade = 0.84f + 0.12f * n + 0.06f * Hash(px, py, 93u);
					color.Set(px, py, glm::vec3(0.93f, 0.95f, 1.0f) * shade, glm::clamp(lies, 0.0f, 1.0f));
				}
			}

			const TextureImage normal = Engine::Procedural::MakeNormalFromColor(color, 2.2f);
			MaterialSpec spec;
			spec.Name = name;
			spec.Color = &color;
			spec.Normal = &normal;
			spec.Masked = true;
			spec.Cutoff = 0.99f;
			spec.Roughness = 0.82f;
			return Engine::Procedural::PrepareMaterial(spec);
		}

		// --- Boards ---------------------------------------------------------------------------

		constexpr int AdColumns = 2;
		constexpr int AdRows = 9;
		constexpr int AdWidth = 1024;
		constexpr int AdHeight = 288;
		constexpr int AdCount = AdColumns * AdRows;
		static_assert(AdCount == BoardCount);

		struct AdCell
		{
			glm::vec2 Min;
			glm::vec2 Max;
		};

		AdCell AdUv(int ad)
		{
			ad = ((ad % AdCount) + AdCount) % AdCount;
			const glm::vec2 size(1.0f / AdColumns, 1.0f / AdRows);
			const glm::vec2 at(static_cast<float>(ad % AdColumns) * size.x, static_cast<float>(ad / AdColumns) * size.y);
			const glm::vec2 inset = size * glm::vec2(8.0f / AdWidth, 8.0f / AdHeight);
			return { at + inset, at + size - inset };
		}

		// One board. Four of them are a club's: 7 and 12 at home, 8 and 15 away.
		Picture PaintBoard(int ad, int stadium, int club, const Colours& colours, float wear)
		{
			const Colours& h = colours;
			const Colours& a = colours;
			const float W = AdWidth;
			const float H = AdHeight;
			const glm::vec3 white(0.93f, 0.92f, 0.87f);
			const glm::vec3 black(0.05f, 0.05f, 0.055f);
			Picture p(AdWidth, AdHeight, glm::vec3(0.4f));
			glm::vec3 under(0.36f, 0.31f, 0.25f); // Plywood, where the paint is off.
			float worn = 0.75f;
			const auto wall = [&](const glm::vec3& color, bool boards)
			{
				p.Each(
					[&](int x, int y, glm::vec3& c, float&)
					{
						const float grain = boards ? Fbm(static_cast<float>(x) * 0.006f, static_cast<float>(y) * 0.16f, 4, 5u + static_cast<std::uint32_t>(ad)) : Fbm(static_cast<float>(x) * 0.03f, static_cast<float>(y) * 0.03f, 4, 6u + static_cast<std::uint32_t>(ad));
						c = color * (0.7f + 0.55f * grain);
						c *= boards && y % 96 < 3 ? 0.45f : 1.0f;
					});
			};

			switch (ad)
			{
			case 0:
				p.Rect(0, 0, W, H, { 0.86f, 0.62f, 0.07f });
				p.Stripes(0, 0, W, 34, 60, 1.0f, black, { 0.86f, 0.62f, 0.07f });
				p.Stripes(0, H - 34, W, 34, 60, 1.0f, black, { 0.86f, 0.62f, 0.07f });
				p.Text("GRIPMAX", { W * 0.4f, H * 0.5f }, 128, W * 0.6f, Type::Wide, black, 0.12f);
				p.Ring({ W * 0.84f, H * 0.5f }, 76, 40, black);
				p.Ring({ W * 0.84f, H * 0.5f }, 34, 12, { 0.5f, 0.5f, 0.5f });
				break;
			case 1:
				p.Rect(0, 0, W, H, { 0.55f, 0.06f, 0.07f });
				p.Polygon({ { 0, H }, { W * 0.32f, 0 }, { W * 0.46f, 0 }, { W * 0.14f, H } }, { 0.86f, 0.2f, 0.1f });
				p.Text("FIZZARD", { W * 0.52f, H * 0.42f }, 140, W * 0.8f, Type::Poster, white, 0.22f, &black, 9);
				p.Text("SHAKE IT. BREAK IT.", { W * 0.58f, H * 0.84f }, 34, W * 0.7f, Type::Wide, { 0.98f, 0.8f, 0.25f });
				break;
			case 2:
				p.Rect(0, 0, W, H, black);
				p.Text("OKTANE", { W * 0.56f, H * 0.5f }, 150, W * 0.72f, Type::Poster, { 0.95f, 0.42f, 0.07f }, 0.18f);
				p.Polygon({ { 60, 230 }, { 130, 40 }, { 150, 130 }, { 215, 100 }, { 150, 250 }, { 140, 160 } }, { 0.98f, 0.75f, 0.12f });
				break;
			case 3:
				p.Rect(0, 0, W, H, white);
				p.Rect(0, 0, 300, H, { 0.07f, 0.25f, 0.47f });
				p.Text("CRASH", { 150, H * 0.36f }, 84, 250, Type::Poster, white);
				p.Text("101 FM", { 150, H * 0.72f }, 62, 250, Type::Poster, { 0.98f, 0.62f, 0.16f });
				p.Text("LOUDER THAN YOU", { 660, H * 0.5f }, 104, 660, Type::Poster, { 0.07f, 0.25f, 0.47f });
				break;
			case 4:
				p.Rect(0, 0, W, H, { 0.07f, 0.3f, 0.2f });
				p.Rect(16, 16, W - 32, H - 32, { 0.86f, 0.8f, 0.6f });
				p.Rect(26, 26, W - 52, H - 52, { 0.07f, 0.3f, 0.2f });
				p.Text("MRS. NAIL'S PIES", { W * 0.5f, H * 0.42f }, 104, W * 0.86f, Type::Poster, { 0.93f, 0.86f, 0.64f });
				p.Text("MOSTLY MEAT SINCE 1931", { W * 0.5f, H * 0.78f }, 38, W * 0.7f, Type::Wide, { 0.93f, 0.86f, 0.64f });
				break;
			case 5:
				p.Rect(0, 0, W, H, { 0.12f, 0.12f, 0.14f });
				p.Rect(0, H * 0.3f, W, H * 0.4f, { 0.8f, 0.79f, 0.75f });
				p.Text("BRICKHOUSE GYM", { W * 0.5f, H * 0.5f }, 88, W * 0.9f, Type::Stencil, { 0.12f, 0.12f, 0.14f });
				p.Text("NO MIRRORS", { W * 0.24f, H * 0.15f }, 36, 420, Type::Wide, { 0.86f, 0.2f, 0.12f });
				p.Text("NO REFUNDS", { W * 0.76f, H * 0.86f }, 36, 420, Type::Wide, { 0.86f, 0.2f, 0.12f });
				break;
			case 6:
				p.Rect(0, 0, W, H, { 0.9f, 0.88f, 0.8f });
				p.Text("DR. CHOPPA", { W * 0.6f, H * 0.4f }, 116, W * 0.66f, Type::Poster, { 0.75f, 0.1f, 0.12f });
				p.Text("TEETH IN, TEETH OUT", { W * 0.6f, H * 0.8f }, 42, W * 0.66f, Type::Wide, { 0.15f, 0.15f, 0.2f });

				for (int k = 0; k < 5; ++k)
				{
					const float x = 44.0f + 42.0f * static_cast<float>(k);
					p.Rect(x, 60, 36, 76, k == 3 ? glm::vec3(0.1f) : glm::vec3(1.0f), 1.0f, 3.0f);
					p.Rect(x, 146, 36, 70, k == 1 ? glm::vec3(0.85f, 0.65f, 0.15f) : glm::vec3(1.0f), 1.0f, 3.0f);
				}

				p.Ring({ 146, 140 }, 128, 10, { 0.75f, 0.1f, 0.12f });
				break;
			case 7:
				p.Rect(0, 0, W, H, h.Main);
				p.Stripes(0, H * 0.78f, W, H * 0.22f, 90, -1.2f, h.Second, h.Main * 0.7f);
				p.Text(GetTeam(club).Motto, { W * 0.5f, H * 0.42f }, 116, W * 0.92f, Type::Poster, glm::dot(h.Main, glm::vec3(0.33f)) > 0.55f ? black : white, 0.08f, &h.Second, 7);
				break;
			case 8:
				p.Rect(0, 0, W, H, a.Main);
				p.Stripes(0, 0, W, H * 0.2f, 90, 1.2f, a.Second, a.Main * 0.7f);
				p.Text(GetTeam(club).Motto, { W * 0.5f, H * 0.58f }, 116, W * 0.92f, Type::Poster, glm::dot(a.Main, glm::vec3(0.33f)) > 0.55f ? black : white, 0.08f, &a.Second, 7);
				break;
			case 9:
				p.Rect(0, 0, W, H, { 0.1f, 0.12f, 0.3f });
				p.Text("BOOTLEG", { W * 0.35f, H * 0.5f }, 120, W * 0.56f, Type::Poster, { 0.98f, 0.86f, 0.2f }, 0.15f);
				p.Text("BOOTS", { W * 0.79f, H * 0.36f }, 80, 340, Type::Wide, white);
				p.Text("ALMOST THE REAL ONES", { W * 0.79f, H * 0.72f }, 28, 370, Type::Wide, white);
				break;
			// From here on it is spray cans.
			case 10: wall({ 0.5f, 0.42f, 0.3f }, true); p.Graffiti("STRIKERS", { W * 0.5f, H * 0.5f }, 150, W * 0.86f, { 0.98f, 0.85f, 0.2f }, { 0.93f, 0.25f, 0.12f }, black, white, 3u); worn = 0.4f; break;
			case 11: wall({ 0.42f, 0.41f, 0.4f }, false); p.Graffiti("NO RULES", { W * 0.5f, H * 0.5f }, 140, W * 0.84f, { 0.6f, 0.97f, 0.9f }, { 0.1f, 0.4f, 0.75f }, { 0.04f, 0.05f, 0.18f }, { 0.95f, 0.3f, 0.55f }, 7u); worn = 0.4f; break;
			case 12: wall({ 0.3f, 0.31f, 0.33f }, true); p.Graffiti(GetTeam(club).Minion, { W * 0.5f, H * 0.5f }, 132, W * 0.84f, h.Accent, h.Main, black, glm::mix(h.Second, white, 0.6f), 11u); worn = 0.4f; break;
			case 13: wall({ 0.46f, 0.3f, 0.24f }, false); p.Graffiti("BALL DON'T LIE", { W * 0.5f, H * 0.5f }, 118, W * 0.9f, { 0.86f, 0.98f, 0.35f }, { 0.12f, 0.6f, 0.25f }, black, { 0.85f, 0.84f, 0.8f }, 13u); worn = 0.4f; break;
			case 14: wall({ 0.52f, 0.5f, 0.46f }, true); p.Graffiti("OFF THE WALL", { W * 0.5f, H * 0.5f }, 124, W * 0.9f, { 1.0f, 0.7f, 0.86f }, { 0.72f, 0.16f, 0.6f }, { 0.12f, 0.02f, 0.15f }, { 0.35f, 0.9f, 0.95f }, 17u); worn = 0.4f; break;
			case 15: wall({ 0.36f, 0.36f, 0.38f }, false); p.Graffiti(GetTeam(club).Minion, { W * 0.5f, H * 0.5f }, 132, W * 0.84f, a.Accent, a.Main, black, glm::mix(a.Second, white, 0.6f), 19u); worn = 0.4f; break;
			case 16:
				p.Rect(0, 0, W, H, { 0.78f, 0.77f, 0.72f });
				p.Text(GetStadium(stadium).Name, { W * 0.5f, H * 0.5f }, 128, W * 0.86f, Type::Stencil, { 0.14f, 0.14f, 0.15f });
				worn = 1.0f;
				break;
			default:
				p.Stripes(0, 0, W, H, 150, 1.0f, { 0.84f, 0.6f, 0.07f }, { 0.08f, 0.08f, 0.08f });
				worn = 0.95f;
				break;
			}

			p.Weather(worn * wear, under, 100u + static_cast<std::uint32_t>(ad));
			return p;
		}

		bool OfClub(int ad) { return ad == 7 || ad == 8 || ad == 12 || ad == 15; }

		// The modern grounds light their boards from behind, and look after them.
		bool Modern(int stadium) { return stadium == static_cast<int>(StadiumId::Rooftop) || stadium == static_cast<int>(StadiumId::Colosseum); }

		PreparedMaterial PaintAds(const std::string& name, int stadium)
		{
			Picture art(AdColumns * AdWidth, AdRows * AdHeight, glm::vec3(0.4f));

			for (int ad = 0; ad < AdCount; ++ad)
			{
				if (OfClub(ad))
				{
					continue;
				}

				const Picture p = PaintBoard(ad, stadium, 0, {}, Modern(stadium) ? 0.55f : 1.0f);

				for (int y = 0; y < AdHeight; ++y)
				{
					for (int x = 0; x < AdWidth; ++x)
					{
						art.Blend((ad % AdColumns) * AdWidth + x, (ad / AdColumns) * AdHeight + y, p.Get(x, y), 1.0f);
					}
				}
			}

			const TextureImage image = art.ToImage();
			const TextureImage surface = Engine::Procedural::MakeSurfaceFromColor(image, 0.6f, 0.25f, false, 3u);
			MaterialSpec spec;
			spec.Name = name;
			spec.Color = &image;
			spec.Surface = &surface;
			spec.Metallic = 1.0f;
			spec.Roughness = 1.0f;

			if (Modern(stadium))
			{
				spec.Emissive = &image;
				spec.EmissiveFactor = glm::vec3(0.9f);
			}

			return Engine::Procedural::PrepareMaterial(spec);
		}

		// --- The kit of boards, fences and goals -------------------------------------------------

		// The same for every size of pitch.
		constexpr float WallHeight = Pitch{}.WallHeight;
		constexpr float RoofHeight = Pitch{}.RoofHeight;
		constexpr float CornerRadius = Pitch{}.CornerRadius;

		// Everything stands with its left end at the origin and runs along +x as somebody on the pitch
		// reads it; the pitch is on its +z side. A corner turns about the origin, from -z to +x.
		constexpr float Thick = 0.14f;
		constexpr float Kick = 0.36f; // The camera's side: low, with rails above it.
		constexpr float FenceAt = -0.055f;
		constexpr std::array<float, 2> FenceRails{ 3.9f, 6.5f };

		glm::vec3 OnCorner(float share, float y, float out)
		{
			const float a = 0.5f * Pi * share;
			return { std::sin(a) * (CornerRadius + out), y, -std::cos(a) * (CornerRadius + out) };
		}

		void BoardBody(FlatMesh& mesh, float length, float top)
		{
			const glm::vec3 up(0, 1, 0);
			const glm::vec3 back(0, 0, -1);
			mesh.Quad({ 0, top, 0 }, { length, top, 0 }, { length, top, -Thick }, { 0, top, -Thick }, SteelBright, &up);
			mesh.Quad({ 0, 0, -Thick }, { length, 0, -Thick }, { length, top, -Thick }, { 0, top, -Thick }, WoodDark, &back);
			// A rib behind every joint.
			const glm::vec3 foot(0, 0, -Thick - 0.05f);
			Bar(mesh, foot, foot + glm::vec3(0, top, 0), 0.05f, SteelDark);
			Bar(mesh, foot + glm::vec3(0, top * 0.8f, 0), foot + glm::vec3(0, 0.02f, -0.55f * top), 0.03f, SteelDark);
		}

		constexpr int CornerPieces = 8;

		void CornerBody(FlatMesh& mesh, float top)
		{
			const glm::vec3 up(0, 1, 0);

			for (int k = 0; k < CornerPieces; ++k)
			{
				const float a = static_cast<float>(k) / CornerPieces;
				const float b = static_cast<float>(k + 1) / CornerPieces;
				const glm::vec3 outward = OnCorner((a + b) * 0.5f, 0.0f, 0.0f);
				mesh.Quad(OnCorner(a, top, 0), OnCorner(b, top, 0), OnCorner(b, top, Thick), OnCorner(a, top, Thick), SteelBright, &up);
				mesh.Quad(OnCorner(a, 0, Thick), OnCorner(b, 0, Thick), OnCorner(b, top, Thick), OnCorner(a, top, Thick), WoodDark, &outward);
			}
		}

		// What is painted on them; a strip of the same picture on the low ones.
		float FaceTop(const AdCell& cell, bool low) { return low ? glm::mix(cell.Max.y, cell.Min.y, 0.42f) : cell.Min.y; }

		void BoardFace(UvMesh& mesh, float length, float top, const AdCell& cell, bool low)
		{
			const float cut = FaceTop(cell, low);
			mesh.Quad({ 0, 0, 0 }, { length, 0, 0 }, { length, top, 0 }, { 0, top, 0 }, { cell.Min.x, cell.Max.y }, cell.Max, { cell.Max.x, cut }, { cell.Min.x, cut });
		}

		void CornerFace(UvMesh& mesh, float top, const AdCell& cell, bool low)
		{
			const float cut = FaceTop(cell, low);

			for (int k = 0; k < CornerPieces; ++k)
			{
				const float a = static_cast<float>(k) / CornerPieces;
				const float b = static_cast<float>(k + 1) / CornerPieces;
				const float ua = glm::mix(cell.Min.x, cell.Max.x, a);
				const float ub = glm::mix(cell.Min.x, cell.Max.x, b);
				mesh.Quad(OnCorner(a, 0, 0), OnCorner(b, 0, 0), OnCorner(b, top, 0), OnCorner(a, top, 0), { ua, cell.Max.y }, { ub, cell.Max.y }, { ub, cut }, { ua, cut });
			}
		}

		// Open lines: boards set back behind the run-off, leaning.
		constexpr float OpenHigh = 0.92f;
		constexpr float OpenLean = 0.2f;

		void OpenBody(FlatMesh& props, float length)
		{
			const glm::vec3 out(0, 0, -1);
			const glm::vec3 along(1, 0, 0);
			const glm::vec3 up(0, 1, 0);
			const glm::vec3 left = -along;
			const glm::vec3 to = along * length;
			const glm::vec3 top = out * OpenLean + up * OpenHigh;
			const glm::vec3 foot = up * 0.05f;
			const glm::vec3 thick = out * 0.05f;
			props.Quad(foot + thick, to + foot + thick, to + top + thick, top + thick, WoodDark, &out);
			props.Quad(top, to + top, to + top + thick, top + thick, Steel, &up);
			props.Quad(foot, top, top + thick, foot + thick, Steel, &left);
			props.Quad(to + foot, to + top, to + top + thick, to + foot + thick, Steel, &along);

			for (const float t : { 0.2f, 0.8f })
			{
				const glm::vec3 at = to * t + out * 0.08f;
				Bar(props, at + up * (OpenHigh * 0.75f) + out * OpenLean * 0.7f, at + out * 0.6f, 0.022f, Steel);
				Bar(props, at, at + out * 0.6f, 0.022f, Steel);
			}
		}

		void OpenFace(UvMesh& mesh, float length, const AdCell& cell)
		{
			mesh.Quad({ 0, 0.05f, 0 }, { length, 0.05f, 0 }, { length, OpenHigh, -OpenLean }, { 0, OpenHigh, -OpenLean }, { cell.Min.x, cell.Max.y }, cell.Max, { cell.Max.x, cell.Min.y }, cell.Min);
		}

		// Posts, rails and netting up to the roof.
		void Fence(FlatMesh& props, UvMesh& netting, float length)
		{
			Tube(props, { 0, 0, -0.075f }, { 0, RoofHeight, -0.075f }, 0.055f, 12, SteelDark);
			Tube(props, { 0, RoofHeight, FenceAt }, { length, RoofHeight, FenceAt }, 0.04f, 8, SteelDark);
			const float high = RoofHeight - WallHeight;
			netting.Quad({ 0, WallHeight, FenceAt }, { length, WallHeight, FenceAt }, { length, RoofHeight, FenceAt }, { 0, RoofHeight, FenceAt }, { 0, 0 }, { length, 0 }, { length, -high }, { 0, -high });

			for (const float y : FenceRails)
			{
				Tube(props, { 0, y, FenceAt }, { length, y, FenceAt }, 0.018f, 6, SteelDark, false);
			}
		}

		void FenceCorner(FlatMesh& props, UvMesh& netting)
		{
			constexpr int Steps = 10;
			const float high = RoofHeight - WallHeight;

			for (const float share : { 0.0f, 0.5f, 1.0f })
			{
				Tube(props, OnCorner(share, 0, 0.075f), OnCorner(share, RoofHeight, 0.075f), 0.055f, 12, SteelDark);
			}

			for (int k = 0; k < Steps; ++k)
			{
				const float a = static_cast<float>(k) / Steps;
				const float b = static_cast<float>(k + 1) / Steps;
				const float ua = a * 0.5f * Pi * CornerRadius;
				const float ub = b * 0.5f * Pi * CornerRadius;
				Tube(props, OnCorner(a, RoofHeight, -FenceAt), OnCorner(b, RoofHeight, -FenceAt), 0.04f, 8, SteelDark);
				netting.Quad(OnCorner(a, WallHeight, -FenceAt), OnCorner(b, WallHeight, -FenceAt), OnCorner(b, RoofHeight, -FenceAt), OnCorner(a, RoofHeight, -FenceAt), { ua, 0 }, { ub, 0 }, { ub, -high }, { ua, -high });

				for (const float y : FenceRails)
				{
					Tube(props, OnCorner(a, y, -FenceAt), OnCorner(b, y, -FenceAt), 0.018f, 6, SteelDark, false);
				}
			}
		}

		// Over the low boards.
		void Rails(FlatMesh& props, float length)
		{
			Tube(props, { 0, Kick, FenceAt }, { 0, WallHeight, FenceAt }, 0.035f, 8, Steel);
			Tube(props, { 0, 0.82f, FenceAt }, { length, 0.82f, FenceAt }, 0.02f, 8, Steel);
			Tube(props, { 0, WallHeight, FenceAt }, { length, WallHeight, FenceAt }, 0.035f, 8, SteelBright);
		}

		void RailsCorner(FlatMesh& props)
		{
			constexpr int Steps = 10;

			for (const float share : { 0.0f, 0.5f, 1.0f })
			{
				Tube(props, OnCorner(share, Kick, -FenceAt), OnCorner(share, WallHeight, -FenceAt), 0.035f, 8, Steel);
			}

			for (int k = 0; k < Steps; ++k)
			{
				const float a = static_cast<float>(k) / Steps;
				const float b = static_cast<float>(k + 1) / Steps;
				Tube(props, OnCorner(a, 0.82f, -FenceAt), OnCorner(b, 0.82f, -FenceAt), 0.02f, 8, Steel);
				Tube(props, OnCorner(a, WallHeight, -FenceAt), OnCorner(b, WallHeight, -FenceAt), 0.035f, 8, SteelBright);
			}
		}

		// The fence over a goalmouth, the middle of the goal line at the origin. It comes down from the
		// roof to the rail towards the camera, which looks over the nearer half into the goal.
		void MouthFence(FlatMesh& props, UvMesh& netting, const Pitch& p, float side)
		{
			const float x = side * 0.055f;
			const float w = p.GoalHalfWidth + p.PostRadius;
			const float from = p.GoalHeight + p.PostRadius + 0.02f;
			const float low = std::max(WallHeight, from + 0.05f);
			Tube(props, { x, RoofHeight, -w }, { x, low, w }, 0.04f, 8, SteelDark);

			for (const float y : FenceRails)
			{
				Tube(props, { x, y, -w }, { x, y, w - 2.0f * w * (y - low) / (RoofHeight - low) }, 0.018f, 6, SteelDark, false);
			}

			netting.Quad({ x, from, -w }, { x, from, w }, { x, low, w }, { x, RoofHeight, -w }, { 0, 0 }, { 2 * w, 0 }, { 2 * w, from - low }, { 0, from - RoofHeight }, { -side, 0, 0 });
			// Beside the far post up to the roof, beside the near one no higher than the bar.
			Tube(props, { x + side * 0.05f, 0.0f, -w - 0.08f }, { x + side * 0.05f, RoofHeight, -w - 0.08f }, 0.055f, 12, SteelDark);
			Tube(props, { x + side * 0.05f, 0.0f, w + 0.08f }, { x + side * 0.05f, low, w + 0.08f }, 0.035f, 12, Steel);

			// And round the back of the net, waist high: the ball does not get away there either.
			const float back = side * (p.GoalDepth + 0.3f);
			Tube(props, { back, 0.55f, -w - 0.3f }, { back, 0.55f, w + 0.3f }, 0.035f, 8, Steel);
			Tube(props, { back, 0.0f, -w - 0.3f }, { back, 0.55f, -w - 0.3f }, 0.035f, 8, Steel);
			Tube(props, { back, 0.0f, w + 0.3f }, { back, 0.55f, w + 0.3f }, 0.035f, 8, Steel);
		}

		// The goal over +x, the middle of its line at the origin.
		void GoalFrame(UvMesh& mesh, const Pitch& p)
		{
			const float r = p.PostRadius;
			const auto pipe = [&](const glm::vec3& a, const glm::vec3& b, float radius, bool round)
			{
				FlatMesh tube;
				Tube(tube, a, b, radius, 24, 0);
				const glm::vec3 along = glm::normalize(b - a);
				const glm::mat3 basis = Engine::Procedural::Basis(along, std::abs(along.y) < 0.9f ? glm::vec3(0, 1, 0) : glm::vec3(1, 0, 0));
				const auto& v = tube.Vertices();

				for (std::size_t i = 0; i + 2 < v.size(); i += 3)
				{
					UvMesh::Vertex out[3];

					for (std::size_t k = 0; k < 3; ++k)
					{
						const glm::vec3 d = v[i + k].Position - a;
						const float turn = std::atan2(glm::dot(d, basis[2]), glm::dot(d, basis[1])) / (2.0f * Pi);
						out[k] = { v[i + k].Position, v[i + k].Normal, { turn, glm::dot(d, along) } };
					}

					// Across the seam.
					for (std::size_t k = 1; k < 3; ++k)
					{
						out[k].Uv.x += out[k].Uv.x - out[0].Uv.x > 0.5f ? -1.0f : out[k].Uv.x - out[0].Uv.x < -0.5f ? 1.0f : 0.0f;
					}

					mesh.Tri(out[0], out[1], out[2]);
				}

				if (round)
				{
					// A ball at each end closes the joint.
					for (const glm::vec3& end : { a, b })
					{
						FlatMesh ball;
						constexpr int Rings = 8;
						std::vector<glm::vec2> profile;

						for (int k = 0; k <= Rings; ++k)
						{
							const float t = Pi * static_cast<float>(k) / Rings - 0.5f * Pi;
							profile.emplace_back(std::cos(t) * radius * 1.002f, std::sin(t) * radius * 1.002f);
						}

						ball.Lathe(profile, 20, 0, end);

						for (std::size_t i = 0; i + 2 < ball.Vertices().size(); i += 3)
						{
							const auto vertex = [&](std::size_t k)
							{
								const glm::vec3 q = ball.Vertices()[i + k].Position;
								const glm::vec3 n = glm::normalize(q - end);
								return UvMesh::Vertex{ q, n, { n.x * 0.3f, n.y * 0.3f + n.z * 0.2f } };
							};
							mesh.Tri(vertex(0), vertex(1), vertex(2));
						}
					}
				}
			};
			const float h = p.GoalHeight;
			const float w = p.GoalHalfWidth;
			pipe({ 0, 0.0f, -w }, { 0, h, -w }, r, false);
			pipe({ 0, 0.0f, w }, { 0, h, w }, r, false);
			pipe({ 0, h, -w }, { 0, h, w }, r, true);
			// The frame behind: back along the top, down to the ground, and round its foot.
			const float thin = 0.024f;
			const float top = p.GoalDepth * 0.42f;
			const float back = p.GoalDepth;

			for (const float way : { -1.0f, 1.0f })
			{
				pipe({ 0, h, way * w }, { top, h, way * w }, thin, true);
				pipe({ top, h, way * w }, { back, thin, way * w }, thin, true);
				pipe({ 0, thin, way * w }, { back, thin, way * w }, thin, false);
			}

			pipe({ back, thin, -w }, { back, thin, w }, thin, true);
			pipe({ top, h, -w }, { top, h, w }, thin * 0.8f, false);
		}

		// Its pole on the corner, the cloth in the colour of that end's side.
		void CornerFlag(FlatMesh& mesh, int swatch)
		{
			Tube(mesh, { 0, 0, 0 }, { 0, 1.5f, 0 }, 0.016f, 10, GoalWhite);
			mesh.Cylinder({ 0, 1.51f, 0 }, { 0, 1, 0 }, 0.024f, 0.02f, 10, GoalWhite, GoalWhite, true);
			constexpr int N = 6;

			for (int k = 0; k < N; ++k)
			{
				const auto edge = [](int i) { return 0.4f * static_cast<float>(i) / N; };
				const auto wave = [](int i) { return 0.035f * std::sin(static_cast<float>(i) * 1.3f) * static_cast<float>(i) / N; };
				const float a = edge(k) + 0.016f;
				const float b = edge(k + 1) + 0.016f;
				const glm::vec3 q[4] = { { a, 1.18f, wave(k) }, { b, 1.18f, wave(k + 1) }, { b, 1.48f, wave(k + 1) }, { a, 1.48f, wave(k) } };
				const glm::vec3 front(0, 0, 1);
				const glm::vec3 back(0, 0, -1);
				mesh.Quad(q[0], q[1], q[2], q[3], swatch, &front);
				const glm::vec3 off(0, 0, -0.004f);
				mesh.Quad(q[0] + off, q[1] + off, q[2] + off, q[3] + off, swatch, &back);
			}
		}

		PreparedMaterial PaintNetting(const std::string& name)
		{
			// Chain link: eight diamonds to a metre.
			Picture net(512, 512, glm::vec3(0.42f, 0.43f, 0.44f), 0.0f);
			net.Each(
				[](int x, int y, glm::vec3& c, float& alpha)
				{
					const float u = (static_cast<float>(x) + 0.5f) / 64.0f;
					const float v = (static_cast<float>(y) + 0.5f) / 64.0f;
					const float a = std::abs(glm::fract(u + v) - 0.5f);
					const float b = std::abs(glm::fract(u - v) - 0.5f);
					const float d = std::min(a, b) * 64.0f / 1.4142f;
					alpha = 1.0f - glm::smoothstep(1.6f, 2.9f, d);
					c *= 0.75f + 0.5f * (a < b ? 1.0f : 0.4f);
				});
			const TextureImage image = net.ToImage();
			MaterialSpec spec;
			spec.Name = name;
			spec.Color = &image;
			spec.Roughness = 0.45f;
			spec.Metallic = 0.6f;
			spec.DoubleSided = true;
			PreparedMaterial made = Engine::Procedural::PrepareMaterial(spec);
			made.Desc.Blend = Engine::MaterialBlend::Transparent;
			made.Desc.Rain = Engine::SurfaceRain::None;
			return made;
		}

		PreparedMaterial PaintGoal(const std::string& name)
		{
			Picture paint(256, 256, glm::vec3(0.92f, 0.92f, 0.89f));
			paint.Each(
				[](int x, int y, glm::vec3& c, float&)
				{
					const float u = static_cast<float>(x) / 256.0f;
					const float v = static_cast<float>(y) / 256.0f;
					c *= 0.93f + 0.1f * TileFbm(u, v, 4, 4, 7u);
					const float chip = TileFbm(u, v, 24, 3, 8u);
					c = chip > 0.72f ? glm::mix(glm::vec3(0.36f, 0.24f, 0.17f), glm::vec3(0.5f, 0.48f, 0.45f), Hash(x, y, 9u)) : c;
				});
			return FromPicture(name, paint.ToImage(), 0.4f, 0.36f, 0.3f);
		}

		// Beside a goal, where the boards stop.
		void BoardEnd(FlatMesh& mesh)
		{
			for (const float way : { -1.0f, 1.0f })
			{
				const glm::vec3 out(way, 0, 0);
				mesh.Quad({ 0, 0, 0 }, { 0, 0, -Thick }, { 0, WallHeight, -Thick }, { 0, WallHeight, 0 }, Steel, &out);
			}
		}

		void BuildKit(Swim::AssetBaker::ModelBuilder& model, int stadium)
		{
			const auto material = [&](const char* key) { return model.AddMaterial(GetGroundMaterial(stadium, key)); };
			const std::uint32_t props = material("Props");
			const std::uint32_t netting = material("Netting");
			const std::uint32_t boards = material("Boards");
			const std::uint32_t club = material("Club Board");
			const std::uint32_t goal = material("Goal");
			const auto body = [&](const std::string& name, const auto& build)
			{
				FlatMesh mesh;
				build(mesh);
				model.AddNode(name, model.AddMesh(name, Weld(mesh.ToMeshData()), props));
			};
			const auto fence = [&](const std::string& name, const auto& build)
			{
				FlatMesh mesh;
				UvMesh net;
				build(mesh, net);
				const std::uint32_t made = model.AddMesh(name, Weld(mesh.ToMeshData()), props);
				model.AddPart(made, Weld(net.ToMeshData()), netting);
				model.AddNode(name, made);
			};
			body("Board", [](FlatMesh& m) { BoardBody(m, BoardLength, WallHeight); });
			body("Low Board", [](FlatMesh& m) { BoardBody(m, BoardLength, Kick); });
			body("Corner", [](FlatMesh& m) { CornerBody(m, WallHeight); });
			body("Low Corner", [](FlatMesh& m) { CornerBody(m, Kick); });
			body("Open Board", [](FlatMesh& m) { OpenBody(m, OpenBoardLength); });
			body("Board End", BoardEnd);
			body("Rails", [](FlatMesh& m) { Rails(m, FenceLength); });
			body("Rails Corner", RailsCorner);
			body("Ledge", [](FlatMesh& m) { Tube(m, { 0, WallHeight, FenceAt }, { FenceLength, WallHeight, FenceAt }, 0.04f, 8, SteelDark); });
			fence("Fence", [](FlatMesh& m, UvMesh& net) { Fence(m, net, FenceLength); });
			fence("Fence Corner", FenceCorner);

			for (const GoalSize size : { GoalSize::Small, GoalSize::Street, GoalSize::Large, GoalSize::Full })
			{
				MatchRules rules;
				rules.Goals = size;
				const Pitch p = MakePitch(rules);
				const std::string wide = std::to_string(static_cast<int>(std::round(p.GoalHalfWidth * 100.0f)));
				fence("Mouth Left " + wide, [&](FlatMesh& m, UvMesh& net) { MouthFence(m, net, p, -1.0f); });
				fence("Mouth Right " + wide, [&](FlatMesh& m, UvMesh& net) { MouthFence(m, net, p, 1.0f); });
				UvMesh frame;
				GoalFrame(frame, p);
				model.AddNode("Goal " + wide, model.AddMesh("Goal " + wide, Weld(frame.ToMeshData()), goal));
			}

			// The faces, and one that shows a whole picture: a club's own.
			for (int k = 0; k <= AdCount; ++k)
			{
				const bool whole = k == AdCount;

				if (!whole && GetClubBoard(k) != ClubBoard::None)
				{
					continue;
				}

				const AdCell cell = whole ? AdCell{ glm::vec2(0.0f), glm::vec2(1.0f) } : AdUv(k);
				const auto face = [&](const char* kind, const auto& build)
				{
					UvMesh mesh;
					build(mesh);
					const std::string name = kind + (whole ? std::string("Club") : std::to_string(k));
					model.AddNode(name, model.AddMesh(name, mesh.ToMeshData(), whole ? club : boards));
				};
				face("Face ", [&](UvMesh& m) { BoardFace(m, BoardLength, WallHeight, cell, false); });
				face("Low Face ", [&](UvMesh& m) { BoardFace(m, BoardLength, Kick, cell, true); });
				face("Corner Face ", [&](UvMesh& m) { CornerFace(m, WallHeight, cell, false); });
				face("Low Corner Face ", [&](UvMesh& m) { CornerFace(m, Kick, cell, true); });
				face("Open Face ", [&](UvMesh& m) { OpenFace(m, OpenBoardLength, cell); });
			}

			for (const bool home : { true, false })
			{
				FlatMesh flag;
				CornerFlag(flag, home ? HomeMain : AwayMain);
				model.AddNode(home ? "Flag Home" : "Flag Away", AddFlat(model, home ? "Flag Home" : "Flag Away", stadium, "Props", flag));
			}
		}

		// --- Words on the floor -----------------------------------------------------------------

		constexpr float WordTexels = 220.0f; // To a capital's height.

		// Its size in texels, whole blocks of four.
		glm::ivec2 SizeOf(const Mask& mask) { return { (mask.Width + 3) / 4 * 4, (mask.Height + 3) / 4 * 4 }; }

		// White, for the match to colour; its alpha is what is left of the paint.
		// `middle`: where it lies along the usual pitch; `high`: a capital there, in metres.
		PreparedMaterial PaintWord(const std::string& text, int stadium, float middle, float high)
		{
			const Pitch p = MakePitch({});
			const Mask mask = Letter(text, WordTexels, HasCourt(stadium) ? Type::Poster : Type::Stencil);
			const glm::ivec2 size = SizeOf(mask);
			TextureImage color(size.x, size.y);

			for (int y = 0; y < size.y; ++y)
			{
				for (int x = 0; x < size.x; ++x)
				{
					const float wx = middle + (static_cast<float>(x) - static_cast<float>(size.x) * 0.5f) * high / WordTexels;
					const float wz = (static_cast<float>(y) - static_cast<float>(size.y) * 0.5f) * high / WordTexels;
					const float mid = Fbm(wx * 0.9f, wz * 0.9f, 4, 12u);
					const float eaten = Eaten(WearOf(stadium), Trodden(p, wx, wz), Fbm(wx * 9.0f, wz * 9.0f, 3, 13u), mid, Noise(wx * 70.0f, wz * 70.0f, 14u));
					color.Set(x, y, glm::vec3(0.8f + 0.25f * mid), mask.At(x, y) * eaten);
				}
			}

			MaterialSpec spec;
			spec.Name = text;
			spec.Color = &color;
			spec.Roughness = 0.65f;
			PreparedMaterial made = Engine::Procedural::PrepareMaterial(spec);
			made.Desc.Blend = Engine::MaterialBlend::Transparent;
			return made;
		}

		// A straight bit of a line, with bare floor at either side.
		PreparedMaterial PaintLine(const Painter& painter)
		{
			constexpr int Width = 2048;
			constexpr int Height = 84;
			TextureImage color(Width, Height);

			for (int y = 0; y < Height; ++y)
			{
				const float across = ((static_cast<float>(y) + 0.5f) / Height - 0.5f) * LineWidth * LineRoom;

				for (int x = 0; x < Width; ++x)
				{
					const Spot spot = painter.Paint(2.0f + static_cast<float>(x) * LineTile / Width, 2.0f + across, LineTile / Width);
					const float wobble = 0.012f * (Fbm(static_cast<float>(x) * 0.035f, across * 9.0f, 3, 13u) - 0.5f);
					color.Set(x, y, spot.Color, spot.Paint * (1.0f - glm::smoothstep(-0.004f, 0.004f, std::abs(across) - LineWidth * 0.5f - wobble)));
				}
			}

			MaterialSpec spec;
			spec.Name = "Line";
			spec.Color = &color;
			spec.Roughness = 0.62f;
			PreparedMaterial made = Engine::Procedural::PrepareMaterial(spec);
			made.Desc.Blend = Engine::MaterialBlend::Transparent;
			return made;
		}

		// Flat, a capital a metre high. `side`: -1 left of the circle, 1 right of it, 0 inside.
		void AddWord(Swim::AssetBaker::Baker& baker, const std::string& name, const std::string& text, int stadium, int side)
		{
			AddPainted(baker, name, { .Surface = false, .Normal = false, .Alpha = true },
				[=]
				{
					const float wide = static_cast<float>(SizeOf(Letter(text, WordTexels, HasCourt(stadium) ? Type::Poster : Type::Stencil)).x) / WordTexels;
					const auto [middle, high] = PlaceWord(MakePitch({}), side, wide);
					return PaintWord(text, stadium, middle, high);
				});
			baker.AddModel("Models/" + name + ".glb",
				[=](Swim::AssetBaker::ModelBuilder& model)
				{
					const glm::vec2 half = glm::vec2(SizeOf(Letter(text, WordTexels, HasCourt(stadium) ? Type::Poster : Type::Stencil))) * 0.5f / WordTexels;
					UvMesh sheet;
					sheet.Quad({ -half.x, 0, half.y }, { half.x, 0, half.y }, { half.x, 0, -half.y }, { -half.x, 0, -half.y }, { 0, 1 }, { 1, 1 }, { 1, 0 }, { 0, 0 });
					model.AddNode("Word", model.AddMesh("Word", sheet.ToMeshData(), model.AddMaterial("Materials/" + name + ".swimmat")));
				});
		}

	} // namespace

	void AddPitches(Swim::AssetBaker::Baker& baker)
	{
		for (int stadium = 0; stadium < StadiumCount; ++stadium)
		{
			const std::string folder = "Grounds/" + std::string(GetGroundFolder(stadium)) + "/";
			const bool court = HasCourt(stadium);

			for (const GroundSize size : { GroundSize::Small, GroundSize::Medium, GroundSize::Large })
			{
				AddPainted(baker, folder + "Floor " + std::string(GetSizeName(size)), {},
					[=]
					{
						const Pitch p = GetBakedPitch(stadium, size);
						const glm::vec2 half(p.HalfLength + Margin, p.HalfWidth + Margin);
						// So many texels in all: a small pitch is seen from close up.
						const float density = std::min({ 90.0f, std::sqrt(9.0e6f / (4.0f * half.x * half.y)), 4096.0f / (2.0f * half.x) });
						return PaintTile("Floor", { p, stadium }, { -half, half, Texels(2.0f * half.x, density), Texels(2.0f * half.y, density) });
					});
				baker.AddModel(GetSheetFile(stadium, size),
					[=](Swim::AssetBaker::ModelBuilder& model)
					{
						const Pitch usual = GetBakedPitch(stadium, size);
						std::vector<Pitch> pitches{ usual };
						const std::string floor = "Floor " + std::string(GetSizeName(size));
						const std::map<std::string, std::string> looks{ { "Floor", floor }, { "Swept", floor }, { "Lines", "Line" }, { "Boxes", "Box" }, { "Circle", "Circle" } };

						if (size == GroundSize::Small)
						{
							// Mayhem has larger goals on the same pitch.
							MatchRules rules;
							rules.Goals = GoalSize::Large;
							const Pitch large = MakePitch(rules);
							Pitch& other = pitches.emplace_back(usual);
							other.GoalHalfWidth = large.GoalHalfWidth;
							other.GoalHeight = large.GoalHeight;
							other.GoalDepth = large.GoalDepth;
						}

						for (const Pitch& p : pitches)
						{
							for (const PitchSheet& sheet : LaySheets(stadium, p, usual))
							{
								const std::string name = sheet.Name + GetMeasures(p);
								model.AddNode(name, model.AddMesh(name, sheet.Mesh, model.AddMaterial(GetGroundMaterial(stadium, looks.at(sheet.Name)))));
							}
						}
					});
			}

			// Lines are strips of it: which part of a floor the paint lay on does not show.
			const Pitch p = MakePitch({});
			AddPainted(baker, folder + "Line", { .Surface = false, .Normal = false, .Alpha = true }, [=] { return PaintLine({ p, stadium, Layer::Line }); });

			if (court)
			{
				AddPainted(baker, folder + "Circle", {}, [=] { return PaintTile("Circle", { p, stadium, Layer::Circle }, { glm::vec2(-CircleRoom * 0.5f), glm::vec2(CircleRoom * 0.5f), 1280, 1280 }); });
				// The left end's, from the goal line inwards.
				AddPainted(baker, folder + "Box", {}, [=] { return PaintTile("Box", { p, stadium, Layer::Box }, { { -p.HalfLength, -BoxRoom.y * 0.5f }, { -p.HalfLength + BoxRoom.x, BoxRoom.y * 0.5f }, 1024, 2160 }); });
			}

			AddPainted(baker, folder + "Boards", { .Normal = false, .Glow = Modern(stadium) }, [=] { return PaintAds("Boards", stadium); });
			Engine::MaterialAsset own;
			own.BaseColor = glm::vec4(1.0f);
			own.Rain = Engine::MaterialRain::World;
			own.Emissive = glm::vec3(Modern(stadium) ? 0.9f : 0.0f);
			AddMaterial(baker, "Materials/" + folder + "Club Board.swimmat", own);
			baker.AddModel("Models/" + folder + "Pitch.glb", [=](Swim::AssetBaker::ModelBuilder& model) { BuildKit(model, stadium); });

			// The first is a club's.
			const std::vector<std::string> words = GetFloorWords(stadium, 0);

			for (std::size_t k = 1; k < words.size(); ++k)
			{
				AddWord(baker, words[k], words[k].substr(words[k].rfind(' ') + 1), stadium, k == 1 ? -1 : 1);
			}
		}

		AddPainted(baker, "Grounds/Shared/Netting", { .Surface = false, .Normal = false, .Alpha = true }, [] { return PaintNetting("Netting"); });
		AddPainted(baker, "Grounds/Shared/Goal", {}, [] { return PaintGoal("Goal"); });

		for (const GroundSize size : { GroundSize::Small, GroundSize::Medium, GroundSize::Large })
		{
			AddPainted(baker, "Grounds/Shared/SnowPitch " + std::string(GetSizeName(size)), { .Surface = false, .Alpha = true }, [size] { return PaintPitchSnow("Snow", GetBakedPitch(0, size)); });
		}
	}

	void AddClubBoards(Swim::AssetBaker::Baker& baker)
	{
		for (int ad = 0; ad < AdCount; ++ad)
		{
			const ClubBoard board = GetClubBoard(ad);

			if (board == ClubBoard::None)
			{
				continue;
			}

			const bool home = board == ClubBoard::HomeMotto || board == ClubBoard::HomeWall;
			const bool motto = board == ClubBoard::HomeMotto || board == ClubBoard::AwayMotto;
			EachClub(home, [&](int team, bool swapped) { baker.AddPhoto(GetClubPicture(team, std::string(home ? "Home" : "Away") + (motto ? " Motto" : " Wall"), swapped), [=] { return ToPicture(PaintBoard(ad, 0, team, ColoursIn(team, swapped), 0.8f).ToImage()); }, 88); });
		}
	}

	void AddClubWord(Swim::AssetBaker::Baker& baker, int club)
	{
		for (int stadium = 0; stadium < StadiumCount; ++stadium)
		{
			AddWord(baker, GetFloorWords(stadium, club)[0], GetTeam(club).Short, stadium, 0);
		}
	}

} // namespace SuperStrikers::Bake

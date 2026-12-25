#include "Tools/Bake/Bake.h"

#include "Tools/Bake/Paint.h"

#include "Engine/Runtime/Procedural/SurfaceTextures.h"
#include "Engine/Runtime/Spawning.h"

#include <functional>
#include <utility>
#include <vector>

// The pictures and materials of Port Feline: walls, ground, neon signs, the far shore.
namespace ManCat::Bake
{

	namespace
	{

		// The three facades, 24 m x 28 m of wall each, cut from the shared facade atlas: brick,
		// dressed stone and curtain-wall glass with their own relief, grime and lit rooms.
		void MakeFacades(Pictures& out)
		{
			constexpr int Module = 1024;
			const Engine::Procedural::FacadeImages atlas = Engine::Procedural::MakeFacades(glm::vec3(0.4f, 0.42f, 0.44f), 0.2f, 1939u, Module);
			const auto cut = [&](const Engine::Procedural::TextureImage& from, int style, const std::string& name)
			{
				const int w = from.Width / Engine::Procedural::FacadeColumns;
				const int h = from.Height / Engine::Procedural::FacadeRows;
				const int x0 = (style % Engine::Procedural::FacadeColumns) * w;
				const int y0 = (style / Engine::Procedural::FacadeColumns) * h;
				Picture tile;
				tile.Width = std::uint32_t(w);
				tile.Height = std::uint32_t(h);
				tile.Rgba.resize(std::size_t(w) * h * 4);

				for (int y = 0; y < h; ++y)
				{
					const auto* row = from.Pixels.data() + (std::size_t(y0 + y) * from.Width + x0) * 4;
					std::copy(row, row + std::size_t(w) * 4, tile.Rgba.data() + std::size_t(y) * w * 4);
				}

				out.emplace("" + name, std::move(tile));
			};

			for (const auto& [style, name] : { std::pair{ 1, "Brick" }, std::pair{ 5, "Concrete" }, std::pair{ 0, "Glass" } })
			{
				cut(atlas.Color, style, std::string(name) + "Base");
				cut(atlas.Surface, style, std::string(name) + "Surface");
				cut(atlas.Normal, style, std::string(name) + "Normal");
				cut(atlas.Emissive, style, std::string(name) + "Glow");
			}
		}

		void MakeSurface(Pictures& out, const char* name, const std::function<void(float, float, glm::vec3&, float&, float&)>& shade,
			std::uint32_t size = 512)
		{
			Image base(size, size);
			Image surface(size, size);

			for (std::uint32_t y = 0; y < size; ++y)
			{
				for (std::uint32_t x = 0; x < size; ++x)
				{
					glm::vec3 c(0.5f);
					float rough = 0.8f;
					float metal = 0.0f;
					shade(float(x) / float(size), float(y) / float(size), c, rough, metal);
					base.Set(x, y, c);
					surface.Surface(x, y, rough, metal);
				}
			}

			out.emplace(std::string(name) + "Base", std::move(base.Data));
			out.emplace(std::string(name) + "Surface", std::move(surface.Data));
		}

		void MakeTextures(Pictures& out)
		{
			MakeFacades(out);
			// Ground textures carry no puddles (those are scattered decals, so nothing repeats) and
			// cover a lot of ground per tile, with per-slab tone so the grid never reads as a grid.
			MakeSurface(out, "Roof", [](float u, float v, glm::vec3& c, float& r, float& m) {
				// Tar and gravel: grit, darker tar patches, faint streaks of grime.
				const float n = Fbm(u * 24.0f, v * 24.0f, 24, 3);
				const float patch = std::clamp((Fbm(u * 3.0f, v * 3.0f, 3, 8) - 0.45f) * 3.0f, 0.0f, 1.0f);
				const float grit = Hash(int(u * 1024.0f), int(v * 1024.0f), 4);
				const float stone = grit > 0.93f ? 1.0f : 0.0f;
				c = glm::vec3(0.15f, 0.145f, 0.15f) * (0.75f + 0.5f * n) * (1.0f - 0.35f * patch) + glm::vec3(0.08f * stone);
				r = 0.86f - 0.18f * patch + 0.08f * grit;
				m = 0.0f;
			}, 1024);
			MakeSurface(out, "Stone", [](float u, float v, glm::vec3& c, float& r, float& m) {
				const float n = Fbm(u * 8.0f, v * 8.0f, 8, 11);
				const bool joint = std::fmod(v * 4.0f, 1.0f) < 0.03f || std::fmod(u * 2.0f + (int(v * 4.0f) % 2) * 0.5f, 1.0f) < 0.015f;
				c = glm::mix(Hex(0x4e4a44), Hex(0x6e6860), n) * (joint ? 0.6f : 1.0f);
				r = joint ? 0.9f : 0.7f - 0.2f * n;
				m = 0.0f;
			});
			MakeSurface(out, "Asphalt", [](float u, float v, glm::vec3& c, float& r, float& m) {
				// 24 m a tile: aggregate grit, worn wheel tracks, patched squares, hairline cracks.
				const float n = Fbm(u * 48.0f, v * 48.0f, 48, 21);
				const float broad = Fbm(u * 4.0f, v * 4.0f, 4, 23);
				const float grit = Hash(int(u * 1024.0f), int(v * 1024.0f), 22);
				const float crack = std::abs(Fbm(u * 10.0f, v * 10.0f, 10, 27) - 0.5f) < 0.006f ? 1.0f : 0.0f;
				const int px = int(u * 6.0f);
				const int py = int(v * 6.0f);
				const bool patched = Hash(px, py, 29) < 0.12f && std::fmod(u * 6.0f, 1.0f) > 0.15f && std::fmod(u * 6.0f, 1.0f) < 0.75f &&
									 std::fmod(v * 6.0f, 1.0f) > 0.2f && std::fmod(v * 6.0f, 1.0f) < 0.6f;
				const float damp = std::clamp((broad - 0.5f) * 2.5f, 0.0f, 1.0f); // Darker, smoother where it stays wet.
				c = glm::vec3(0.13f, 0.132f, 0.14f) * (0.7f + 0.6f * n) * (0.85f + 0.3f * broad) + glm::vec3(0.06f * (grit > 0.9f ? grit : 0.0f));
				c *= (patched ? 0.72f : 1.0f) * (1.0f - 0.55f * crack) * (1.0f - 0.25f * damp);
				r = std::clamp(0.78f + 0.15f * grit - 0.35f * damp - (patched ? 0.1f : 0.0f), 0.2f, 1.0f);
				m = 0.0f;
			}, 1024);
			MakeSurface(out, "Sidewalk", [](float u, float v, glm::vec3& c, float& r, float& m) {
				// 12 m a tile: old flagstones in staggered courses, long and short, their corners worn
				// round, sunk and tilted a little each, the joints packed with grit.
				const float courses = v * 16.0f;
				const int course = int(courses);
				const float per = Hash(course, 1, 36) < 0.5f ? 8.0f : 12.0f;
				const float along = std::fmod(u * per + Hash(course, 2, 36), per);
				const int slab = int(along);
				const glm::vec2 in(std::fmod(along, 1.0f), std::fmod(courses, 1.0f));
				const float rag = 0.012f * (Fbm(u * 96.0f, v * 96.0f, 96, 37) - 0.5f);
				const float ex = std::min(in.x, 1.0f - in.x) * (12.0f / per);
				const float ey = std::min(in.y, 1.0f - in.y) * 0.75f;
				const float edge = std::min(ex, ey) + rag - 0.02f * std::clamp(0.12f - ex - ey, 0.0f, 0.12f) / 0.12f;
				const float joint = 1.0f - glm::smoothstep(0.006f, 0.026f, edge);
				const float tone = Hash(slab, course, 34);
				const float n = Fbm(u * 48.0f, v * 48.0f, 48, 31);
				const float stain = std::clamp((Fbm(u * 4.0f, v * 4.0f, 4, 33) - 0.45f) * 2.2f, 0.0f, 1.0f);
				const float speck = Hash(int(u * 1024.0f), int(v * 1024.0f), 35);
				const float pit = std::clamp((Fbm(u * 64.0f, v * 64.0f, 64, 39) - 0.62f) * 6.0f, 0.0f, 1.0f);
				c = glm::mix(Hex(0x44464a), Hex(0x6c6b68), 0.2f + 0.45f * tone + 0.35f * n) * (1.0f - 0.35f * stain) * (1.0f - 0.35f * pit);
				c = glm::mix(c, Hex(0x1e1d1c) * (0.7f + 0.6f * n), joint * 0.85f);
				c += glm::vec3(speck > 0.975f ? 0.035f : 0.0f);
				r = std::clamp(0.7f + 0.2f * joint - 0.14f * stain + 0.1f * (tone - 0.5f) + 0.1f * pit, 0.2f, 1.0f);
				m = 0.0f;
			}, 1024);

			MakeSurface(out, "Wood", [](float u, float v, glm::vec3& c, float& r, float& m) {
				const float plank = std::floor(v * 8.0f);
				const float grain = std::sin(u * 80.0f + 6.0f * Fbm(u * 4.0f, v * 32.0f, 4, int(plank) + 40)) * 0.5f + 0.5f;
				const bool gap = std::fmod(v * 8.0f, 1.0f) < 0.04f;
				c = glm::mix(Hex(0x2a1e14), Hex(0x4a3524), grain) * (0.8f + 0.4f * Hash(int(plank), 0, 41)) * (gap ? 0.3f : 1.0f);
				r = 0.75f;
				m = 0.0f;
			});
			MakeSurface(out, "Container", [](float u, float v, glm::vec3& c, float& r, float& m) {
				// Pressed steel: deep trapezoid ribs, paint chalked and scabbed with rust that has run
				// down from the rails. Grey: each container's paint tints it.
				const float wave = std::abs(std::fmod(u * 9.0f, 1.0f) * 2.0f - 1.0f);
				const float rib = glm::smoothstep(0.32f, 0.56f, wave);
				const float rail = std::min(v, 1.0f - v) < 0.045f ? 1.0f : 0.0f;
				const float n = Fbm(u * 8.0f, v * 8.0f, 8, 151);
				const float runs = Fbm(u * 32.0f, v * 2.0f, 32, 152);
				const float scab = std::clamp((Fbm(u * 6.0f, v * 6.0f, 6, 153) * 0.6f + runs * 0.5f - 0.58f + 0.14f * rail) * 6.0f, 0.0f, 1.0f);
				c = glm::vec3(0.62f) * (0.62f + 0.38f * std::max(rib, rail)) * (0.75f + 0.4f * n) * (0.82f + 0.3f * runs);
				c = glm::mix(c, glm::vec3(0.36f, 0.2f, 0.13f) * (0.6f + 0.8f * n), scab);
				r = glm::mix(0.42f + 0.2f * n, 0.9f, scab);
				m = 0.0f;
			});
			MakeSurface(out, "Metal", [](float u, float v, glm::vec3& c, float& r, float& m) {
				const float n = Fbm(u * 8.0f, v * 8.0f, 8, 51);
				const float rust = std::clamp((Fbm(u * 4.0f, v * 16.0f, 4, 53) - 0.55f) * 4.0f, 0.0f, 1.0f);
				c = glm::mix(Hex(0x3a3d42) * (0.8f + 0.4f * n), Hex(0x5a3020), rust);
				r = glm::mix(0.45f, 0.85f, rust);
				m = glm::mix(0.75f, 0.1f, rust);
			});

			// Skyline silhouettes: towers along the bottom, lit windows, clear sky above.
			{
				constexpr std::uint32_t W = 2048;
				constexpr std::uint32_t H = 256;
				Image base(W, H);
				Image glow(W, H);
				std::vector<float> heights(W);
				float x = 0.0f;

				while (x < float(W))
				{
					const float width = 10.0f + 40.0f * Hash(int(x), 1, 61);
					const float h = 30.0f + 190.0f * std::pow(Hash(int(x), 2, 62), 1.6f);
					for (int i = int(x); i < std::min(int(W), int(x + width)); ++i)
					{
						heights[std::size_t(i)] = h;
					}
					x += width;
				}

				for (std::uint32_t py = 0; py < H; ++py)
				{
					for (std::uint32_t px = 0; px < W; ++px)
					{
						const float fromBottom = float(H - 1 - py);
						const bool solid = fromBottom < heights[px];
						const bool window = solid && (px % 6) < 3 && (py % 7) < 3 && Hash(int(px / 6), int(py / 7), 63) < 0.18f;
						base.Set(px, py, glm::vec3(0.012f, 0.013f, 0.016f), solid ? 1.0f : 0.0f);
						glow.Set(px, py, window ? Hex(0xffc070) * (0.5f + 0.5f * Hash(int(px), int(py), 64)) : glm::vec3(0.0f));
					}
				}

				out.emplace("SkylineBase", std::move(base.Data));
				out.emplace("SkylineGlow", std::move(glow.Data));
			}

			{
				constexpr std::uint32_t W = 1024;
				constexpr std::uint32_t H = 256;
				Image base(W, H);
				Image glow(W, H); // The haze in front of them: far hills are paler than near towers.

				for (std::uint32_t px = 0; px < W; ++px)
				{
					const float u = float(px) / float(W);
					const float ridge = 0.35f + 0.5f * Fbm(u * 6.0f, 0.5f, 6, 71);

					for (std::uint32_t py = 0; py < H; ++py)
					{
						const float h = 1.0f - float(py) / float(H);
						const bool solid = h < ridge;
						const float shade = 0.012f + 0.01f * Fbm(u * 30.0f, h * 8.0f, 30, 72);
						base.Set(px, py, glm::vec3(shade * 0.9f, shade, shade * 1.25f), solid ? 1.0f : 0.0f);
						glow.Set(px, py, glm::vec3(0.034f, 0.05f, 0.06f) * (1.25f - 0.75f * h) * (0.9f + 8.0f * (shade - 0.012f)));
					}
				}

				out.emplace("MountainsBase", std::move(base.Data));
				out.emplace("MountainsGlow", std::move(glow.Data));
			}

			// Normal maps for every tiling surface: relief from the albedo's brightness (mortar
			// and seams sink, slabs and bricks stand proud), so light rakes across them instead
			// of sliding off flat plastic.
			for (const char* name : { "Roof", "Stone", "Asphalt", "Sidewalk", "Wood", "Container", "Metal" })
			{
				const Picture& source = out.at(std::string(name) + "Base");
				const std::uint32_t w = source.Width;
				const std::uint32_t hgt = source.Height;
				std::vector<float> height(std::size_t(w) * hgt);

				for (std::size_t i = 0; i < height.size(); ++i)
				{
					const float r = source.Rgba[i * 4 + 0] / 255.0f;
					const float g = source.Rgba[i * 4 + 1] / 255.0f;
					const float b = source.Rgba[i * 4 + 2] / 255.0f;
					height[i] = std::sqrt(0.3f * r + 0.55f * g + 0.15f * b);
				}

				Image normal(w, hgt);
				const float strength = 2.6f;

				for (std::uint32_t y = 0; y < hgt; ++y)
				{
					for (std::uint32_t x = 0; x < w; ++x)
					{
						const auto at = [&](int px, int py) { return height[std::size_t((py + int(hgt)) % int(hgt)) * w + std::size_t((px + int(w)) % int(w))]; };
						const float dx = (at(int(x) + 1, int(y)) - at(int(x) - 1, int(y))) * strength;
						const float dy = (at(int(x), int(y) + 1) - at(int(x), int(y) - 1)) * strength;
						const glm::vec3 n = glm::normalize(glm::vec3(-dx, dy, 1.0f));
						normal.Set(x, y, n * 0.5f + 0.5f);
					}
				}

				out.emplace(std::string(name) + "Normal", std::move(normal.Data));
			}
		}

		// --- 5x7 neon lettering -----------------------------------------------------------------

		const char* Glyph(char c)
		{
			switch (c)
			{
			case 'A': return " ### #   ##   #######   ##   ##   #";
			case 'B': return "#### #   ##   ##### #   ##   ##### ";
			case 'C': return " #####    #    #    #    #     ####";
			case 'D': return "#### #   ##   ##   ##   ##   ##### ";
			case 'E': return "######    #    #### #    #    #####";
			case 'F': return "######    #    #### #    #    #    ";
			case 'G': return " #####    #    #  ###   ##   # ### ";
			case 'H': return "#   ##   ##   #######   ##   ##   #";
			case 'I': return "#####  #    #    #    #    #  #####";
			case 'J': return "  ###   #    #    #    ##  #  ##   ";
			case 'K': return "#   ##  # # #  ##   # #  #  # #   #";
			case 'L': return "#    #    #    #    #    #    #####";
			case 'M': return "#   ### ### # ## # ##   ##   ##   #";
			case 'N': return "#   ###  ## # ##  ###   ##   ##   #";
			case 'O': return " ### #   ##   ##   ##   ##   # ### ";
			case 'P': return "#### #   ##   ##### #    #    #    ";
			case 'Q': return " ### #   ##   ##   ## # ##  #  ## #";
			case 'R': return "#### #   ##   ##### # #  #  # #   #";
			case 'S': return " #####    #     ###     #    #### ";
			case 'T': return "#####  #    #    #    #    #    #  ";
			case 'U': return "#   ##   ##   ##   ##   ##   # ### ";
			case 'V': return "#   ##   ##   ##   ##   # # #   #  ";
			case 'W': return "#   ##   ##   ## # ## # ### ###   #";
			case 'X': return "#   ##   # # #   #   # # #   ##   #";
			case 'Y': return "#   ##   # # #   #    #    #    #  ";
			case 'Z': return "#####    #   #   #   #   #    #####";
			case '9': return " ### #   ##   # ####    #    # ### ";
			default: return "                                   ";
			}
		}

		// Glowing letters on a dark board, with a soft halo round each stroke.
		Picture MakeSign(const std::string& text, glm::vec3 colour)
		{
			constexpr std::uint32_t Width = 512;
			constexpr std::uint32_t Height = 96;
			std::vector<float> mask(std::size_t(Width) * Height, 0.0f);
			const int columns = int(text.size()) * 6 - 1;
			const float scale = std::min(float(Width - 32) / float(columns), float(Height - 24) / 7.0f);
			const float left = (float(Width) - float(columns) * scale) * 0.5f;
			const float top = (float(Height) - 7.0f * scale) * 0.5f;

			for (std::size_t ch = 0; ch < text.size(); ++ch)
			{
				const char* g = Glyph(text[ch]);

				for (int gy = 0; gy < 7; ++gy)
				{
					for (int gx = 0; gx < 5; ++gx)
					{
						if (g[gy * 5 + gx] != '#')
						{
							continue;
						}

						const float x0 = left + (float(ch) * 6.0f + float(gx)) * scale;
						const float y0 = top + float(gy) * scale;

						// A tube: the middle of each cell, rounded.
						for (int y = int(y0); y < int(y0 + scale); ++y)
						{
							for (int x = int(x0); x < int(x0 + scale); ++x)
							{
								const float dx = (float(x) - x0) / scale - 0.5f;
								const float dy = (float(y) - y0) / scale - 0.5f;

								if (x >= 0 && y >= 0 && x < int(Width) && y < int(Height) && dx * dx + dy * dy < 0.2f)
								{
									mask[std::size_t(y) * Width + std::size_t(x)] = 1.0f;
								}
							}
						}
					}
				}
			}

			// Halo: a cheap separable box blur, twice.
			std::vector<float> halo = mask;
			std::vector<float> temp(halo.size());

			for (int pass = 0; pass < 2; ++pass)
			{
				const int r = 6;

				for (std::uint32_t y = 0; y < Height; ++y)
				{
					for (std::uint32_t x = 0; x < Width; ++x)
					{
						float sum = 0.0f;

						for (int k = -r; k <= r; ++k)
						{
							sum += halo[std::size_t(y) * Width + std::size_t(std::clamp(int(x) + k, 0, int(Width) - 1))];
						}

						temp[std::size_t(y) * Width + x] = sum / float(2 * r + 1);
					}
				}

				for (std::uint32_t y = 0; y < Height; ++y)
				{
					for (std::uint32_t x = 0; x < Width; ++x)
					{
						float sum = 0.0f;

						for (int k = -r; k <= r; ++k)
						{
							sum += temp[std::size_t(std::clamp(int(y) + k, 0, int(Height) - 1)) * Width + x];
						}

						halo[std::size_t(y) * Width + x] = sum / float(2 * r + 1);
					}
				}
			}

			Image image(Width, Height);

			for (std::uint32_t y = 0; y < Height; ++y)
			{
				for (std::uint32_t x = 0; x < Width; ++x)
				{
					const float m = mask[std::size_t(y) * Width + x];
					const float h = halo[std::size_t(y) * Width + x];
					// A border tube round the board too.
					const bool border = (x > 6 && x < 10) || (x > Width - 11 && x < Width - 6) || (y > 6 && y < 10) || (y > Height - 11 && y < Height - 6);
					const glm::vec3 c = colour * (m * 1.0f + h * 0.55f) + (border ? colour * 0.7f : glm::vec3(0.0f)) + glm::vec3(m * 0.35f);
					image.Set(x, y, c);
				}
			}

			return std::move(image.Data);
		}

		// --- Materials --------------------------------------------------------------------------

		Engine::MaterialAsset Textured(const std::string& picture, bool normal = true)
		{
			Engine::MaterialAsset material;
			const std::string path = "Textures/City/" + picture;
			material.BaseColor = glm::vec4(1.0f);
			material.BaseColorTexture.Path = path + "Base.png";
			material.SurfaceTexture.Path = path + "Surface.png";
			material.NormalTexture.Path = normal ? path + "Normal.png" : "";
			material.Metallic = 1.0f;
			material.Roughness = 1.0f;
			material.Rain = Engine::MaterialRain::World;
			return material;
		}

		// Lit rooms, the haze before the hills.
		Engine::MaterialAsset Glowing(Engine::MaterialAsset material, const std::string& picture, float strength)
		{
			material.EmissiveTexture.Path = "Textures/City/" + picture + "Glow.png";
			material.Emissive = glm::vec3(1.0f);
			material.EmissiveStrength = strength;
			return material;
		}

		// A card far away with sky over it.
		Engine::MaterialAsset FarCard(const std::string& picture, float strength)
		{
			Engine::MaterialAsset material;
			material.BaseColor = glm::vec4(1.0f);
			material.BaseColorTexture.Path = "Textures/City/" + picture + "Base.png";
			material.Roughness = 0.8f;
			material.Surface = Engine::MaterialSurface::CutOut;
			material.DoubleSided = true;
			return Glowing(material, picture, strength);
		}

		// The three container paints over one pressed-steel picture.
		Engine::MaterialAsset Container(int r, int g, int b)
		{
			Engine::MaterialAsset material = Textured("Container");
			material.BaseColor = glm::vec4(Engine::SrgbColor(r, g, b) * 2.2f, 1.0f);
			material.NormalStrength = 1.6f;
			return material;
		}

	} // namespace

	const Pictures& CityPictures()
	{
		static const Pictures pictures = []
		{
			Pictures made;
			MakeTextures(made);
			return made;
		}();
		return pictures;
	}

	void AddCityArt(Swim::AssetBaker::Baker& baker)
	{
		for (const char* name : { "BrickBase", "BrickSurface", "BrickNormal", "BrickGlow", "ConcreteBase", "ConcreteSurface", "ConcreteNormal", "ConcreteGlow", "GlassBase",
				 "GlassSurface", "GlassNormal", "GlassGlow", "RoofBase", "RoofSurface", "RoofNormal", "StoneBase", "StoneSurface", "StoneNormal", "AsphaltBase", "AsphaltSurface",
				 "AsphaltNormal", "SidewalkBase", "SidewalkSurface", "SidewalkNormal", "WoodBase", "WoodSurface", "WoodNormal", "ContainerBase", "ContainerSurface",
				 "ContainerNormal", "MetalBase", "MetalSurface", "MetalNormal", "SkylineBase", "SkylineGlow", "MountainsBase", "MountainsGlow" })
		{
			baker.AddPicture("Textures/City/" + std::string(name) + ".png", [name = std::string(name)] { return CityPictures().at(name); });
		}

		// All the neon signs of the city on one sheet, each in the row and column that GetCity gave it.
		baker.AddPicture("Textures/City/Signs.png",
			[]
			{
				const std::vector<SignText>& signs = GetCity().Signs;
				const std::uint32_t rows = std::uint32_t(signs.size() + SignColumns - 1) / SignColumns;
				Image sheet(SignColumns * 512, rows * 96);
				std::fill(sheet.Data.Rgba.begin(), sheet.Data.Rgba.end(), std::uint8_t(0));

				for (std::size_t i = 0; i < signs.size(); ++i)
				{
					const Picture sign = MakeSign(signs[i].Text, signs[i].Colour);

					for (std::uint32_t y = 0; y < sign.Height; ++y)
					{
						const auto from = sign.Rgba.begin() + std::ptrdiff_t(std::size_t(y) * sign.Width * 4);
						const std::size_t to = ((i / SignColumns * 96 + y) * sheet.Data.Width + i % SignColumns * 512) * 4;
						std::copy(from, from + sign.Width * 4, sheet.Data.Rgba.begin() + std::ptrdiff_t(to));
					}
				}

				return std::move(sheet.Data);
			});

		const auto add = [&baker](const char* name, const Engine::MaterialAsset& material) { AddMaterial(baker, "Materials/City/" + std::string(name) + ".swimmat", material); };
		add("Brick", Glowing(Textured("Brick"), "Brick", 0.75f));
		add("Concrete", Glowing(Textured("Concrete"), "Concrete", 0.6f));
		add("Glass", Glowing(Textured("Glass"), "Glass", 0.55f));
		add("Roof", Textured("Roof"));
		add("Stone", Textured("Stone"));
		add("Seawall", Textured("Stone"));
		add("Asphalt", Textured("Asphalt"));
		add("Sidewalk", Textured("Sidewalk"));
		add("Wood", Textured("Wood"));
		add("Metal", Textured("Metal"));
		add("ContainerRed", Container(168, 62, 44));
		add("ContainerBlue", Container(52, 88, 124));
		add("ContainerGreen", Container(70, 104, 84));
		add("Skyline", FarCard("Skyline", 7.0f));
		add("Mountains", FarCard("Mountains", 1.0f));
		add("LampGlow", Plain({ 1.0f, 0.8f, 0.5f }, 0.0f, 0.4f, { 9.0f, 6.0f, 3.2f }));
		add("ClockFace", Plain({ 0.9f, 0.85f, 0.7f }, 0.0f, 0.3f, { 5.0f, 4.4f, 3.0f }));
		add("Lantern", Plain({ 0.5f, 0.05f, 0.03f }, 0.0f, 0.5f, { 5.0f, 0.9f, 0.3f }));
		Engine::MaterialAsset signs = Plain(glm::vec3(0.02f), 0.0f, 0.4f, glm::vec3(6.0f));
		signs.EmissiveTexture.Path = "Textures/City/Signs.png";
		add("Signs", signs);
	}

} // namespace ManCat::Bake

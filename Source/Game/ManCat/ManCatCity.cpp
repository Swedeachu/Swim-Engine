#include "Game/ManCat/ManCatCity.h"
#include "Game/Racing/RacingTextures.h"

#include "Game/ManCat/ManCatCape.h"
#include "Game/ManCat/ManCatLook.h"
#include "Game/Racing/RacingWork.h"
#include "Game/SandboxContent.h"

#include "Engine/Components/Light.h"
#include "Engine/Components/ParticleEmitter.h"
#include "Engine/Components/Transform.h"
#include "Engine/Jobs/BackgroundTask.h"
#include "Engine/Systems/Renderer/Runtime/RenderServices.h"
#include "Engine/Systems/Scene/RenderExtraction/Runtime/SceneRenderBridge.h"
#include "Engine/Systems/Scene/Scene.h"

#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <functional>
#include <cmath>
#include <mutex>
#include <numbers>
#include <random>

namespace Game::ManCat
{

	namespace
	{

		using Engine::ProceduralMeshes::MeshData;

		constexpr float Pi = std::numbers::pi_v<float>;
		constexpr float BlockSpacing = 40.0f;
		constexpr float BlockSize = 28.0f;
		constexpr float IslandHalf = 190.0f;

		// --- Noise ----------------------------------------------------------------------------

		float Hash(int x, int y, int seed)
		{
			std::uint32_t h = static_cast<std::uint32_t>(x) * 374761393u + static_cast<std::uint32_t>(y) * 668265263u + static_cast<std::uint32_t>(seed) * 2246822519u;
			h = (h ^ (h >> 13)) * 1274126177u;
			h ^= h >> 16;
			return float(h & 0xffffffu) / float(0xffffff);
		}

		float Smooth(float t)
		{
			return t * t * (3.0f - 2.0f * t);
		}

		float Noise(float x, float y, int seed)
		{
			const int ix = int(std::floor(x));
			const int iy = int(std::floor(y));
			const float fx = Smooth(x - float(ix));
			const float fy = Smooth(y - float(iy));
			return glm::mix(glm::mix(Hash(ix, iy, seed), Hash(ix + 1, iy, seed), fx), glm::mix(Hash(ix, iy + 1, seed), Hash(ix + 1, iy + 1, seed), fx), fy);
		}

		// Tiling noise (period in cells).
		float TileNoise(float x, float y, int period, int seed)
		{
			const int ix = int(std::floor(x));
			const int iy = int(std::floor(y));
			const float fx = Smooth(x - float(ix));
			const float fy = Smooth(y - float(iy));
			const auto h = [&](int a, int b) { return Hash(((a % period) + period) % period, ((b % period) + period) % period, seed); };
			return glm::mix(glm::mix(h(ix, iy), h(ix + 1, iy), fx), glm::mix(h(ix, iy + 1), h(ix + 1, iy + 1), fx), fy);
		}

		float Fbm(float x, float y, int period, int seed)
		{
			float sum = 0.0f;
			float amp = 0.5f;

			for (int o = 0; o < 4; ++o)
			{
				sum += amp * TileNoise(x, y, period, seed + o * 17);
				x *= 2.0f;
				y *= 2.0f;
				period *= 2;
				amp *= 0.5f;
			}

			return sum / 0.9375f;
		}

		// --- Images -----------------------------------------------------------------------------

		struct Image
		{
			TextureImage Data;

			Image(std::uint32_t w, std::uint32_t h)
			{
				Data.Width = w;
				Data.Height = h;
				Data.Rgba.assign(std::size_t(w) * h * 4, 255);
			}

			void Set(std::uint32_t x, std::uint32_t y, glm::vec3 c, float a = 1.0f)
			{
				const std::size_t i = (std::size_t(y) * Data.Width + x) * 4;
				Data.Rgba[i + 0] = static_cast<std::uint8_t>(std::clamp(c.r, 0.0f, 1.0f) * 255.0f + 0.5f);
				Data.Rgba[i + 1] = static_cast<std::uint8_t>(std::clamp(c.g, 0.0f, 1.0f) * 255.0f + 0.5f);
				Data.Rgba[i + 2] = static_cast<std::uint8_t>(std::clamp(c.b, 0.0f, 1.0f) * 255.0f + 0.5f);
				Data.Rgba[i + 3] = static_cast<std::uint8_t>(std::clamp(a, 0.0f, 1.0f) * 255.0f + 0.5f);
			}

			// Metal/roughness in glTF channels.
			void Surface(std::uint32_t x, std::uint32_t y, float roughness, float metal)
			{
				Set(x, y, { 1.0f, roughness, metal });
			}
		};

		glm::vec3 Hex(std::uint32_t rgb)
		{
			return glm::vec3(float((rgb >> 16) & 255), float((rgb >> 8) & 255), float(rgb & 255)) / 255.0f;
		}

		enum class FacadeStyle
		{
			Brick,
			Concrete,
			Glass
		};

		// The three facades, 24 m x 28 m of wall each, cut from the shared facade atlas: brick,
		// dressed stone and curtain-wall glass with their own relief, grime and lit rooms.
		void MakeFacades(std::vector<CityTexture>& out)
		{
			constexpr int Module = 1024;
			const Racing::FacadeImages atlas = Racing::MakeFacades(glm::vec3(0.4f, 0.42f, 0.44f), 0.2f, 1939u, Module);
			const auto cut = [&](const Racing::TextureImage& from, int style, const std::string& name, bool srgb)
			{
				const int w = from.Width / Racing::FacadeColumns;
				const int h = from.Height / Racing::FacadeRows;
				const int x0 = (style % Racing::FacadeColumns) * w;
				const int y0 = (style / Racing::FacadeColumns) * h;
				TextureImage tile;
				tile.Width = std::uint32_t(w);
				tile.Height = std::uint32_t(h);
				tile.Rgba.resize(std::size_t(w) * h * 4);

				for (int y = 0; y < h; ++y)
				{
					const auto* row = from.Pixels.data() + (std::size_t(y0 + y) * from.Width + x0) * 4;
					std::copy(row, row + std::size_t(w) * 4, tile.Rgba.data() + std::size_t(y) * w * 4);
				}

				out.push_back({ "ManCat." + name, std::move(tile), srgb, true });
			};

			for (const auto& [style, name] : { std::pair{ 1, "Brick" }, std::pair{ 5, "Concrete" }, std::pair{ 0, "Glass" } })
			{
				cut(atlas.Color, style, std::string(name) + "Base", true);
				cut(atlas.Surface, style, std::string(name) + "Surface", false);
				cut(atlas.Normal, style, std::string(name) + "Normal", false);
				cut(atlas.Emissive, style, std::string(name) + "Glow", true);
			}
		}

		void MakeSurface(std::vector<CityTexture>& out, const char* name, int seed, const std::function<void(float, float, glm::vec3&, float&, float&)>& shade,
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

			(void)seed;
			out.push_back({ std::string("ManCat.") + name + "Base", std::move(base.Data), true, true });
			out.push_back({ std::string("ManCat.") + name + "Surface", std::move(surface.Data), false, true });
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
		TextureImage MakeSign(const std::string& text, glm::vec3 colour)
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

		// --- Meshes ---------------------------------------------------------------------------

		// A face (quad) wound so it faces `normal`.
		void Quad(MeshData& m, const std::array<glm::vec3, 4>& p, const glm::vec3& normal, const std::array<glm::vec2, 4>& uv)
		{
			const auto a = m.AddVertex({ p[0].x, p[0].y, p[0].z }, { normal.x, normal.y, normal.z }, { uv[0].x, uv[0].y });
			const auto b = m.AddVertex({ p[1].x, p[1].y, p[1].z }, { normal.x, normal.y, normal.z }, { uv[1].x, uv[1].y });
			const auto c = m.AddVertex({ p[2].x, p[2].y, p[2].z }, { normal.x, normal.y, normal.z }, { uv[2].x, uv[2].y });
			const auto d = m.AddVertex({ p[3].x, p[3].y, p[3].z }, { normal.x, normal.y, normal.z }, { uv[3].x, uv[3].y });

			if (glm::dot(glm::cross(p[1] - p[0], p[2] - p[0]), normal) >= 0.0f)
			{
				m.AddTriangle(a, b, c);
				m.AddTriangle(a, c, d);
			}
			else
			{
				m.AddTriangle(a, c, b);
				m.AddTriangle(a, d, c);
			}
		}

		enum FaceMask : std::uint32_t
		{
			Sides = 1,
			Top = 2,
			Bottom = 4,
			All = 7
		};

		// A world box into `m` (positions relative to `origin`), uv in metres / `uvScale`.
		void AddBox(MeshData& m, const Box& box, const glm::vec3& origin, float uvScale, std::uint32_t faces = All, glm::vec2 uvOffset = glm::vec2(0.0f))
		{
			const glm::vec3 a = box.Min - origin;
			const glm::vec3 b = box.Max - origin;
			const glm::vec3 w = box.Min;
			const glm::vec3 W = box.Max;
			const float s = 1.0f / uvScale;

			if (faces & Sides)
			{
				// -Z, +Z, -X, +X
				Quad(m, { glm::vec3(a.x, a.y, a.z), glm::vec3(b.x, a.y, a.z), glm::vec3(b.x, b.y, a.z), glm::vec3(a.x, b.y, a.z) }, { 0, 0, -1 },
					{ glm::vec2(w.x * s, -w.y * s) + uvOffset, glm::vec2(W.x * s, -w.y * s) + uvOffset, glm::vec2(W.x * s, -W.y * s) + uvOffset,
						glm::vec2(w.x * s, -W.y * s) + uvOffset });
				Quad(m, { glm::vec3(b.x, a.y, b.z), glm::vec3(a.x, a.y, b.z), glm::vec3(a.x, b.y, b.z), glm::vec3(b.x, b.y, b.z) }, { 0, 0, 1 },
					{ glm::vec2(-W.x * s, -w.y * s) + uvOffset, glm::vec2(-w.x * s, -w.y * s) + uvOffset, glm::vec2(-w.x * s, -W.y * s) + uvOffset,
						glm::vec2(-W.x * s, -W.y * s) + uvOffset });
				Quad(m, { glm::vec3(a.x, a.y, b.z), glm::vec3(a.x, a.y, a.z), glm::vec3(a.x, b.y, a.z), glm::vec3(a.x, b.y, b.z) }, { -1, 0, 0 },
					{ glm::vec2(-W.z * s, -w.y * s) + uvOffset, glm::vec2(-w.z * s, -w.y * s) + uvOffset, glm::vec2(-w.z * s, -W.y * s) + uvOffset,
						glm::vec2(-W.z * s, -W.y * s) + uvOffset });
				Quad(m, { glm::vec3(b.x, a.y, a.z), glm::vec3(b.x, a.y, b.z), glm::vec3(b.x, b.y, b.z), glm::vec3(b.x, b.y, a.z) }, { 1, 0, 0 },
					{ glm::vec2(w.z * s, -w.y * s) + uvOffset, glm::vec2(W.z * s, -w.y * s) + uvOffset, glm::vec2(W.z * s, -W.y * s) + uvOffset,
						glm::vec2(w.z * s, -W.y * s) + uvOffset });
			}

			if (faces & Top)
			{
				Quad(m, { glm::vec3(a.x, b.y, a.z), glm::vec3(b.x, b.y, a.z), glm::vec3(b.x, b.y, b.z), glm::vec3(a.x, b.y, b.z) }, { 0, 1, 0 },
					{ glm::vec2(w.x * s, w.z * s), glm::vec2(W.x * s, w.z * s), glm::vec2(W.x * s, W.z * s), glm::vec2(w.x * s, W.z * s) });
			}

			if (faces & Bottom)
			{
				Quad(m, { glm::vec3(a.x, a.y, a.z), glm::vec3(a.x, a.y, b.z), glm::vec3(b.x, a.y, b.z), glm::vec3(b.x, a.y, a.z) }, { 0, -1, 0 },
					{ glm::vec2(w.x * s, w.z * s), glm::vec2(w.x * s, W.z * s), glm::vec2(W.x * s, W.z * s), glm::vec2(W.x * s, w.z * s) });
			}
		}

		void AddShape(MeshData& m, const MeshData& shape, const glm::vec3& at, const glm::mat3& transform)
		{
			Engine::ProceduralMeshes::AppendMesh(m, shape, at, transform);
		}

		glm::mat3 Scale(glm::vec3 s)
		{
			return glm::mat3(glm::scale(glm::mat4(1.0f), s));
		}

		glm::mat3 Yaw(float radians)
		{
			return glm::mat3(glm::rotate(glm::mat4(1.0f), radians, glm::vec3(0, 1, 0)));
		}

		// --- Building the city -----------------------------------------------------------------

		struct Builder
		{
			CityData City;
			std::mt19937 Random{ 1987u };
			// Merged pieces, one per (cell, material).
			std::vector<CityPiece> Merged;
			int Signs = 0;

			float Uniform(float a, float b) { return std::uniform_real_distribution<float>(a, b)(Random); }

			int Int(int a, int b) { return std::uniform_int_distribution<int>(a, b)(Random); }

			CityPiece& Piece(const std::string& cell, CityMaterial material, const glm::vec3& position)
			{
				const std::string name = "ManCat.City." + cell + "." + std::to_string(int(material));

				for (auto& piece : Merged)
				{
					if (piece.Name == name)
					{
						return piece;
					}
				}

				Merged.push_back({});
				Merged.back().Name = name;
				Merged.back().Material = material;
				Merged.back().Position = position;
				return Merged.back();
			}

			void Solid(const Box& box)
			{
				City.Solids.push_back(box);
			}

			void SolidBox(const std::string& cell, CityMaterial material, const Box& box, float uvScale, const glm::vec3& origin, std::uint32_t faces = All)
			{
				Solid(box);
				AddBox(Piece(cell, material, origin).Mesh, box, Piece(cell, material, origin).Position, uvScale, faces);
			}

			void Light(const glm::vec3& at, const glm::vec3& colour, float intensity, float range)
			{
				City.Lights.push_back({ at, colour, intensity, range, false, glm::vec3(0, -1, 0) });
			}

			// A sitting stone cat on a corner (a perch for the hero).
			void Gargoyle(const std::string& cell, const glm::vec3& feet, float yaw, const glm::vec3& origin)
			{
				static const MeshData sphere = Engine::ProceduralMeshes::MakeSphere(0.5f, 14, 8);
				static const MeshData cone = Engine::ProceduralMeshes::MakeCone(0.5f, 1.0f, 8);
				auto& m = Piece(cell, CityMaterial::Stone, origin).Mesh;
				const glm::vec3 o = feet - Piece(cell, CityMaterial::Stone, origin).Position;
				const glm::mat3 r = Yaw(yaw);
				AddShape(m, sphere, o + r * glm::vec3(0.0f, 0.35f, 0.05f), r * Scale({ 0.5f, 0.75f, 0.6f }));
				AddShape(m, sphere, o + r * glm::vec3(0.0f, 0.85f, -0.08f), r * Scale({ 0.36f, 0.32f, 0.34f }));
				AddShape(m, cone, o + r * glm::vec3(-0.1f, 1.06f, -0.08f), r * Scale({ 0.1f, 0.18f, 0.1f }));
				AddShape(m, cone, o + r * glm::vec3(0.1f, 1.06f, -0.08f), r * Scale({ 0.1f, 0.18f, 0.1f }));
				AddShape(m, sphere, o + r * glm::vec3(0.0f, 0.12f, 0.38f), r * Scale({ 0.12f, 0.12f, 0.5f }));
			}

			void Sign(const glm::vec3& centre, const glm::vec3& normal, float width, const std::string& text, const glm::vec3& colour)
			{
				CityPiece piece;
				piece.Name = "ManCat.Sign." + std::to_string(Signs);
				piece.SignTexture = "ManCat.SignTex." + std::to_string(Signs);
				++Signs;
				piece.Position = centre;
				piece.Emission = colour;
				piece.Shadows = false;
				const glm::vec3 up(0, 1, 0);
				const glm::vec3 right = glm::normalize(glm::cross(-normal, up));
				const float height = width * 96.0f / 512.0f;
				const glm::vec3 c = normal * 0.12f;
				Quad(piece.Mesh,
					{ c - right * width * 0.5f + up * height * 0.5f, c + right * width * 0.5f + up * height * 0.5f, c + right * width * 0.5f - up * height * 0.5f,
						c - right * width * 0.5f - up * height * 0.5f },
					normal, { glm::vec2(0, 0), glm::vec2(1, 0), glm::vec2(1, 1), glm::vec2(0, 1) });
				City.Textures.push_back({ piece.SignTexture, MakeSign(text, colour), true, true });
				City.Pieces.push_back(std::move(piece));
				// The board behind it.
				const Box board{ centre - glm::abs(right) * (width * 0.5f + 0.1f) - up * (height * 0.5f + 0.1f) - glm::abs(normal) * 0.06f + normal * 0.0f,
					centre + glm::abs(right) * (width * 0.5f + 0.1f) + up * (height * 0.5f + 0.1f) + glm::abs(normal) * 0.06f };
				AddBox(Piece("signs", CityMaterial::Metal, glm::vec3(0.0f)).Mesh, board, glm::vec3(0.0f), 2.0f);
				Light(centre + normal * 1.4f, colour, 140.0f, 11.0f);
			}

			void Lamp(const glm::vec3& base, const glm::vec3& outward)
			{
				auto& metal = Piece("lamps", CityMaterial::Metal, glm::vec3(0.0f)).Mesh;
				AddBox(metal, { base + glm::vec3(-0.08f, 0.0f, -0.08f), base + glm::vec3(0.08f, 5.6f, 0.08f) }, glm::vec3(0.0f), 1.0f);
				const glm::vec3 arm = base + outward * 0.8f + glm::vec3(0.0f, 5.5f, 0.0f);
				AddBox(metal, { glm::min(base + glm::vec3(0, 5.45f, 0), arm) - glm::vec3(0.05f), glm::max(base + glm::vec3(0, 5.55f, 0), arm) + glm::vec3(0.05f) },
					glm::vec3(0.0f), 1.0f);
				AddBox(Piece("lampglow", CityMaterial::LampGlow, glm::vec3(0.0f)).Mesh, { arm - glm::vec3(0.22f, 0.25f, 0.22f), arm + glm::vec3(0.22f, 0.0f, 0.22f) },
					glm::vec3(0.0f), 1.0f);
				Light(arm - glm::vec3(0.0f, 0.5f, 0.0f), Hex(0xffa860), 95.0f, 19.0f);
			}

			void Chair(std::vector<glm::vec3>& chairs, const glm::vec3& at)
			{
				chairs.push_back(at);
			}

			void Building(const std::string& cell, const Box& footprint, float height, FacadeStyle style, bool props, bool gargoyles);

			void Block(int i, int j);

			void Plaza();

			void Docks();

			void Backdrop();

			void Streets();

			void Finish();

			// The top of the walkable ground at (x, z) below knee height; blocked under walls.
			float GroundAt(float x, float z, bool& blocked) const
			{
				float top = -100.0f;
				blocked = false;

				for (const Box& box : City.Solids)
				{
					if (x < box.Min.x || x > box.Max.x || z < box.Min.z || z > box.Max.z)
					{
						continue;
					}

					if (box.Max.y <= 0.35f)
					{
						top = std::max(top, box.Max.y);
					}
					else if (box.Min.y < 0.35f)
					{
						blocked = true;
					}
				}

				return top;
			}
		};

		CityMaterial FacadeMaterial(FacadeStyle style)
		{
			return style == FacadeStyle::Brick ? CityMaterial::Brick : (style == FacadeStyle::Concrete ? CityMaterial::Concrete : CityMaterial::Glass);
		}

		void Builder::Building(const std::string& cell, const Box& footprint, float height, FacadeStyle style, bool props, bool gargoyles)
		{
			const glm::vec3 origin(footprint.Centre().x, 0.0f, footprint.Centre().z);
			Box main{ footprint.Min, glm::vec3(footprint.Max.x, height, footprint.Max.z) };
			main.Min.y = 0.0f;
			// The facade on its own piece (one draw, culled on its own).
			CityPiece facade;
			facade.Name = "ManCat.Facade." + std::to_string(City.Pieces.size());
			facade.Material = FacadeMaterial(style);
			facade.Position = origin;
			const glm::vec2 offset(float(Int(0, 7)) / 8.0f, float(Int(0, 7)) / 8.0f);
			AddBox(facade.Mesh, main, origin, 1.0f, Sides, offset);
			// uv: one texture tile spans 24 m x 28 m.
			for (auto& v : facade.Mesh.Vertices)
			{
				(void)v;
			}

			Solid(main);
			AddBox(Piece(cell, CityMaterial::Roof, origin).Mesh, main, Piece(cell, CityMaterial::Roof, origin).Position, 12.0f, Top);

			// Cornice: a stone ledge round the roofline, and a parapet. The ledge's top sits a little
			// under the roof (a coplanar top flickered against the roof across the whole building),
			// and the parapet stands on the ledge.
			const float sink = 0.08f;
			const Box cornice{ glm::vec3(main.Min.x - 0.5f, height - 0.7f, main.Min.z - 0.5f), glm::vec3(main.Max.x + 0.5f, height - sink, main.Max.z + 0.5f) };
			SolidBox(cell, CityMaterial::Stone, cornice, 3.0f, origin);
			const float lip = 0.55f;
			const float base = height - sink;
			SolidBox(cell, CityMaterial::Stone, { glm::vec3(main.Min.x - 0.5f, base, main.Min.z - 0.5f), glm::vec3(main.Max.x + 0.5f, height + lip, main.Min.z) }, 3.0f, origin);
			SolidBox(cell, CityMaterial::Stone, { glm::vec3(main.Min.x - 0.5f, base, main.Max.z), glm::vec3(main.Max.x + 0.5f, height + lip, main.Max.z + 0.5f) }, 3.0f, origin);
			SolidBox(cell, CityMaterial::Stone, { glm::vec3(main.Min.x - 0.5f, base, main.Min.z), glm::vec3(main.Min.x, height + lip, main.Max.z) }, 3.0f, origin);
			SolidBox(cell, CityMaterial::Stone, { glm::vec3(main.Max.x, base, main.Min.z), glm::vec3(main.Max.x + 0.5f, height + lip, main.Max.z) }, 3.0f, origin);

			// Tall towers: a rooftop billboard on posts facing a street, and a coloured wash of
			// light up the facade from the pavement, the way a city at night shows its skyline.
			if (props && height > 22.0f && Signs < 60 && Uniform(0.0f, 1.0f) < 0.45f)
			{
				static const char* boards[] = { "FISHBONE COLA", "CATNAP MATTRESS", "PAWSITIVE NEWS", "FELINE FINANCE", "WHISKER WASH", "NIGHT OWL TAXI",
					"PORT FELINE FERRY", "PURR RADIO 9", "SARDINE SUPPER", "CLAWS AUTO", "MILK BAR", "TOMCAT TONIC" };
				static const glm::vec3 tones[] = { Hex(0xff2d95), Hex(0x2de2ff), Hex(0xffb020), Hex(0x8a5bff), Hex(0x30ff9a), Hex(0xff4a2a) };
				const int face = Int(0, 3);
				const glm::vec3 normal = face == 0 ? glm::vec3(0, 0, -1) : face == 1 ? glm::vec3(0, 0, 1) : face == 2 ? glm::vec3(-1, 0, 0) : glm::vec3(1, 0, 0);
				const glm::vec3 size = main.Max - main.Min;
				const float span = face < 2 ? size.x : size.z;
				const float width = std::min(span * 0.85f, 15.0f);
				const glm::vec3 edge = glm::vec3(origin.x, 0.0f, origin.z) + normal * ((face < 2 ? size.z : size.x) * 0.5f - 1.2f);
				const float boardHeight = width * 96.0f / 512.0f;
				const glm::vec3 centre = edge + glm::vec3(0.0f, height + lip + 1.2f + boardHeight * 0.5f, 0.0f);
				const glm::vec3 tone = tones[Int(0, 5)];
				Sign(centre, normal, width, boards[Int(0, 11)], tone);
				const glm::vec3 across(normal.z, 0.0f, -normal.x);

				for (const float s : { -0.35f, 0.35f })
				{
					const glm::vec3 post = edge + across * (width * s) - normal * 0.2f;
					auto& metal = Piece(cell, CityMaterial::Metal, origin);
					AddBox(metal.Mesh, { post + glm::vec3(-0.08f, height, -0.08f), post + glm::vec3(0.08f, centre.y, 0.08f) }, metal.Position, 1.0f);
				}

				Light(centre + normal * 4.0f + glm::vec3(0.0f, -1.0f, 0.0f), tone, 900.0f, 26.0f);
			}

			if (props && height > 34.0f && Uniform(0.0f, 1.0f) < 0.6f)
			{
				static const glm::vec3 washes[] = { Hex(0x2fb8ff), Hex(0xff3d8a), Hex(0x6a7dff), Hex(0x22e0c0) };
				const int face = Int(0, 3);
				const glm::vec3 normal = face == 0 ? glm::vec3(0, 0, -1) : face == 1 ? glm::vec3(0, 0, 1) : face == 2 ? glm::vec3(-1, 0, 0) : glm::vec3(1, 0, 0);
				const glm::vec3 size = main.Max - main.Min;
				const glm::vec3 foot = glm::vec3(origin.x, 0.0f, origin.z) + normal * ((face < 2 ? size.z : size.x) * 0.5f + 1.0f);
				Light(foot + glm::vec3(0.0f, 2.0f, 0.0f), washes[Int(0, 3)], 700.0f, 22.0f);
				Light(foot + glm::vec3(0.0f, 16.0f, 0.0f), washes[Int(0, 3)], 500.0f, 18.0f);
			}

			// A mid-height ledge (a perch and a grapple point on tall buildings).
			if (height > 26.0f)
			{
				const float y = std::floor(height * 0.45f / 3.5f) * 3.5f;
				SolidBox(cell, CityMaterial::Stone, { glm::vec3(main.Min.x - 0.55f, y - 0.4f, main.Min.z - 0.55f), glm::vec3(main.Max.x + 0.55f, y, main.Max.z + 0.55f) }, 3.0f,
					origin);
			}

			// Store-front awnings on the street floors.
			if (Uniform(0.0f, 1.0f) < 0.5f)
			{
				SolidBox(cell, CityMaterial::Metal, { glm::vec3(main.Min.x + 1.0f, 3.6f, main.Min.z - 1.4f), glm::vec3(main.Max.x - 1.0f, 3.8f, main.Min.z) }, 2.0f, origin);
			}

			// A stepped tower above.
			float top = height;

			if (height > 30.0f && Uniform(0.0f, 1.0f) < 0.55f)
			{
				const glm::vec3 size = main.Max - main.Min;
				const float inset = std::min(size.x, size.z) * Uniform(0.18f, 0.28f);
				const float extra = Uniform(8.0f, 22.0f);
				const Box tower{ glm::vec3(main.Min.x + inset, height, main.Min.z + inset), glm::vec3(main.Max.x - inset, height + extra, main.Max.z - inset) };
				AddBox(facade.Mesh, tower, origin, 1.0f, Sides, offset);
				Solid(tower);
				AddBox(Piece(cell, CityMaterial::Roof, origin).Mesh, tower, Piece(cell, CityMaterial::Roof, origin).Position, 12.0f, Top);
				SolidBox(cell, CityMaterial::Stone, { tower.Min + glm::vec3(-0.4f, extra - 0.5f, -0.4f), glm::vec3(tower.Max.x + 0.4f, tower.Max.y + 0.3f, tower.Max.z + 0.4f) },
					3.0f, origin);
				top = tower.Max.y;

				// A spire or an antenna mast on the tallest.
				if (Uniform(0.0f, 1.0f) < 0.5f)
				{
					const glm::vec3 c = tower.Centre();
					SolidBox(cell, CityMaterial::Metal, { glm::vec3(c.x - 0.25f, top + 0.3f, c.z - 0.25f), glm::vec3(c.x + 0.25f, top + Uniform(6.0f, 14.0f), c.z + 0.25f) }, 2.0f,
						origin);
				}
			}

			// UVs: the facade box used 1 m per unit; rescale to the texture's 24 x 28 m tile.
			for (auto& v : facade.Mesh.Vertices)
			{
				v.TexCoord0[0] = v.TexCoord0[0] / 24.0f;
				v.TexCoord0[1] = v.TexCoord0[1] / 28.0f;
			}

			City.Pieces.push_back(std::move(facade));

			if (props)
			{
				const glm::vec3 size = main.Max - main.Min;

				for (int k = Int(1, 3); k > 0; --k)
				{
					const glm::vec3 at(Uniform(main.Min.x + 2.0f, main.Max.x - 3.5f), height, Uniform(main.Min.z + 2.0f, main.Max.z - 3.5f));
					SolidBox(cell, CityMaterial::Metal, { at, at + glm::vec3(Uniform(1.4f, 2.6f), Uniform(1.0f, 1.8f), Uniform(1.4f, 2.4f)) }, 2.0f, origin);
				}

				if (size.x > 14.0f && Uniform(0.0f, 1.0f) < 0.5f)
				{
					// A water tower on legs.
					const glm::vec3 c(Uniform(main.Min.x + 4.0f, main.Max.x - 4.0f), height, Uniform(main.Min.z + 4.0f, main.Max.z - 4.0f));
					static const MeshData drum = Engine::ProceduralMeshes::MakeCylinder(0.5f, 1.0f, 16);
					static const MeshData roof = Engine::ProceduralMeshes::MakeCone(0.5f, 1.0f, 16);
					auto& wood = Piece(cell, CityMaterial::Wood, origin);
					AddShape(wood.Mesh, drum, c + glm::vec3(0, 6.0f, 0) - wood.Position, Scale({ 4.0f, 4.0f, 4.0f }));
					AddShape(wood.Mesh, roof, c + glm::vec3(0, 8.8f, 0) - wood.Position, Scale({ 4.3f, 1.6f, 4.3f }));
					Solid({ c + glm::vec3(-2.0f, 4.0f, -2.0f), c + glm::vec3(2.0f, 9.6f, 2.0f) });

					for (int leg = 0; leg < 4; ++leg)
					{
						const glm::vec3 l = c + glm::vec3(leg % 2 == 0 ? -1.4f : 1.4f, 0.0f, leg < 2 ? -1.4f : 1.4f);
						AddBox(Piece(cell, CityMaterial::Metal, origin).Mesh, { l - glm::vec3(0.1f, 0.0f, 0.1f), l + glm::vec3(0.1f, 4.0f, 0.1f) },
							Piece(cell, CityMaterial::Metal, origin).Position, 1.0f);
					}
				}

				if (Uniform(0.0f, 1.0f) < 0.6f)
				{
					// A stair hut, and steam from a vent.
					const glm::vec3 at(Uniform(main.Min.x + 2.0f, main.Max.x - 5.0f), height, Uniform(main.Min.z + 2.0f, main.Max.z - 5.0f));
					SolidBox(cell, CityMaterial::Concrete == CityMaterial::Concrete ? CityMaterial::Stone : CityMaterial::Stone, { at, at + glm::vec3(3.0f, 2.8f, 3.4f) }, 3.0f,
						origin);
					City.Steam.push_back(at + glm::vec3(4.0f, 0.2f, 1.0f));
				}
			}

			if (gargoyles)
			{
				// Stone cats on the corners, each a perch looking out over the street.
				for (int corner = 0; corner < 4; ++corner)
				{
					if (Uniform(0.0f, 1.0f) < 0.45f)
					{
						continue;
					}

					const float sx = corner % 2 == 0 ? -1.0f : 1.0f;
					const float sz = corner < 2 ? -1.0f : 1.0f;
					const glm::vec3 at(sx < 0.0f ? main.Min.x - 0.1f : main.Max.x + 0.1f, height + lip, sz < 0.0f ? main.Min.z - 0.1f : main.Max.z + 0.1f);
					const float yaw = std::atan2(-sx, sz) + Pi; // Facing out along the diagonal.
					const glm::vec3 inward = glm::normalize(glm::vec3(-sx, 0.0f, -sz));
					Gargoyle(cell, at + inward * 0.25f, yaw, origin);
					City.Perches.push_back({ at + inward * 1.1f, yaw });
				}
			}

			(void)top;
		}

		void Builder::Block(int i, int j)
		{
			const float cx = float(i) * BlockSpacing + BlockSpacing * 0.5f;
			const float cz = float(j) * BlockSpacing + BlockSpacing * 0.5f;
			const std::string cell = std::to_string(i) + "_" + std::to_string(j);
			const glm::vec3 origin(cx, 0.0f, cz);
			const float half = BlockSize * 0.5f;
			// The pavement.
			SolidBox(cell, CityMaterial::Sidewalk, { glm::vec3(cx - half, 0.0f, cz - half), glm::vec3(cx + half, 0.18f, cz + half) }, 12.0f, origin, Top | Sides);

			const float centre = glm::length(glm::vec2(cx, cz));
			const float tall = std::clamp(1.2f - centre / 220.0f, 0.4f, 1.0f);
			const int split = Int(0, 2);
			std::vector<Box> lots;
			const float inset = 1.6f; // Pavement in front.
			const glm::vec3 a(cx - half + inset, 0.18f, cz - half + inset);
			const glm::vec3 b(cx + half - inset, 0.18f, cz + half - inset);

			if (split == 0)
			{
				lots.push_back({ a, b });
			}
			else if (split == 1)
			{
				const float m = cx + Uniform(-3.0f, 3.0f);
				lots.push_back({ a, glm::vec3(m - 0.6f, b.y, b.z) });
				lots.push_back({ glm::vec3(m + 0.6f, a.y, a.z), b });
			}
			else
			{
				const float mx = cx + Uniform(-3.0f, 3.0f);
				const float mz = cz + Uniform(-3.0f, 3.0f);
				lots.push_back({ a, glm::vec3(mx - 0.6f, b.y, mz - 0.6f) });
				lots.push_back({ glm::vec3(mx + 0.6f, a.y, a.z), glm::vec3(b.x, b.y, mz - 0.6f) });
				lots.push_back({ glm::vec3(a.x, a.y, mz + 0.6f), glm::vec3(mx - 0.6f, b.y, b.z) });
				lots.push_back({ glm::vec3(mx + 0.6f, a.y, mz + 0.6f), b });
			}

			for (const Box& lot : lots)
			{
				const float height = std::round(Uniform(12.0f, 26.0f) + Uniform(0.0f, 44.0f) * tall * tall);
				const float pick = Uniform(0.0f, 1.0f);
				const FacadeStyle style = pick < 0.45f ? FacadeStyle::Brick : (pick < 0.8f ? FacadeStyle::Concrete : FacadeStyle::Glass);
				Building(cell, lot, std::floor(height / 3.5f) * 3.5f + 0.18f, style, true, style != FacadeStyle::Glass);
			}

			// Lamps along the kerb, every block inside the storm wall.
			if (centre < 175.0f)
			{
				for (int side = 0; side < 4; ++side)
				{
					const glm::vec3 out = side == 0 ? glm::vec3(0, 0, -1) : side == 1 ? glm::vec3(0, 0, 1) : side == 2 ? glm::vec3(-1, 0, 0) : glm::vec3(1, 0, 0);
					const glm::vec3 along = glm::vec3(out.z, 0.0f, -out.x);

					for (float t : { -8.0f, 8.0f })
					{
						Lamp(origin + out * (half - 0.4f) + along * t + glm::vec3(0.0f, 0.18f, 0.0f), out);
					}
				}
			}
		}

		void Builder::Plaza()
		{
			// The old clock tower in the middle of the square.
			const glm::vec3 c(0.0f, 0.0f, -18.0f);
			City.ClockTower = c;
			const std::string cell = "plaza";
			SolidBox(cell, CityMaterial::Sidewalk, { glm::vec3(-34.0f, 0.0f, -34.0f), glm::vec3(34.0f, 0.18f, 34.0f) }, 12.0f, glm::vec3(0.0f), Top | Sides);
			SolidBox(cell, CityMaterial::Stone, { c + glm::vec3(-6.0f, 0.18f, -6.0f), c + glm::vec3(6.0f, 1.2f, 6.0f) }, 3.0f, c);
			SolidBox(cell, CityMaterial::Stone, { c + glm::vec3(-4.5f, 1.2f, -4.5f), c + glm::vec3(4.5f, 36.0f, 4.5f) }, 3.0f, c);
			SolidBox(cell, CityMaterial::Stone, { c + glm::vec3(-5.2f, 36.0f, -5.2f), c + glm::vec3(5.2f, 37.0f, 5.2f) }, 3.0f, c);
			SolidBox(cell, CityMaterial::Stone, { c + glm::vec3(-4.0f, 37.0f, -4.0f), c + glm::vec3(4.0f, 45.0f, 4.0f) }, 3.0f, c);
			SolidBox(cell, CityMaterial::Stone, { c + glm::vec3(-4.6f, 45.0f, -4.6f), c + glm::vec3(4.6f, 45.8f, 4.6f) }, 3.0f, c);
			static const MeshData spire = Engine::ProceduralMeshes::MakeCone(0.5f, 1.0f, 4);
			auto& roof = Piece(cell, CityMaterial::Roof, c);
			AddShape(roof.Mesh, spire, c + glm::vec3(0.0f, 52.0f, 0.0f) - roof.Position, Yaw(Pi * 0.25f) * Scale({ 11.0f, 12.5f, 11.0f }));
			Solid({ c + glm::vec3(-3.0f, 45.8f, -3.0f), c + glm::vec3(3.0f, 50.0f, 3.0f) });

			// Glowing clock faces.
			static const MeshData disc = Engine::ProceduralMeshes::MakeCylinder(0.5f, 1.0f, 32);
			CityPiece faces;
			faces.Name = "ManCat.ClockFaces";
			faces.Material = CityMaterial::ClockFace;
			faces.Position = c + glm::vec3(0.0f, 41.0f, 0.0f);
			faces.Shadows = false;
			const glm::mat3 toZ = glm::mat3(glm::rotate(glm::mat4(1.0f), Pi * 0.5f, glm::vec3(1, 0, 0)));
			const glm::mat3 toX = glm::mat3(glm::rotate(glm::mat4(1.0f), Pi * 0.5f, glm::vec3(0, 0, 1)));
			AddShape(faces.Mesh, disc, { 0.0f, 0.0f, 4.05f }, toZ * Scale({ 6.0f, 0.1f, 6.0f }));
			AddShape(faces.Mesh, disc, { 0.0f, 0.0f, -4.05f }, toZ * Scale({ 6.0f, 0.1f, 6.0f }));
			AddShape(faces.Mesh, disc, { 4.05f, 0.0f, 0.0f }, toX * Scale({ 0.1f, 6.0f, 6.0f }));
			AddShape(faces.Mesh, disc, { -4.05f, 0.0f, 0.0f }, toX * Scale({ 0.1f, 6.0f, 6.0f }));
			City.Pieces.push_back(std::move(faces));
			Light(c + glm::vec3(0.0f, 41.0f, 7.0f), Hex(0xfff0c0), 220.0f, 13.0f); // Soft on the clock face, not on the hero perched above.
			Light(c + glm::vec3(0.0f, 41.0f, -7.0f), Hex(0xfff0c0), 220.0f, 13.0f);
			City.Perches.push_back({ c + glm::vec3(4.4f, 45.8f, 4.4f), -Pi * 0.75f }); // Facing out over the square (+x, +z).

			// Cafe tables and their chairs, a fountain basin, lamps.
			Arena arena;
			arena.Name = "Clocktower Square";
			arena.Theme = ArenaTheme::Plaza;
			arena.Centre = glm::vec3(0.0f, 0.18f, 10.0f);
			arena.Radius = 16.0f;
			arena.Thugs = 18;
			arena.BatThugs = 8;
			arena.Ninjas = 4;
			arena.Ambience = "arena_plaza_loop";

			for (int t = 0; t < 4; ++t)
			{
				const glm::vec3 at(-12.0f + 8.0f * float(t), 0.18f, 22.0f + (t % 2 == 0 ? 0.0f : 2.5f));
				SolidBox(cell, CityMaterial::Metal, { at + glm::vec3(-0.6f, 0.0f, -0.6f), at + glm::vec3(0.6f, 0.78f, 0.6f) }, 1.0f, glm::vec3(0.0f));
				arena.Chairs.push_back(at + glm::vec3(1.2f, 0.0f, 0.0f));
				arena.Chairs.push_back(at + glm::vec3(-1.2f, 0.0f, 0.3f));
			}

			const glm::vec3 fountain(0.0f, 0.18f, 6.0f);
			SolidBox(cell, CityMaterial::Stone, { fountain + glm::vec3(-3.0f, 0.0f, -3.0f), fountain + glm::vec3(3.0f, 0.7f, -2.4f) }, 2.0f, glm::vec3(0.0f));
			SolidBox(cell, CityMaterial::Stone, { fountain + glm::vec3(-3.0f, 0.0f, 2.4f), fountain + glm::vec3(3.0f, 0.7f, 3.0f) }, 2.0f, glm::vec3(0.0f));
			SolidBox(cell, CityMaterial::Stone, { fountain + glm::vec3(-3.0f, 0.0f, -2.4f), fountain + glm::vec3(-2.4f, 0.7f, 2.4f) }, 2.0f, glm::vec3(0.0f));
			SolidBox(cell, CityMaterial::Stone, { fountain + glm::vec3(2.4f, 0.0f, -2.4f), fountain + glm::vec3(3.0f, 0.7f, 2.4f) }, 2.0f, glm::vec3(0.0f));
			SolidBox(cell, CityMaterial::Stone, { fountain + glm::vec3(-0.5f, 0.0f, -0.5f), fountain + glm::vec3(0.5f, 2.2f, 0.5f) }, 2.0f, glm::vec3(0.0f));
			City.Fires.push_back(arena.Centre + glm::vec3(9.0f, 0.0f, -2.0f));
			City.Fires.push_back(arena.Centre + glm::vec3(-10.0f, 0.0f, 3.0f));

			for (int k = 0; k < 8; ++k)
			{
				const float a = float(k) / 8.0f * 2.0f * Pi;
				Lamp(glm::vec3(std::cos(a) * 29.0f, 0.18f, std::sin(a) * 29.0f), glm::vec3(-std::cos(a), 0.0f, -std::sin(a)));
			}

			City.Arenas.push_back(arena);
		}

		void Builder::Docks()
		{
			const std::string cell = "docks";
			Arena arena;
			arena.Name = "Ferry Docks";
			arena.Theme = ArenaTheme::Docks;
			arena.Centre = glm::vec3(0.0f, 0.0f, 150.0f);
			arena.Radius = 17.0f;
			arena.Thugs = 16;
			arena.BatThugs = 8;
			arena.Ninjas = 6;
			arena.Ambience = "arena_docks_loop";
			const CityMaterial colours[3] = { CityMaterial::ContainerRed, CityMaterial::ContainerBlue, CityMaterial::ContainerGreen };

			// The ring of the yard: containers stacked in rows, with gaps to come and go through.
			for (const float side : { -1.0f, 1.0f })
			{
				for (int row = 0; row < 3; ++row)
				{
					for (int slot = 0; slot < 4; ++slot)
					{
						const float x = side * (22.5f + 2.75f * float(row));
						const float z = 126.0f + 13.6f * float(slot);
						const int stack = std::min(4, row + 1 + Int(0, 2));

						for (int s = 0; s < stack; ++s)
						{
							const float slip = Uniform(-0.18f, 0.18f);
							const glm::vec3 at(x + slip * 0.4f, 2.62f * float(s), z + slip);
							SolidBox(cell, colours[Int(0, 2)], { at - glm::vec3(1.22f, 0.0f, 6.05f), at + glm::vec3(1.22f, 2.6f, 6.05f) }, 2.6f, arena.Centre);
						}
					}
				}
			}

			// A gantry crane straddling the yard: braced legs, a truss, a container on the hook.
			for (const float z : { 163.0f, 170.0f })
			{
				for (const float x : { -20.4f, 20.4f })
				{
					SolidBox(cell, CityMaterial::ContainerRed, { glm::vec3(x - 0.45f, 0.0f, z - 0.45f), glm::vec3(x + 0.45f, 19.0f, z + 0.45f) }, 2.0f, arena.Centre);
				}

				SolidBox(cell, CityMaterial::ContainerRed, { glm::vec3(-27.0f, 19.0f, z - 0.4f), glm::vec3(27.0f, 19.5f, z + 0.4f) }, 2.0f, arena.Centre);
				SolidBox(cell, CityMaterial::ContainerRed, { glm::vec3(-27.0f, 21.4f, z - 0.3f), glm::vec3(27.0f, 21.8f, z + 0.3f) }, 2.0f, arena.Centre);

				for (int k = 0; k <= 18; ++k)
				{
					const float x = -27.0f + 3.0f * float(k);
					SolidBox(cell, CityMaterial::ContainerRed, { glm::vec3(x - 0.12f, 19.5f, z - 0.12f), glm::vec3(x + 0.12f, 21.4f, z + 0.12f) }, 2.0f, arena.Centre);
				}
			}

			for (const float x : { -20.4f, 20.4f })
			{
				for (int k = 1; k < 6; ++k)
				{
					SolidBox(cell, CityMaterial::ContainerRed, { glm::vec3(x - 0.16f, 3.3f * float(k), 163.0f), glm::vec3(x + 0.16f, 3.3f * float(k) + 0.3f, 170.0f) }, 2.0f, arena.Centre);
				}

				Light(glm::vec3(x, 18.0f, 166.5f), Hex(0xcfe4ff), 420.0f, 34.0f);
				City.Perches.push_back({ glm::vec3(x, 22.0f, 163.0f), 0.0f });
			}

			SolidBox(cell, CityMaterial::Metal, { glm::vec3(5.0f, 18.2f, 162.4f), glm::vec3(8.6f, 19.2f, 170.6f) }, 2.0f, arena.Centre);
			SolidBox(cell, CityMaterial::ContainerBlue, { glm::vec3(5.6f, 9.0f, 160.5f), glm::vec3(8.05f, 11.6f, 172.6f) }, 2.6f, arena.Centre);

			for (const glm::vec2 at : { glm::vec2(5.9f, 161.5f), glm::vec2(7.75f, 161.5f), glm::vec2(5.9f, 171.6f), glm::vec2(7.75f, 171.6f) })
			{
				const float z = at.y < 165.0f ? 163.0f : 170.0f;
				SolidBox(cell, CityMaterial::Metal, { glm::vec3(at.x - 0.03f, 11.6f, std::min(at.y, z) - 0.03f), glm::vec3(at.x + 0.03f, 18.4f, std::min(at.y, z) + 0.03f) }, 1.0f, arena.Centre);
			}

			// Pallets and sheeted cargo between the rows.
			for (int k = 0; k < 14; ++k)
			{
				const glm::vec3 at((k % 2 == 0 ? -1.0f : 1.0f) * Uniform(17.6f, 20.0f), 0.0f, Uniform(122.0f, 182.0f));

				for (int s = 0; s < Int(2, 6); ++s)
				{
					const float slip = Uniform(-0.06f, 0.06f);
					SolidBox(cell, CityMaterial::Wood, { at + glm::vec3(-0.6f + slip, 0.16f * float(s), -0.5f), at + glm::vec3(0.6f + slip, 0.16f * float(s) + 0.13f, 0.5f) }, 1.2f, arena.Centre);
				}
			}

			// More stacks beyond, loose about the quay.
			for (int k = 0; k < 14; ++k)
			{
				const float side = k % 2 == 0 ? -1.0f : 1.0f;
				const float x = side * Uniform(38.0f, 64.0f);
				const float z = Uniform(120.0f, 180.0f);
				const bool turned = Int(0, 1) == 1;
				const glm::vec3 size = turned ? glm::vec3(2.5f, 2.6f, 12.0f) : glm::vec3(12.0f, 2.6f, 2.5f);
				const int stack = Int(1, 3);

				for (int s = 0; s < stack; ++s)
				{
					const glm::vec3 at(x, 2.6f * float(s), z);
					SolidBox(cell, colours[Int(0, 2)], { at - glm::vec3(size.x * 0.5f, 0.0f, size.z * 0.5f), at + glm::vec3(size.x * 0.5f, size.y, size.z * 0.5f) }, 2.6f,
						glm::vec3(0.0f, 0.0f, 150.0f));
				}
			}

			// Crates inside the ring, and the chairs of a card game.
			for (int k = 0; k < 6; ++k)
			{
				const float a = float(k) / 6.0f * 2.0f * Pi + 0.4f;
				const glm::vec3 at = arena.Centre + glm::vec3(std::cos(a) * 13.0f, 0.0f, std::sin(a) * 13.0f);
				SolidBox(cell, CityMaterial::Wood, { at - glm::vec3(0.6f, 0.0f, 0.6f), at + glm::vec3(0.6f, 1.2f, 0.6f) }, 1.2f, glm::vec3(0.0f, 0.0f, 150.0f));
			}

			for (int k = 0; k < 5; ++k)
			{
				arena.Chairs.push_back(arena.Centre + glm::vec3(-4.0f + 2.0f * float(k), 0.0f, 5.0f + (k % 2 == 0 ? 0.0f : 1.0f)));
			}

			// The pier out over the water, its posts, a crane.
			SolidBox(cell, CityMaterial::Wood, { glm::vec3(-14.0f, -0.6f, 189.0f), glm::vec3(14.0f, 0.0f, 230.0f) }, 3.0f, glm::vec3(0.0f, 0.0f, 210.0f));

			for (int k = 0; k < 10; ++k)
			{
				const glm::vec3 at(k % 2 == 0 ? -13.5f : 13.5f, 0.0f, 192.0f + 4.0f * float(k));
				SolidBox(cell, CityMaterial::Wood, { at + glm::vec3(-0.3f, -6.0f, -0.3f), at + glm::vec3(0.3f, 1.1f, 0.3f) }, 1.0f, glm::vec3(0.0f, 0.0f, 210.0f));
			}

			const glm::vec3 crane(30.0f, 0.0f, 176.0f);
			SolidBox(cell, CityMaterial::ContainerRed, { crane + glm::vec3(-1.0f, 0.0f, -1.0f), crane + glm::vec3(1.0f, 34.0f, 1.0f) }, 2.0f, crane);
			SolidBox(cell, CityMaterial::ContainerRed, { crane + glm::vec3(-26.0f, 34.0f, -0.9f), crane + glm::vec3(8.0f, 36.0f, 0.9f) }, 2.0f, crane);
			SolidBox(cell, CityMaterial::Metal, { crane + glm::vec3(4.0f, 30.0f, -1.6f), crane + glm::vec3(8.0f, 34.0f, 1.6f) }, 2.0f, crane);
			Light(crane + glm::vec3(-25.0f, 35.0f, 0.0f), Hex(0xff3020), 300.0f, 10.0f);
			City.Perches.push_back({ crane + glm::vec3(-25.0f, 36.0f, 0.0f), Pi * 0.5f });
			City.Fires.push_back(arena.Centre + glm::vec3(-6.0f, 0.0f, -6.0f));
			City.Fires.push_back(arena.Centre + glm::vec3(8.0f, 0.0f, 4.0f));

			for (int k = 0; k < 6; ++k)
			{
				Lamp(glm::vec3(-40.0f + 16.0f * float(k), 0.0f, 186.0f), glm::vec3(0, 0, 1));
			}

			City.Arenas.push_back(arena);
		}

		void Builder::Streets()
		{
			// The road surface over the whole island, the sea wall round it.
			const std::string cell = "ground";
			const float h = IslandHalf;

			for (int gx = 0; gx < 4; ++gx)
			{
				for (int gz = 0; gz < 4; ++gz)
				{
					const float x0 = -h + float(gx) * h * 0.5f;
					const float z0 = -h + float(gz) * h * 0.5f;
					const glm::vec3 centre(x0 + h * 0.25f, 0.0f, z0 + h * 0.25f);
					AddBox(Piece("road" + std::to_string(gx) + std::to_string(gz), CityMaterial::Asphalt, centre).Mesh,
						{ glm::vec3(x0, -1.0f, z0), glm::vec3(x0 + h * 0.5f, 0.0f, z0 + h * 0.5f) }, centre, 24.0f, Top);
				}
			}

			Solid({ glm::vec3(-h, -12.0f, -h), glm::vec3(h, 0.0f, h) });

			for (int side = 0; side < 4; ++side)
			{
				Box wall;

				switch (side)
				{
				case 0:
					wall = { glm::vec3(-h - 2.0f, -8.0f, -h - 2.0f), glm::vec3(h + 2.0f, 0.9f, -h) };
					break;
				case 1:
					wall = { glm::vec3(-h - 2.0f, -8.0f, h), glm::vec3(h + 2.0f, 0.9f, h + 2.0f) };
					break;
				case 2:
					wall = { glm::vec3(-h - 2.0f, -8.0f, -h), glm::vec3(-h, 0.9f, h) };
					break;
				default:
					wall = { glm::vec3(h, -8.0f, -h), glm::vec3(h + 2.0f, 0.9f, h) };
					break;
				}

				// A gap in the south wall for the pier.
				if (side == 1)
				{
					SolidBox("seawall", CityMaterial::Seawall, { wall.Min, glm::vec3(-14.0f, wall.Max.y, wall.Max.z) }, 3.0f, glm::vec3(0.0f, 0.0f, h));
					SolidBox("seawall", CityMaterial::Seawall, { glm::vec3(14.0f, wall.Min.y, wall.Min.z), wall.Max }, 3.0f, glm::vec3(0.0f, 0.0f, h));
					continue;
				}

				SolidBox("seawall", CityMaterial::Seawall, wall, 3.0f, glm::vec3(0.0f, 0.0f, h));
			}

			// Steam from manholes.
			for (int k = 0; k < 14; ++k)
			{
				const int line = Int(-4, 4);
				const float along = Uniform(-170.0f, 170.0f);
				const glm::vec3 p = Int(0, 1) == 0 ? glm::vec3(float(line) * BlockSpacing, 0.0f, along) : glm::vec3(along, 0.0f, float(line) * BlockSpacing);
				City.Steam.push_back(p);
			}
		}

		void Builder::Backdrop()
		{
			// The mainland across the water: a ring of skyline cards, mountains behind them.
			const auto ring = [&](float radius, float height, float base, int count, CityMaterial material, const char* name)
			{
				CityPiece piece;
				piece.Name = name;
				piece.Material = material;
				piece.Position = glm::vec3(0.0f);
				piece.Shadows = false;
				const float step = 2.0f * Pi / float(count);
				constexpr float Top = 0.07f;

				for (int k = 0; k < count; ++k)
				{
					const float a0 = float(k) * step;
					const float a1 = a0 + step;
					const glm::vec3 p0(std::cos(a0) * radius, base, std::sin(a0) * radius);
					const glm::vec3 p1(std::cos(a1) * radius, base, std::sin(a1) * radius);
					const glm::vec3 normal = -glm::normalize(glm::vec3(std::cos(a0 + step * 0.5f), 0.0f, std::sin(a0 + step * 0.5f)));
					const float u0 = float(k % 4) * 0.25f;
					// The card stops short of the texture's clear top: the texture repeats, so filtering
					// there reaches its solid bottom row, which drew a thin dark line across the sky.
					const glm::vec3 top(0.0f, height * (1.0f - Top), 0.0f);
					Quad(piece.Mesh, { p0 + top, p1 + top, p1, p0 }, normal,
						{ glm::vec2(u0, Top), glm::vec2(u0 + 0.25f, Top), glm::vec2(u0 + 0.25f, 1.0f), glm::vec2(u0, 1.0f) });
				}

				City.Pieces.push_back(std::move(piece));
			};
			ring(1500.0f, 190.0f, -8.0f, 24, CityMaterial::Skyline, "ManCat.Skyline");
			ring(2900.0f, 430.0f, -20.0f, 20, /* A multiple of 4: the texture meets itself. */ CityMaterial::Mountains, "ManCat.Mountains");
		}

		void Builder::Finish()
		{
			for (auto& piece : Merged)
			{
				if (!piece.Mesh.Vertices.empty())
				{
					City.Pieces.push_back(std::move(piece));
				}
			}

			Merged.clear();

			for (auto& piece : City.Pieces)
			{
				Engine::ProceduralMeshes::GenerateTangents(piece.Mesh);
			}

			// Rain occlusion.
			City.OcclusionCell = 2.0f;
			City.OcclusionSize = 210;
			City.OcclusionOrigin = glm::vec2(-210.0f);
			City.Occlusion.assign(std::size_t(City.OcclusionSize) * City.OcclusionSize, -1.0e9f);

			for (const Box& box : City.Solids)
			{
				const int x0 = std::max(0, int((box.Min.x - City.OcclusionOrigin.x) / City.OcclusionCell));
				const int x1 = std::min(int(City.OcclusionSize) - 1, int((box.Max.x - City.OcclusionOrigin.x) / City.OcclusionCell));
				const int z0 = std::max(0, int((box.Min.z - City.OcclusionOrigin.y) / City.OcclusionCell));
				const int z1 = std::min(int(City.OcclusionSize) - 1, int((box.Max.z - City.OcclusionOrigin.y) / City.OcclusionCell));

				for (int z = z0; z <= z1; ++z)
				{
					for (int x = x0; x <= x1; ++x)
					{
						float& h = City.Occlusion[std::size_t(z) * City.OcclusionSize + std::size_t(x)];
						h = std::max(h, box.Max.y);
					}
				}
			}
		}

		void MakeTextures(std::vector<CityTexture>& out)
		{
			MakeFacades(out);
			// Ground textures carry no puddles (those are scattered decals, so nothing repeats) and
			// cover a lot of ground per tile, with per-slab tone so the grid never reads as a grid.
			MakeSurface(out, "Roof", 1, [](float u, float v, glm::vec3& c, float& r, float& m) {
				// Tar and gravel: grit, darker tar patches, faint streaks of grime.
				const float n = Fbm(u * 24.0f, v * 24.0f, 24, 3);
				const float patch = std::clamp((Fbm(u * 3.0f, v * 3.0f, 3, 8) - 0.45f) * 3.0f, 0.0f, 1.0f);
				const float grit = Hash(int(u * 1024.0f), int(v * 1024.0f), 4);
				const float stone = grit > 0.93f ? 1.0f : 0.0f;
				c = glm::vec3(0.15f, 0.145f, 0.15f) * (0.75f + 0.5f * n) * (1.0f - 0.35f * patch) + glm::vec3(0.08f * stone);
				r = 0.86f - 0.18f * patch + 0.08f * grit;
				m = 0.0f;
			}, 1024);
			MakeSurface(out, "Stone", 2, [](float u, float v, glm::vec3& c, float& r, float& m) {
				const float n = Fbm(u * 8.0f, v * 8.0f, 8, 11);
				const bool joint = std::fmod(v * 4.0f, 1.0f) < 0.03f || std::fmod(u * 2.0f + (int(v * 4.0f) % 2) * 0.5f, 1.0f) < 0.015f;
				c = glm::mix(Hex(0x4e4a44), Hex(0x6e6860), n) * (joint ? 0.6f : 1.0f);
				r = joint ? 0.9f : 0.7f - 0.2f * n;
				m = 0.0f;
			});
			MakeSurface(out, "Asphalt", 3, [](float u, float v, glm::vec3& c, float& r, float& m) {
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
			MakeSurface(out, "Sidewalk", 4, [](float u, float v, glm::vec3& c, float& r, float& m) {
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

			// Puddle shapes: ragged blobs in the alpha, the water itself dark and nearly a mirror.
			{
				constexpr std::uint32_t S = 512;
				Image base(S, S);
				Image surface(S, S);

				for (std::uint32_t y = 0; y < S; ++y)
				{
					for (std::uint32_t x = 0; x < S; ++x)
					{
						// Four different blobs, one per quadrant, each fading out before its edge.
						const float u = float(x) / float(S);
						const float v = float(y) / float(S);
						const float lu = std::fmod(u * 2.0f, 1.0f);
						const float lv = std::fmod(v * 2.0f, 1.0f);
						const float r = glm::length(glm::vec2(lu, lv) - 0.5f) * 2.0f;
						const float ragged = Fbm(u * 6.0f, v * 6.0f, 6, 71) - 0.5f + 0.35f * (Fbm(u * 24.0f, v * 24.0f, 24, 73) - 0.5f);
						const float border = std::clamp(std::min(std::min(lu, 1.0f - lu), std::min(lv, 1.0f - lv)) / 0.1f, 0.0f, 1.0f);
						// Blended over the ground: a wet film at the rim deepening to standing water,
						// never fully opaque, so the paving shows through darkened.
						const float depth = std::clamp((0.78f - r + ragged * 0.9f) * 2.6f, 0.0f, 1.0f) * border;
						const float alpha = 0.62f * Smooth(depth);
						base.Set(x, y, glm::vec3(0.03f, 0.032f, 0.036f), alpha);
						surface.Surface(x, y, 0.09f + 0.16f * (1.0f - depth), 0.0f);
					}
				}

				out.push_back({ "ManCat.PuddleBase", std::move(base.Data), true, true });
				out.push_back({ "ManCat.PuddleSurface", std::move(surface.Data), false, true });
			}
			MakeSurface(out, "Wood", 5, [](float u, float v, glm::vec3& c, float& r, float& m) {
				const float plank = std::floor(v * 8.0f);
				const float grain = std::sin(u * 80.0f + 6.0f * Fbm(u * 4.0f, v * 32.0f, 4, int(plank) + 40)) * 0.5f + 0.5f;
				const bool gap = std::fmod(v * 8.0f, 1.0f) < 0.04f;
				c = glm::mix(Hex(0x2a1e14), Hex(0x4a3524), grain) * (0.8f + 0.4f * Hash(int(plank), 0, 41)) * (gap ? 0.3f : 1.0f);
				r = 0.75f;
				m = 0.0f;
			});
			MakeSurface(out, "Container", 21, [](float u, float v, glm::vec3& c, float& r, float& m) {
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
			MakeSurface(out, "Metal", 6, [](float u, float v, glm::vec3& c, float& r, float& m) {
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

				out.push_back({ "ManCat.SkylineBase", std::move(base.Data), true, false });
				out.push_back({ "ManCat.SkylineGlow", std::move(glow.Data), true, true });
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

				out.push_back({ "ManCat.MountainsBase", std::move(base.Data), true, false });
				out.push_back({ "ManCat.MountainsGlow", std::move(glow.Data), true, true });
			}

			// Normal maps for every tiling surface: relief from the albedo's brightness (mortar
			// and seams sink, slabs and bricks stand proud), so light rakes across them instead
			// of sliding off flat plastic.
			const std::size_t made = out.size();

			for (std::size_t t = 0; t < made; ++t)
			{
				const std::string& name = out[t].Name;

				if (name == "ManCat.BrickBase" || name == "ManCat.ConcreteBase" || name == "ManCat.GlassBase" || name.size() < 4 ||
					name.compare(name.size() - 4, 4, "Base") != 0 || name.find("Skyline") != std::string::npos ||
					name.find("Mountains") != std::string::npos || name.find("Puddle") != std::string::npos)
				{
					continue;
				}

				const TextureImage& source = out[t].Image;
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

				out.push_back({ name.substr(0, name.size() - 4) + "Normal", std::move(normal.Data), false, true });
			}
		}

		std::shared_ptr<const CityData> Build()
		{
			Builder b;
			MakeTextures(b.City.Textures);
			b.Streets();
			b.Plaza();
			b.Docks();

			for (int i = -4; i < 4; ++i)
			{
				for (int j = -4; j < 4; ++j)
				{
					const float cx = float(i) * BlockSpacing + BlockSpacing * 0.5f;
					const float cz = float(j) * BlockSpacing + BlockSpacing * 0.5f;

					// The square, and the docks along the south shore.
					if (std::abs(cx) < 30.0f && std::abs(cz) < 30.0f)
					{
						continue;
					}

					if (cz > 130.0f && std::abs(cx) < 75.0f)
					{
						continue;
					}

					// The rooftop arena's building: one big flat roof.
					if (i == -3 && j == -3)
					{
						const std::string cell = "rooftop";
						const glm::vec3 origin(cx, 0.0f, cz);
						b.SolidBox(cell, CityMaterial::Sidewalk, { glm::vec3(cx - 14.0f, 0.0f, cz - 14.0f), glm::vec3(cx + 14.0f, 0.18f, cz + 14.0f) }, 12.0f, origin, Top | Sides);
						b.Building(cell, { glm::vec3(cx - 12.4f, 0.18f, cz - 12.4f), glm::vec3(cx + 12.4f, 0.18f, cz + 12.4f) }, 31.68f, FacadeStyle::Concrete, false, true);
						Arena arena;
						arena.Name = "Helipad Rooftop";
						arena.Theme = ArenaTheme::Rooftop;
						arena.Centre = glm::vec3(cx, 31.68f, cz);
						arena.Radius = 10.5f;
						arena.Thugs = 10;
						arena.BatThugs = 5;
						arena.Ninjas = 3;
						arena.Ambience = "arena_rooftop_loop";
						arena.Chairs = { arena.Centre + glm::vec3(6.0f, 0.0f, 6.0f), arena.Centre + glm::vec3(-6.5f, 0.0f, 5.0f), arena.Centre + glm::vec3(5.0f, 0.0f, -7.0f) };
						// The H.
						CityPiece pad;
						pad.Name = "ManCat.Helipad";
						pad.Material = CityMaterial::LampGlow;
						pad.Position = arena.Centre;
						pad.Shadows = false;
						AddBox(pad.Mesh, { arena.Centre + glm::vec3(-2.0f, 0.0f, -2.6f), arena.Centre + glm::vec3(-1.2f, 0.07f, 2.6f) }, arena.Centre, 1.0f, Top);
						AddBox(pad.Mesh, { arena.Centre + glm::vec3(1.2f, 0.0f, -2.6f), arena.Centre + glm::vec3(2.0f, 0.07f, 2.6f) }, arena.Centre, 1.0f, Top);
						AddBox(pad.Mesh, { arena.Centre + glm::vec3(-1.2f, 0.0f, -0.4f), arena.Centre + glm::vec3(1.2f, 0.07f, 0.4f) }, arena.Centre, 1.0f, Top);
						b.City.Pieces.push_back(std::move(pad));
						b.Light(arena.Centre + glm::vec3(8.0f, 2.0f, 8.0f), Hex(0xff4030), 200.0f, 12.0f);
						b.Light(arena.Centre + glm::vec3(-8.0f, 2.0f, -8.0f), Hex(0x80b0ff), 260.0f, 14.0f);
						b.City.Arenas.push_back(arena);
						continue;
					}

					b.Block(i, j);
				}
			}

			// Neon Row: signs over the crossing at (80, -80); the night market at (-80, 60).
			{
				Arena alley;
				alley.Name = "Neon Row";
				alley.Theme = ArenaTheme::Alley;
				alley.Centre = glm::vec3(80.0f, 0.0f, -80.0f);
				alley.Radius = 12.5f;
				alley.Thugs = 14;
				alley.BatThugs = 6;
				alley.Ninjas = 4;
				alley.Ambience = "arena_alley_loop";
				alley.Chairs = { alley.Centre + glm::vec3(4.0f, 0.0f, 4.0f), alley.Centre + glm::vec3(-4.5f, 0.0f, 3.0f), alley.Centre + glm::vec3(3.0f, 0.0f, -5.0f),
					alley.Centre + glm::vec3(-3.0f, 0.0f, -4.0f) };
				b.City.Fires.push_back(alley.Centre + glm::vec3(5.5f, 0.0f, -5.5f));
				b.City.Fires.push_back(alley.Centre + glm::vec3(-5.5f, 0.0f, 5.5f));
				b.City.Arenas.push_back(alley);

				Arena market;
				market.Name = "Lantern Market";
				market.Theme = ArenaTheme::Market;
				market.Centre = glm::vec3(-80.0f, 0.0f, 40.0f);
				market.Radius = 13.0f;
				market.Thugs = 16;
				market.BatThugs = 6;
				market.Ninjas = 3;
				market.Ambience = "arena_market_loop";
				market.Chairs = { market.Centre + glm::vec3(3.0f, 0.0f, 6.0f), market.Centre + glm::vec3(-3.0f, 0.0f, 7.0f), market.Centre + glm::vec3(2.0f, 0.0f, -7.0f) };

				// Stalls along the street and strings of red lanterns.
				for (int k = 0; k < 6; ++k)
				{
					const float z = market.Centre.z - 15.0f + 6.0f * float(k);
					const float x = market.Centre.x + (k % 2 == 0 ? -4.6f : 4.6f);
					b.SolidBox("market", CityMaterial::Wood, { glm::vec3(x - 1.0f, 0.0f, z - 1.4f), glm::vec3(x + 1.0f, 1.0f, z + 1.4f) }, 1.5f, market.Centre);
					b.SolidBox("market", CityMaterial::ContainerRed, { glm::vec3(x - 1.2f, 2.3f, z - 1.6f), glm::vec3(x + 1.2f, 2.45f, z + 1.6f) }, 1.5f, market.Centre);

					for (const float px : { x - 1.0f, x + 1.0f })
					{
						AddBox(b.Piece("market", CityMaterial::Metal, market.Centre).Mesh, { glm::vec3(px - 0.05f, 0.0f, z - 0.05f), glm::vec3(px + 0.05f, 2.3f, z + 0.05f) },
							market.Centre, 1.0f);
					}
				}

				static const MeshData lantern = Engine::ProceduralMeshes::MakeSphere(0.5f, 12, 8);
				CityPiece lanterns;
				lanterns.Name = "ManCat.Lanterns";
				lanterns.Material = CityMaterial::ContainerRed;
				lanterns.Emission = glm::vec3(5.0f, 0.9f, 0.3f);
				lanterns.Position = market.Centre;
				lanterns.Shadows = false;

				for (int k = 0; k < 14; ++k)
				{
					const glm::vec3 at = market.Centre + glm::vec3(-5.0f + 10.0f * float(k % 2), 5.2f + 0.3f * std::sin(float(k)), -18.0f + 2.8f * float(k));
					AddShape(lanterns.Mesh, lantern, at - market.Centre, Scale({ 0.55f, 0.7f, 0.55f }));

					if (k % 3 == 0)
					{
						b.Light(at - glm::vec3(0.0f, 0.6f, 0.0f), Hex(0xff5030), 160.0f, 9.0f);
					}
				}

				b.City.Pieces.push_back(std::move(lanterns));
				b.City.Arenas.push_back(market);
			}

			// Signs: on the faces of buildings round the neon crossing and along the avenues.
			{
				const char* names[] = { "MEOW MART", "NINE LIVES PAWN", "CATNIP CLUB", "HAIRBALL HOTEL", "LITTER BOX BAR", "WHISKERS DINER", "TUNA TOWN",
					"PURRGATORY", "SCRATCH POST", "THE LAST LIFE", "KITTY CASINO", "MOUSETRAP TOYS" };
				const glm::vec3 colours[] = { Hex(0xff2d95), Hex(0x2de2ff), Hex(0xffb020), Hex(0x7dff4a), Hex(0xb040ff), Hex(0xff4030) };
				int n = 0;
				const auto place = [&](const glm::vec3& at, const glm::vec3& normal, float width)
				{
					b.Sign(at, normal, width, names[n % 12], colours[n % 6]);
					++n;
				};
				// The four corners of the crossing at (80, -80): block faces at +-14 from the street centre lines.
				place({ 66.4f - 0.2f, 8.0f, -86.0f }, { 1, 0, 0 }, 6.0f);
				place({ 93.6f + 0.2f, 7.0f, -74.0f }, { -1, 0, 0 }, 7.0f);
				place({ 86.0f, 9.0f, -66.4f + 0.2f }, { 0, 0, -1 }, 7.0f);
				place({ 74.0f, 6.0f, -93.6f - 0.2f }, { 0, 0, 1 }, 6.5f);
				place({ 66.4f - 0.2f, 13.0f, -100.0f }, { 1, 0, 0 }, 5.0f);
				place({ 93.6f + 0.2f, 12.0f, -60.0f }, { -1, 0, 0 }, 6.0f);
				// Along the avenues.
				place({ -26.4f - 0.2f, 7.0f, 60.0f }, { 1, 0, 0 }, 5.5f);
				place({ 26.4f + 0.2f, 8.0f, -60.0f }, { -1, 0, 0 }, 6.0f);
				place({ -60.0f, 7.0f, -26.4f - 0.2f }, { 0, 0, 1 }, 6.5f);
				place({ 60.0f, 6.5f, 26.4f + 0.2f }, { 0, 0, -1 }, 6.0f);
				place({ -93.6f - 0.2f + 27.2f, 7.5f, 40.0f }, { 1, 0, 0 }, 6.0f);
				place({ 100.0f, 8.0f, 53.6f + 0.2f }, { 0, 0, -1 }, 6.0f);
			}

			b.Backdrop();
			b.Finish();

			// The hero's perch for the title screen: a stone cat high over the square.
			Perch best = b.City.Perches.empty() ? Perch{ glm::vec3(0.0f, 46.0f, -18.0f), 0.0f } : b.City.Perches.front();
			float score = -1e9f;

			for (const Perch& perch : b.City.Perches)
			{
				const float distance = glm::length(glm::vec2(perch.Position.x, perch.Position.z - 10.0f));
				const float s = perch.Position.y * 1.5f - distance;

				if (distance < 90.0f && perch.Position.y < 70.0f && s > score)
				{
					score = s;
					best = perch;
				}
			}

			b.City.MenuPerch = best;
			b.City.Start = best;
			return std::make_shared<const CityData>(std::move(b.City));
		}

		std::mutex cityMutex;
		std::shared_ptr<const CityData> cityCache;
		std::atomic<bool> cityReady{ false };

	} // namespace

	std::shared_ptr<const CityData> PrepareCity()
	{
		std::lock_guard lock(cityMutex);

		if (!cityCache)
		{
			cityCache = Build();
			cityReady = true;
		}

		return cityCache;
	}

	bool IsCityReady()
	{
		return cityReady;
	}

	float GroundAt(const CityData& city, float x, float z, float fromY, float step)
	{
		float best = -1000.0f;

		for (const Box& box : city.Solids)
		{
			if (x >= box.Min.x && x <= box.Max.x && z >= box.Min.z && z <= box.Max.z && box.Max.y <= fromY + step && box.Max.y > best)
			{
				best = box.Max.y;
			}
		}

		return best;
	}

	bool PushOut(const CityData& city, glm::vec3& feet, float radius, float height, glm::vec3* wallNormal)
	{
		bool touched = false;

		for (const Box& box : city.Solids)
		{
			// Only what stands in the way: not the floor under the feet (or a step up), not overhead.
			if (box.Max.y <= feet.y + 0.45f || box.Min.y >= feet.y + height)
			{
				continue;
			}

			const float cx = std::clamp(feet.x, box.Min.x, box.Max.x);
			const float cz = std::clamp(feet.z, box.Min.z, box.Max.z);
			glm::vec2 d(feet.x - cx, feet.z - cz);
			const float dist2 = glm::dot(d, d);

			if (dist2 >= radius * radius)
			{
				continue;
			}

			glm::vec2 normal;
			float push;

			if (dist2 > 1e-8f)
			{
				const float dist = std::sqrt(dist2);
				normal = d / dist;
				push = radius - dist;
			}
			else
			{
				// Inside: out through the nearest side.
				const float left = feet.x - box.Min.x;
				const float right = box.Max.x - feet.x;
				const float back = feet.z - box.Min.z;
				const float front = box.Max.z - feet.z;
				const float m = std::min({ left, right, back, front });
				normal = m == left ? glm::vec2(-1, 0) : m == right ? glm::vec2(1, 0) : m == back ? glm::vec2(0, -1) : glm::vec2(0, 1);
				push = m + radius;
			}

			feet.x += normal.x * push;
			feet.z += normal.y * push;
			touched = true;

			if (wallNormal)
			{
				*wallNormal = glm::vec3(normal.x, 0.0f, normal.y);
			}
		}

		return touched;
	}

	std::optional<LedgeHit> FindLedge(const CityData& city, const glm::vec3& eye, const glm::vec3& aim, const glm::vec3& from, float maxAngle, float maxDistance)
	{
		std::optional<LedgeHit> best;
		float bestScore = 1e9f;
		const float cosMax = std::cos(maxAngle);
		const glm::vec3 feet = from - glm::vec3(0.0f, 1.2f, 0.0f);

		// What the crosshair is actually on: the first building along the aim. Its own edge wins
		// over one behind it that only peeks out nearby.
		const Box* aimed = nullptr;
		float aimedAt = maxDistance + 40.0f;

		for (const Box& box : city.Solids)
		{
			if (box.Max.x - box.Min.x > 300.0f)
			{
				continue;
			}

			float tmin = 0.0f;
			float tmax = aimedAt;
			bool hit = true;

			for (int axis = 0; axis < 3 && hit; ++axis)
			{
				if (std::abs(aim[axis]) < 1e-6f)
				{
					hit = eye[axis] >= box.Min[axis] && eye[axis] <= box.Max[axis];
				}
				else
				{
					float t1 = (box.Min[axis] - eye[axis]) / aim[axis];
					float t2 = (box.Max[axis] - eye[axis]) / aim[axis];

					if (t1 > t2)
					{
						std::swap(t1, t2);
					}

					tmin = std::max(tmin, t1);
					tmax = std::min(tmax, t2);
					hit = tmin <= tmax;
				}
			}

			if (hit && tmin > 0.5f && tmin < aimedAt)
			{
				aimedAt = tmin;
				aimed = &box;
			}
		}

		for (const Box& box : city.Solids)
		{
			const glm::vec3 size = box.Max - box.Min;

			// Skip the ground and tiny props; anything worth standing on counts.
			if (size.x > 300.0f || box.Max.y < from.y - 1.0f || (size.x < 0.8f && size.z < 0.8f))
			{
				continue;
			}

			const glm::vec3 c = box.Centre();

			if (glm::length(glm::vec2(c.x - from.x, c.z - from.z)) > maxDistance + std::max(size.x, size.z))
			{
				continue;
			}

			// Where the aim crosses the top's plane, clamped onto the rim.
			const float y = box.Max.y;
			glm::vec3 onPlane;

			if (std::abs(aim.y) > 1e-3f && (y - eye.y) / aim.y > 0.0f)
			{
				onPlane = eye + aim * ((y - eye.y) / aim.y);
			}
			else
			{
				onPlane = eye + aim * glm::length(c - eye);
				onPlane.y = y;
			}

			glm::vec3 p(std::clamp(onPlane.x, box.Min.x, box.Max.x), y, std::clamp(onPlane.z, box.Min.z, box.Max.z));
			// Onto the nearest edge.
			const float dl = p.x - box.Min.x;
			const float dr = box.Max.x - p.x;
			const float db = p.z - box.Min.z;
			const float df = box.Max.z - p.z;
			const float m = std::min({ dl, dr, db, df });
			glm::vec3 outward;

			if (m == dl)
			{
				p.x = box.Min.x;
				outward = { -1, 0, 0 };
			}
			else if (m == dr)
			{
				p.x = box.Max.x;
				outward = { 1, 0, 0 };
			}
			else if (m == db)
			{
				p.z = box.Min.z;
				outward = { 0, 0, -1 };
			}
			else
			{
				p.z = box.Max.z;
				outward = { 0, 0, 1 };
			}

			const glm::vec3 to = p - eye;
			const float distance = glm::length(to);

			if (distance < 2.0f || glm::length(p - from) > maxDistance || glm::length(p - from) < 3.0f)
			{
				continue;
			}

			const float c0 = glm::dot(to / distance, aim);

			if (c0 < cosMax)
			{
				continue;
			}

			// Something standing on this top (a higher box over the same spot) hides it.
			bool covered = false;

			for (const Box& other : city.Solids)
			{
				if (&other != &box && other.Min.y <= y + 0.05f && other.Max.y > y + 0.3f && p.x > other.Min.x - 0.05f && p.x < other.Max.x + 0.05f &&
					p.z > other.Min.z - 0.05f && p.z < other.Max.z + 0.05f)
				{
					covered = true;
					break;
				}
			}

			if (covered)
			{
				continue;
			}

			const float angle = std::acos(std::clamp(c0, -1.0f, 1.0f));
			// Prefer what is near the crosshair, then what is higher; the building the crosshair
			// is on beats anything behind it, and an edge further away than that building is
			// only taken if nothing on it is offered.
			float score = angle - 0.002f * (y - from.y);

			if (aimed)
			{
				if (&box == aimed)
				{
					score -= 0.3f;
				}
				else if (distance > aimedAt + 1.5f)
				{
					score += 0.15f;
				}
			}

			if (!best || score < bestScore)
			{
				const glm::vec3 lip = p + outward * 0.3f + glm::vec3(0.0f, 0.3f, 0.0f);

				// Seen from the camera, seen from the hero, and a clear line for the pull itself
				// (low, middle and high on the body, to where he hangs under the lip): never a
				// ledge round the far side of a building, and never a pull through one.
				if (!LineOfSight(city, eye, lip) || !LineOfSight(city, from + glm::vec3(0.0f, 1.4f, 0.0f), lip))
				{
					continue;
				}

				const glm::vec3 arrive = p + outward * 0.45f - glm::vec3(0.0f, 1.25f, 0.0f);
				bool clear = true;

				for (const float h : { 0.35f, 0.95f, 1.6f })
				{
					if (!LineOfSight(city, feet + glm::vec3(0.0f, h, 0.0f), arrive + glm::vec3(0.0f, h, 0.0f)))
					{
						clear = false;
						break;
					}
				}

				if (!clear)
				{
					continue;
				}

				best = LedgeHit{ p, outward, angle, glm::length(p - from) };
				bestScore = score;
			}
		}

		return best;
	}

	bool LineOfSight(const CityData& city, const glm::vec3& from, const glm::vec3& to)
	{
		const glm::vec3 d = to - from;
		const float length = glm::length(d);

		if (length < 1e-4f)
		{
			return true;
		}

		const glm::vec3 dir = d / length;
		const float limit = std::max(length - 0.4f, 0.0f);

		for (const Box& box : city.Solids)
		{
			// Slab test.
			float tmin = 0.0f;
			float tmax = limit;
			bool hit = true;

			for (int axis = 0; axis < 3 && hit; ++axis)
			{
				if (std::abs(dir[axis]) < 1e-6f)
				{
					if (from[axis] < box.Min[axis] || from[axis] > box.Max[axis])
					{
						hit = false;
					}
				}
				else
				{
					float t1 = (box.Min[axis] - from[axis]) / dir[axis];
					float t2 = (box.Max[axis] - from[axis]) / dir[axis];

					if (t1 > t2)
					{
						std::swap(t1, t2);
					}

					tmin = std::max(tmin, t1);
					tmax = std::min(tmax, t2);
					hit = tmin <= tmax;
				}
			}

			if (hit)
			{
				return false;
			}
		}

		return true;
	}

	namespace
	{

		struct NamedTexture
		{
			std::string Name;
			Swim::Assets::TextureAsset Asset;
		};

		struct CharacterContent
		{
			std::vector<NamedTexture> Textures;
			std::array<CharacterMeshes, std::size_t(Look::Count)> Looks;
			Engine::ProceduralMeshes::SkinnedMeshData Cape;
		};

		NamedTexture Named(const char* name, const TextureImage& image, bool srgb, bool mips)
		{
			return { name, Engine::MakeTextureAsset(image.Width, image.Height, image.Rgba, srgb, mips) };
		}

		std::array<NamedTexture, 3> MakeCapeTextures()
		{
			std::array<NamedTexture, 3> out;
		// The cape: ballistic ripstop, a raised grid in a fine weave, soft creases, a heavier
		// hem round the edge. Glossier on the grid threads, matte between.
		constexpr std::uint32_t S = 512;
		Image base(S, S);
		Image surface(S, S);
		std::vector<float> relief(std::size_t(S) * S);

		for (std::uint32_t y = 0; y < S; ++y)
		{
			for (std::uint32_t x = 0; x < S; ++x)
			{
				const float u = float(x) / float(S);
				const float v = float(y) / float(S);
				// Ripstop squares about 4 mm across: fine enough to read as texture up close and
				// to melt into a soft sheen further off (the mips average it).
				const bool grid = (x % 5) == 0 || (y % 5) == 0;
				const float weave = ((x + y) % 2 == 0) ? 1.0f : 0.0f;
				const float crease = Fbm(u * 3.0f, v * 5.0f, 3, 91);
				const float edge = std::min(std::min(u, 1.0f - u), 1.0f - v);
				const float hem = edge < 0.03f ? 1.0f : 0.0f;
				const float tone = 0.085f + 0.03f * crease + (grid ? 0.006f : 0.0f) + 0.004f * weave + 0.015f * hem; // sRGB: deep charcoal, not void black.
				base.Set(x, y, glm::vec3(tone, tone * 1.02f, tone * 1.15f));
				surface.Surface(x, y, (grid ? 0.6f : 0.72f) - 0.08f * crease, 0.0f);
				relief[std::size_t(y) * S + x] = 0.5f * crease + (grid ? 0.06f : 0.0f) + 0.02f * weave + 0.3f * hem;
			}
		}

		Image normal(S, S);

		for (std::uint32_t y = 0; y < S; ++y)
		{
			for (std::uint32_t x = 0; x < S; ++x)
			{
				const auto at = [&](int px, int py) { return relief[std::size_t((py + int(S)) % int(S)) * S + std::size_t((px + int(S)) % int(S))]; };
				const float gx = (at(int(x) + 1, int(y)) - at(int(x) - 1, int(y))) * 2.0f;
				const float gy = (at(int(x), int(y) + 1) - at(int(x), int(y) - 1)) * 2.0f;
				normal.Set(x, y, glm::normalize(glm::vec3(-gx, gy, 1.0f)) * 0.5f + 0.5f);
			}
		}

		out[0] = { "ManCat.CapeBase", Engine::MakeTextureAsset(S, S, base.Data.Rgba, true, true) };
		out[1] = { "ManCat.CapeSurface", Engine::MakeTextureAsset(S, S, surface.Data.Rgba, false, true) };
		out[2] = { "ManCat.CapeNormal", Engine::MakeTextureAsset(S, S, normal.Data.Rgba, false, true) };
			return out;
		}

		// Any thread: helper threads share it out.
		CharacterContent MakeCharacters()
		{
			constexpr int Looks = int(Look::Count);
			CharacterContent out;
			std::array<NamedTexture, 7> textures;
			Racing::ForEachTask(Looks + 4,
				[&](int task)
				{
					if (task < Looks)
					{
						out.Looks[std::size_t(task)] = BuildCharacter(static_cast<Look>(task));
					}
					else if (task == Looks)
					{
						const auto atlas = BuildAtlasImages();
						textures[0] = Named("ManCat.Atlas", atlas.Color, true, true);
						textures[1] = Named("ManCat.AtlasSurface", atlas.Surface, false, true);
						textures[2] = Named("ManCat.AtlasNormal", atlas.Normal, false, true);
					}
					else if (task == Looks + 1)
					{
						textures[3] = Named("ManCat.Fur", BuildFurTexture(), true, false);
						out.Cape = Cape::BuildMesh();
					}
					else if (task == Looks + 2)
					{
						auto cape = MakeCapeTextures();
						std::move(cape.begin(), cape.end(), textures.begin() + 4);
					}
					else
					{
						PrepareSky();
					}
				});
			std::move(textures.begin(), textures.end(), std::back_inserter(out.Textures));
			return out;
		}

		struct CityAssets
		{
			std::vector<NamedTexture> Textures;
			std::vector<std::pair<std::string, Swim::Assets::MeshAsset>> Meshes;
		};

		CityAssets MakeCityAssets()
		{
			const auto city = PrepareCity();
			CityAssets out;
			out.Textures.resize(city->Textures.size());
			out.Meshes.resize(city->Pieces.size());
			const int textures = int(out.Textures.size());
			Racing::ForEachTask(textures + int(out.Meshes.size()),
				[&](int task)
				{
					if (task < textures)
					{
						const CityTexture& from = city->Textures[std::size_t(task)];
						out.Textures[std::size_t(task)] = Named(from.Name.c_str(), from.Image, from.Srgb, from.Mips);
						return;
					}

					const CityPiece& piece = city->Pieces[std::size_t(task - textures)];
					out.Meshes[std::size_t(task - textures)] = { piece.Name, Engine::ProceduralMeshes::ToMeshAsset(piece.Mesh) };
				});
			return out;
		}

		// What the loading screen is waiting for. The tasks come last: they end before the rest goes.
		CityAssets cityAssets;
		std::size_t nextTexture = 0;
		std::size_t nextMesh = 0;
		std::vector<Engine::MeshLibrary::TextureHandle> streaming; // Handed over, not on the GPU yet.
		bool contentStarted = false;
		bool contentDone = false;
		Swim::Jobs::BackgroundTask<CharacterContent> characterTask;
		Swim::Jobs::BackgroundTask<CityAssets> cityTask;

	} // namespace

	void StartContent(Engine::Scene& scene)
	{
		if (contentStarted)
		{
			return;
		}

		contentStarted = true;
		Racing::AtShutdown(
			[]
			{
				characterTask.Stop();
				cityTask.Stop();
			});
		const auto* render = scene.GetRenderServices();

		if (render && render->HasRenderer() && !render->Meshes->FindTexture("ManCat.Atlas").IsValid())
		{
			characterTask.Start("Man Cat characters", [](const std::atomic<bool>&) { return MakeCharacters(); });
		}

		cityTask.Start("Man Cat city", [](const std::atomic<bool>&) { return MakeCityAssets(); });
	}

	bool AreCharactersMade()
	{
		return !characterTask.IsActive() || characterTask.IsReady();
	}

	bool UpdateContent(Engine::Scene& scene)
	{
		if (contentDone)
		{
			return true;
		}

		if (cityTask.IsActive())
		{
			if (!cityTask.IsReady())
			{
				return false;
			}

			cityAssets = cityTask.Take();
			nextTexture = nextMesh = 0;
		}

		if (auto* render = scene.GetRenderServices(); render && render->HasRenderer())
		{
			auto& meshes = *render->Meshes;
			const auto until = std::chrono::steady_clock::now() + std::chrono::milliseconds(3);

			while (std::chrono::steady_clock::now() < until && nextTexture < cityAssets.Textures.size())
			{
				NamedTexture& texture = cityAssets.Textures[nextTexture++];

				if (!meshes.FindTexture(texture.Name).IsValid())
				{
					streaming.push_back(meshes.RegisterTexture(texture.Name, std::move(texture.Asset)));
				}
			}

			while (std::chrono::steady_clock::now() < until && nextMesh < cityAssets.Meshes.size())
			{
				auto& [name, mesh] = cityAssets.Meshes[nextMesh++];

				if (!meshes.Find(name).IsValid())
				{
					meshes.Register(name, std::move(mesh));
				}
			}

			std::erase_if(streaming, [&](const auto& texture) { return meshes.IsResident(texture); });

			if (nextTexture < cityAssets.Textures.size() || nextMesh < cityAssets.Meshes.size() || !streaming.empty())
			{
				return false;
			}
		}

		cityAssets = {};
		contentDone = AreCharactersMade();
		return contentDone;
	}

	float GetContentProgress()
	{
		if (contentDone)
		{
			return 1.0f;
		}

		const std::size_t total = cityAssets.Textures.size() + cityAssets.Meshes.size();
		return total == 0 ? 0.0f : float(nextTexture + nextMesh - std::min(nextTexture, streaming.size())) / float(total);
	}

	CharacterMaterials EnsureCharacterAssets(Engine::Scene& scene)
	{
		CharacterMaterials out;
		auto* render = scene.GetRenderServices();

		if (!render || !render->HasRenderer() || !render->Bridge)
		{
			return out;
		}

		auto& meshes = *render->Meshes;

		if (characterTask.IsActive() || !meshes.FindTexture("ManCat.Atlas").IsValid())
		{
			CharacterContent made = characterTask.IsActive() ? characterTask.Take() : MakeCharacters();

			for (NamedTexture& texture : made.Textures)
			{
				if (!meshes.FindTexture(texture.Name).IsValid())
				{
					meshes.RegisterTexture(texture.Name, std::move(texture.Asset));
				}
			}

			for (int i = 0; i < int(Look::Count); ++i)
			{
				const Look look = static_cast<Look>(i);
				const CharacterMeshes& built = made.Looks[std::size_t(i)];

				if (render->Bridge->HasSkinnedMesh(MeshName(look)))
				{
					continue;
				}

				render->Bridge->RegisterSkinnedMesh(MeshName(look), built.Body);

				if (!built.Fur.Mesh.Vertices.empty())
				{
					render->Bridge->RegisterSkinnedMesh(std::string(MeshName(look)) + ".Fur", built.Fur);
				}

				if (!built.Eyes.Mesh.Vertices.empty())
				{
					render->Bridge->RegisterSkinnedMesh(std::string(MeshName(look)) + ".Eyes", built.Eyes);
				}
			}

			if (!render->Bridge->HasSkinnedMesh("ManCat.Cape"))
			{
				render->Bridge->RegisterSkinnedMesh("ManCat.Cape", made.Cape);
			}
		}

		// A new bridge (another device) needs the meshes again; the textures are still there.
		for (int i = 0; i < int(Look::Count); ++i)
		{
			const Look look = static_cast<Look>(i);

			if (!render->Bridge->HasSkinnedMesh(MeshName(look)))
			{
				const CharacterMeshes built = BuildCharacter(look);
				render->Bridge->RegisterSkinnedMesh(MeshName(look), built.Body);

				if (!built.Fur.Mesh.Vertices.empty())
				{
					render->Bridge->RegisterSkinnedMesh(std::string(MeshName(look)) + ".Fur", built.Fur);
				}

				if (!built.Eyes.Mesh.Vertices.empty())
				{
					render->Bridge->RegisterSkinnedMesh(std::string(MeshName(look)) + ".Eyes", built.Eyes);
				}
			}
		}

		if (!render->Bridge->HasSkinnedMesh("ManCat.Cape"))
		{
			render->Bridge->RegisterSkinnedMesh("ManCat.Cape", Cape::BuildMesh());
		}

		auto& materials = *render->Materials;
		Engine::MaterialDesc body;
		body.Name = "ManCat.Body";
		body.BaseColorTexture = meshes.FindTexture("ManCat.Atlas");
		body.MetallicRoughnessTexture = meshes.FindTexture("ManCat.AtlasSurface");
		body.NormalTexture = meshes.FindTexture("ManCat.AtlasNormal");
		body.NormalScale = 1.0f;
		body.Metallic = 1.0f;
		body.Rain = Engine::SurfaceRain::Body;
		body.Roughness = 1.0f;
		out.Hero = materials.GetOrCreate(body);
		out.Thug = out.Hero;
		Engine::MaterialDesc fur;
		fur.Name = "ManCat.FurShells";
		fur.BaseColorTexture = meshes.FindTexture("ManCat.Fur");
		fur.Blend = Engine::MaterialBlend::Masked;
		fur.AlphaCutoff = 0.5f;
		fur.Roughness = 0.9f;
		fur.DoubleSided = true;
		out.Fur = materials.GetOrCreate(fur);
		Engine::MaterialDesc eyes;
		eyes.Name = "ManCat.Eyes";
		eyes.BaseColor = { 0.9f, 0.95f, 1.0f, 1.0f };
		eyes.Emissive = { 2.2f, 2.5f, 3.0f };
		eyes.Roughness = 0.1f;
		out.Eyes = materials.GetOrCreate(eyes);
		Engine::MaterialDesc cape;
		cape.Name = "ManCat.Cape";
		cape.BaseColorTexture = meshes.FindTexture("ManCat.CapeBase");
		cape.MetallicRoughnessTexture = meshes.FindTexture("ManCat.CapeSurface");
		cape.NormalTexture = meshes.FindTexture("ManCat.CapeNormal");
		cape.Roughness = 1.0f;
		cape.Metallic = 1.0f;
		cape.DoubleSided = true;
		cape.Rain = Engine::SurfaceRain::Body;
		out.Cape = materials.GetOrCreate(cape);
		Engine::MaterialDesc ice;
		ice.Name = "ManCat.Ice";
		ice.BaseColor = { 0.55f, 0.8f, 1.0f, 1.0f };
		ice.Emissive = { 0.05f, 0.18f, 0.35f };
		ice.Roughness = 0.08f;
		ice.Metallic = 0.0f;
		out.Ice = materials.GetOrCreate(ice);
		return out;
	}

	std::vector<entt::entity> SpawnCity(Engine::Scene& scene, const CityData& city)
	{
		std::vector<entt::entity> entities;
		auto* render = scene.GetRenderServices();
		const bool drawn = render && render->HasRenderer();
		std::array<std::uint32_t, std::size_t(CityMaterial::Count)> sets{};

		if (drawn)
		{
			auto& meshes = *render->Meshes;

			for (const CityTexture& texture : city.Textures)
			{
				if (!meshes.FindTexture(texture.Name).IsValid())
				{
					meshes.RegisterTexture(texture.Name, texture.Image.Width, texture.Image.Height, texture.Image.Rgba, texture.Srgb, texture.Mips);
				}
			}

			auto& materials = *render->Materials;
			const auto textured = [&](CityMaterial which, const char* name, const char* prefix, float emission, Engine::MaterialBlend blend = Engine::MaterialBlend::Opaque)
			{
				Engine::MaterialDesc desc;
				desc.Name = std::string("ManCat.") + name;
				desc.BaseColorTexture = meshes.FindTexture(std::string("ManCat.") + prefix + "Base");
				const auto surface = meshes.FindTexture(std::string("ManCat.") + prefix + "Surface");

				if (const auto normal = meshes.FindTexture(std::string("ManCat.") + prefix + "Normal"); normal.IsValid())
				{
					desc.NormalTexture = normal;
					desc.NormalScale = 1.0f;
				}

				if (surface.IsValid())
				{
					desc.MetallicRoughnessTexture = surface;
					desc.Metallic = 1.0f;
					desc.Roughness = 1.0f;
				}
				else
				{
					desc.Roughness = 0.8f;
				}

				if (emission > 0.0f)
				{
					desc.EmissiveTexture = meshes.FindTexture(std::string("ManCat.") + prefix + "Glow");
					desc.Emissive = { emission, emission, emission };
				}

				desc.Blend = blend;
				desc.DoubleSided = blend == Engine::MaterialBlend::Masked;
				desc.Rain = blend == Engine::MaterialBlend::Opaque ? Engine::SurfaceRain::World : Engine::SurfaceRain::None;
				sets[std::size_t(which)] = materials.GetOrCreate(desc);
			};
			textured(CityMaterial::Brick, "MatBrick", "Brick", 0.75f);
			textured(CityMaterial::Concrete, "MatConcrete", "Concrete", 0.6f);
			textured(CityMaterial::Glass, "MatGlass", "Glass", 0.55f);
			textured(CityMaterial::Roof, "MatRoof", "Roof", 0.0f);
			textured(CityMaterial::Stone, "MatStone", "Stone", 0.0f);
			textured(CityMaterial::Seawall, "MatSeawall", "Stone", 0.0f);
			textured(CityMaterial::Asphalt, "MatAsphalt", "Asphalt", 0.0f);
			textured(CityMaterial::Sidewalk, "MatSidewalk", "Sidewalk", 0.0f);
			textured(CityMaterial::Wood, "MatWood", "Wood", 0.0f);
			textured(CityMaterial::Metal, "MatMetal", "Metal", 0.0f);
			textured(CityMaterial::Skyline, "MatSkyline", "Skyline", 7.0f, Engine::MaterialBlend::Masked);
			textured(CityMaterial::Mountains, "MatMountains", "Mountains", 1.0f, Engine::MaterialBlend::Masked);
			textured(CityMaterial::Puddle, "MatPuddle", "Puddle", 0.0f, Engine::MaterialBlend::Transparent);
			// The three container paints over one pressed-steel texture.
			const std::pair<CityMaterial, glm::vec3> paints[] = { { CityMaterial::ContainerRed, SrgbColor(168, 62, 44) }, { CityMaterial::ContainerBlue, SrgbColor(52, 88, 124) }, { CityMaterial::ContainerGreen, SrgbColor(70, 104, 84) } };

			for (const auto& [which, paint] : paints)
			{
				Engine::MaterialDesc desc;
				desc.Name = "ManCat.Container" + std::to_string(int(which));
				desc.BaseColorTexture = meshes.FindTexture("ManCat.ContainerBase");
				desc.MetallicRoughnessTexture = meshes.FindTexture("ManCat.ContainerSurface");
				desc.NormalTexture = meshes.FindTexture("ManCat.ContainerNormal");
				desc.NormalScale = 1.6f;
				desc.BaseColor = { paint.r * 2.2f, paint.g * 2.2f, paint.b * 2.2f, 1.0f };
				desc.Metallic = 1.0f;
				desc.Roughness = 1.0f;
				desc.Rain = Engine::SurfaceRain::World;
				sets[std::size_t(which)] = materials.GetOrCreate(desc);
			}

			sets[std::size_t(CityMaterial::LampGlow)] = Material(materials, "ManCat.LampGlow", glm::vec3(1.0f, 0.8f, 0.5f), 0.0f, 0.4f, glm::vec3(9.0f, 6.0f, 3.2f));
			sets[std::size_t(CityMaterial::ClockFace)] = Material(materials, "ManCat.ClockFace", glm::vec3(0.9f, 0.85f, 0.7f), 0.0f, 0.3f, glm::vec3(5.0f, 4.4f, 3.0f));
		}

		int index = 0;

		for (const CityPiece& piece : city.Pieces)
		{
			if (!drawn)
			{
				break;
			}

			auto& meshes = *render->Meshes;
			auto handle = meshes.Find(piece.Name);

			if (!handle.IsValid())
			{
				handle = meshes.Register(piece.Name, piece.Mesh);
			}

			std::uint32_t material = sets[std::size_t(piece.Material)];

			if (!piece.SignTexture.empty())
			{
				Engine::MaterialDesc desc;
				desc.Name = "ManCat.Mat." + piece.SignTexture;
				desc.BaseColor = { 0.02f, 0.02f, 0.02f, 1.0f };
				desc.EmissiveTexture = meshes.FindTexture(piece.SignTexture);
				desc.Emissive = { 6.0f, 6.0f, 6.0f };
				desc.Roughness = 0.4f;
				material = render->Materials->GetOrCreate(desc);
			}
			else if (piece.Emission != glm::vec3(0.0f))
			{
				material = Material(*render->Materials, piece.Name + ".Mat", glm::vec3(0.5f, 0.05f, 0.03f), 0.0f, 0.5f, piece.Emission);
			}

			MeshSpawn spawn;
			spawn.Name = "City";
			spawn.Mesh = handle;
			spawn.Material = material;
			spawn.Position = piece.Position;
			spawn.Flags = Swim::Render::RenderObjectFlags::Visible | Swim::Render::RenderObjectFlags::Static |
						  (piece.Shadows ? Swim::Render::RenderObjectFlags::CastShadows : Swim::Render::RenderObjectFlags::None);
			entities.push_back(SpawnMesh(scene, spawn));
			++index;
		}

		// Colliders (ragdolls, thrown things, the camera).
		for (const Box& box : city.Solids)
		{
			const entt::entity e = scene.CreateEntity("Solid");
			scene.AddComponent<Engine::Transform>(e, Engine::Transform(box.Centre(), glm::vec3(1.0f)));
			AddBoxBody(scene, e, Engine::RigidbodyType::Static, glm::max(box.Half(), glm::vec3(0.02f)));
			entities.push_back(e);
		}

		for (const CityLight& l : city.Lights)
		{
			const entt::entity e = scene.CreateEntity("City light");
			scene.AddComponent<Engine::Transform>(e, Engine::Transform(l.Position, glm::vec3(1.0f)));
			Engine::Light light;
			light.Kind = Engine::LightKind::Point;
			light.Color = l.Color;
			light.Intensity = l.Intensity;
			light.Range = l.Range;
			scene.AddComponent<Engine::Light>(e, light);
			entities.push_back(e);
		}

		// Steam from vents and manholes, fire in the barrels.
		for (const glm::vec3& at : city.Steam)
		{
			Engine::ParticleEmitter steam;
			steam.Desc.Capacity = 160;
			steam.Desc.Rate = 14.0f;
			steam.Desc.Shape = Swim::Render::ParticleShape::Box;
			steam.Desc.ShapeExtent = { 0.4f, 0.05f, 0.4f };
			steam.Desc.ConeAngle = 0.35f;
			steam.Desc.SpeedMin = 0.8f;
			steam.Desc.SpeedMax = 1.8f;
			steam.Desc.Gravity = { 0.3f, 0.5f, 0.1f };
			steam.Desc.LifetimeMin = 2.5f;
			steam.Desc.LifetimeMax = 4.5f;
			steam.Desc.SizeMin = 0.6f;
			steam.Desc.SizeMax = 1.6f;
			steam.Desc.Material = Swim::Render::ParticleMaterial::Smoke;
			steam.Desc.ColorOverLife.KeyCount = 3;
			steam.Desc.ColorOverLife.Times = { 0.0f, 0.25f, 1.0f, 1.0f };
			steam.Desc.ColorOverLife.Colors = { { { 0.5f, 0.52f, 0.55f, 0.0f }, { 0.45f, 0.48f, 0.5f, 0.22f }, { 0.4f, 0.42f, 0.45f, 0.0f }, { 0.4f, 0.42f, 0.45f, 0.0f } } };
			const entt::entity e = scene.CreateEntity("Steam");
			scene.AddComponent<Engine::Transform>(e, Engine::Transform(at + glm::vec3(0.0f, 0.2f, 0.0f), glm::vec3(1.0f)));
			scene.AddComponent<Engine::ParticleEmitter>(e, steam);
			entities.push_back(e);
		}

		for (const glm::vec3& at : city.Fires)
		{
			const glm::vec3 floor(at.x, GroundAt(city, at.x, at.z, at.y + 1.0f), at.z);

			if (drawn)
			{
				static const Engine::ProceduralMeshes::MeshData barrel = Engine::ProceduralMeshes::MakeCylinder(0.5f, 1.0f, 16);
				auto handle = render->Meshes->Find("ManCat.Barrel");

				if (!handle.IsValid())
				{
					handle = render->Meshes->Register("ManCat.Barrel", barrel);
				}

				MeshSpawn spawn;
				spawn.Name = "Barrel";
				spawn.Mesh = handle;
				spawn.Material = sets[std::size_t(CityMaterial::Metal)];
				spawn.Position = floor + glm::vec3(0.0f, 0.5f, 0.0f);
				spawn.Scale = glm::vec3(0.62f, 1.0f, 0.62f);
				entities.push_back(SpawnMesh(scene, spawn));
			}

			Engine::ParticleEmitter fire;
			fire.Desc.Capacity = 220;
			fire.Desc.Rate = 60.0f;
			fire.Desc.Shape = Swim::Render::ParticleShape::Box;
			fire.Desc.ShapeExtent = { 0.25f, 0.05f, 0.25f };
			fire.Desc.ConeAngle = 0.3f;
			fire.Desc.SpeedMin = 0.6f;
			fire.Desc.SpeedMax = 1.6f;
			fire.Desc.Gravity = { 0.0f, 1.2f, 0.0f };
			fire.Desc.LifetimeMin = 0.4f;
			fire.Desc.LifetimeMax = 0.9f;
			fire.Desc.SizeMin = 0.15f;
			fire.Desc.SizeMax = 0.4f;
			fire.Desc.Material = Swim::Render::ParticleMaterial::Fire;
			fire.Desc.ColorOverLife.KeyCount = 3;
			fire.Desc.ColorOverLife.Times = { 0.0f, 0.3f, 1.0f, 1.0f };
			fire.Desc.ColorOverLife.Colors = { { { 4.0f, 1.6f, 0.4f, 0.9f }, { 2.5f, 0.6f, 0.1f, 0.7f }, { 0.3f, 0.05f, 0.02f, 0.0f }, { 0.3f, 0.05f, 0.02f, 0.0f } } };
			const entt::entity e = scene.CreateEntity("Barrel fire");
			scene.AddComponent<Engine::Transform>(e, Engine::Transform(floor + glm::vec3(0.0f, 1.0f, 0.0f), glm::vec3(1.0f)));
			scene.AddComponent<Engine::ParticleEmitter>(e, fire);
			Engine::Light light;
			light.Color = { 1.0f, 0.5f, 0.18f };
			light.Intensity = 220.0f;
			light.Range = 10.0f;
			scene.AddComponent<Engine::Light>(e, light);
			entities.push_back(e);
		}

		(void)index;
		return entities;
	}

} // namespace Game::ManCat

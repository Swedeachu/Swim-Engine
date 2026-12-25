#include "Tools/Bake/Bake.h"

#include "Tools/Bake/Paint.h"

#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <array>
#include <numbers>
#include <random>
#include <utility>

// Port Feline: an island city of brick and stone in the rain, built from boxes, one model for each
// block. Everything solid is an axis-aligned box: the game collides with them, grapples to their
// top edges and the rain stops at their roofs. Those boxes, the lights and the fires stand in
// Scenes/PortFeline.swimscene beside the models.
namespace ManCat::Bake
{

	namespace
	{

		using Engine::ProceduralMeshes::MeshData;

		constexpr float Pi = std::numbers::pi_v<float>;
		constexpr float BlockSpacing = 40.0f;
		constexpr float BlockSize = 28.0f;
		constexpr float IslandHalf = 190.0f;
		constexpr std::uint32_t Seed = 1987; // Another number, other buildings: then the boxes of the scene no longer fit.
		constexpr int MostSigns = 60;		 // On roofs.

		enum class FacadeStyle
		{
			Brick,
			Concrete,
			Glass
		};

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
			City Made;
			CitySet* Set = nullptr; // What is being built.
			std::mt19937 Random{ Seed };
			int Signs = 0;

			float Uniform(float a, float b) { return std::uniform_real_distribution<float>(a, b)(Random); }

			int Int(int a, int b) { return std::uniform_int_distribution<int>(a, b)(Random); }

			// Another model of the city; everything after goes into it.
			void Begin(const std::string& name, const glm::vec3& origin)
			{
				Set = &Made.Sets.emplace_back();
				Set->Name = name;
				Set->Origin = origin;
			}

			MeshData& Piece(CityMaterial material) { return Set->Meshes[material]; }

			void Solid(const Box& box)
			{
				Set->Solids.push_back(box);
			}

			void SolidBox(CityMaterial material, const Box& box, float uvScale, std::uint32_t faces = All)
			{
				Solid(box);
				AddBox(Piece(material), box, Set->Origin, uvScale, faces);
			}

			void Light(const glm::vec3& at, const glm::vec3& colour, float intensity, float range)
			{
				Set->Lights.push_back({ at, colour, intensity, range });
			}

			// A sitting stone cat on a corner (a perch for the hero).
			void Gargoyle(const glm::vec3& feet, float yaw)
			{
				static const MeshData sphere = Engine::ProceduralMeshes::MakeSphere(0.5f, 14, 8);
				static const MeshData cone = Engine::ProceduralMeshes::MakeCone(0.5f, 1.0f, 8);
				auto& m = Piece(CityMaterial::Stone);
				const glm::vec3 o = feet - Set->Origin;
				const glm::mat3 r = Yaw(yaw);
				AddShape(m, sphere, o + r * glm::vec3(0.0f, 0.35f, 0.05f), r * Scale({ 0.5f, 0.75f, 0.6f }));
				AddShape(m, sphere, o + r * glm::vec3(0.0f, 0.85f, -0.08f), r * Scale({ 0.36f, 0.32f, 0.34f }));
				AddShape(m, cone, o + r * glm::vec3(-0.1f, 1.06f, -0.08f), r * Scale({ 0.1f, 0.18f, 0.1f }));
				AddShape(m, cone, o + r * glm::vec3(0.1f, 1.06f, -0.08f), r * Scale({ 0.1f, 0.18f, 0.1f }));
				AddShape(m, sphere, o + r * glm::vec3(0.0f, 0.12f, 0.38f), r * Scale({ 0.12f, 0.12f, 0.5f }));
			}

			std::size_t FindSign(const std::string& text, const glm::vec3& colour)
			{
				const auto found = std::find_if(Made.Signs.begin(), Made.Signs.end(), [&](const SignText& sign) { return sign.Text == text && sign.Colour == colour; });

				if (found != Made.Signs.end())
				{
					return std::size_t(found - Made.Signs.begin());
				}

				Made.Signs.push_back({ text, colour });
				return Made.Signs.size() - 1;
			}

			void Sign(const glm::vec3& centre, const glm::vec3& normal, float width, const std::string& text, const glm::vec3& colour)
			{
				++Signs;
				const std::size_t slot = FindSign(text, colour);
				const float left = float(slot % SignColumns) / float(SignColumns);
				const float row = float(slot / SignColumns); // Of all the rows there will be: Finish.
				const float next = left + 1.0f / float(SignColumns);
				const glm::vec3 up(0, 1, 0);
				const glm::vec3 right = glm::normalize(glm::cross(-normal, up));
				const float height = width * 96.0f / 512.0f;
				const glm::vec3 c = centre - Set->Origin + normal * 0.12f;
				Quad(Piece(CityMaterial::Signs),
					{ c - right * width * 0.5f + up * height * 0.5f, c + right * width * 0.5f + up * height * 0.5f, c + right * width * 0.5f - up * height * 0.5f,
						c - right * width * 0.5f - up * height * 0.5f },
					normal, { glm::vec2(left, row), glm::vec2(next, row), glm::vec2(next, row + 1.0f), glm::vec2(left, row + 1.0f) });
				// The board behind it.
				const Box board{ centre - glm::abs(right) * (width * 0.5f + 0.1f) - up * (height * 0.5f + 0.1f) - glm::abs(normal) * 0.06f + normal * 0.0f,
					centre + glm::abs(right) * (width * 0.5f + 0.1f) + up * (height * 0.5f + 0.1f) + glm::abs(normal) * 0.06f };
				AddBox(Piece(CityMaterial::Metal), board, Set->Origin, 2.0f);
				Light(centre + normal * 1.4f, colour, 140.0f, 11.0f);
			}

			void Lamp(const glm::vec3& base, const glm::vec3& outward)
			{
				auto& metal = Piece(CityMaterial::Metal);
				AddBox(metal, { base + glm::vec3(-0.08f, 0.0f, -0.08f), base + glm::vec3(0.08f, 5.6f, 0.08f) }, Set->Origin, 1.0f);
				const glm::vec3 arm = base + outward * 0.8f + glm::vec3(0.0f, 5.5f, 0.0f);
				AddBox(metal, { glm::min(base + glm::vec3(0, 5.45f, 0), arm) - glm::vec3(0.05f), glm::max(base + glm::vec3(0, 5.55f, 0), arm) + glm::vec3(0.05f) },
					Set->Origin, 1.0f);
				AddBox(Piece(CityMaterial::LampGlow), { arm - glm::vec3(0.22f, 0.25f, 0.22f), arm + glm::vec3(0.22f, 0.0f, 0.22f) },
					Set->Origin, 1.0f);
				Light(arm - glm::vec3(0.0f, 0.5f, 0.0f), Hex(0xffa860), 95.0f, 19.0f);
			}

			void Building(const Box& footprint, float height, FacadeStyle style, bool props, bool gargoyles);

			void Block(int i, int j);

			void Plaza();

			void Docks();

			void Backdrop();

			void Streets();

			void Finish();
		};

		CityMaterial FacadeMaterial(FacadeStyle style)
		{
			return style == FacadeStyle::Brick ? CityMaterial::Brick : (style == FacadeStyle::Concrete ? CityMaterial::Concrete : CityMaterial::Glass);
		}

		void Builder::Building(const Box& footprint, float height, FacadeStyle style, bool props, bool gargoyles)
		{
			const glm::vec3 origin(footprint.Centre().x, 0.0f, footprint.Centre().z);
			Box main{ footprint.Min, glm::vec3(footprint.Max.x, height, footprint.Max.z) };
			main.Min.y = 0.0f;
						MeshData facade;
			const glm::vec2 offset(float(Int(0, 7)) / 8.0f, float(Int(0, 7)) / 8.0f);
			AddBox(facade, main, Set->Origin, 1.0f, Sides, offset);
			Solid(main);
			AddBox(Piece(CityMaterial::Roof), main, Set->Origin, 12.0f, Top);

			// Cornice: a stone ledge round the roofline, and a parapet. The ledge's top sits a little
			// under the roof (a coplanar top flickered against the roof across the whole building),
			// and the parapet stands on the ledge.
			const float sink = 0.08f;
			const Box cornice{ glm::vec3(main.Min.x - 0.5f, height - 0.7f, main.Min.z - 0.5f), glm::vec3(main.Max.x + 0.5f, height - sink, main.Max.z + 0.5f) };
			SolidBox(CityMaterial::Stone, cornice, 3.0f);
			const float lip = 0.55f;
			const float base = height - sink;
			SolidBox(CityMaterial::Stone, { glm::vec3(main.Min.x - 0.5f, base, main.Min.z - 0.5f), glm::vec3(main.Max.x + 0.5f, height + lip, main.Min.z) }, 3.0f);
			SolidBox(CityMaterial::Stone, { glm::vec3(main.Min.x - 0.5f, base, main.Max.z), glm::vec3(main.Max.x + 0.5f, height + lip, main.Max.z + 0.5f) }, 3.0f);
			SolidBox(CityMaterial::Stone, { glm::vec3(main.Min.x - 0.5f, base, main.Min.z), glm::vec3(main.Min.x, height + lip, main.Max.z) }, 3.0f);
			SolidBox(CityMaterial::Stone, { glm::vec3(main.Max.x, base, main.Min.z), glm::vec3(main.Max.x + 0.5f, height + lip, main.Max.z) }, 3.0f);

			// Tall towers: a rooftop billboard on posts facing a street, and a coloured wash of
			// light up the facade from the pavement, the way a city at night shows its skyline.
			if (props && height > 22.0f && Signs < MostSigns && Uniform(0.0f, 1.0f) < 0.45f)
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
					auto& metal = Piece(CityMaterial::Metal);
					AddBox(metal, { post + glm::vec3(-0.08f, height, -0.08f), post + glm::vec3(0.08f, centre.y, 0.08f) }, Set->Origin, 1.0f);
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
				SolidBox(CityMaterial::Stone, { glm::vec3(main.Min.x - 0.55f, y - 0.4f, main.Min.z - 0.55f), glm::vec3(main.Max.x + 0.55f, y, main.Max.z + 0.55f) }, 3.0f);
			}

			// Store-front awnings on the street floors.
			if (Uniform(0.0f, 1.0f) < 0.5f)
			{
				SolidBox(CityMaterial::Metal, { glm::vec3(main.Min.x + 1.0f, 3.6f, main.Min.z - 1.4f), glm::vec3(main.Max.x - 1.0f, 3.8f, main.Min.z) }, 2.0f);
			}

			// A stepped tower above.
			float top = height;

			if (height > 30.0f && Uniform(0.0f, 1.0f) < 0.55f)
			{
				const glm::vec3 size = main.Max - main.Min;
				const float inset = std::min(size.x, size.z) * Uniform(0.18f, 0.28f);
				const float extra = Uniform(8.0f, 22.0f);
				const Box tower{ glm::vec3(main.Min.x + inset, height, main.Min.z + inset), glm::vec3(main.Max.x - inset, height + extra, main.Max.z - inset) };
				AddBox(facade, tower, Set->Origin, 1.0f, Sides, offset);
				Solid(tower);
				AddBox(Piece(CityMaterial::Roof), tower, Set->Origin, 12.0f, Top);
				SolidBox(CityMaterial::Stone, { tower.Min + glm::vec3(-0.4f, extra - 0.5f, -0.4f), glm::vec3(tower.Max.x + 0.4f, tower.Max.y + 0.3f, tower.Max.z + 0.4f) }, 3.0f);
				top = tower.Max.y;

				// A spire or an antenna mast on the tallest.
				if (Uniform(0.0f, 1.0f) < 0.5f)
				{
					const glm::vec3 c = tower.Centre();
					SolidBox(CityMaterial::Metal, { glm::vec3(c.x - 0.25f, top + 0.3f, c.z - 0.25f), glm::vec3(c.x + 0.25f, top + Uniform(6.0f, 14.0f), c.z + 0.25f) }, 2.0f);
				}
			}

			// UVs: the facade box used 1 m per unit; rescale to the texture's 24 x 28 m tile.
			for (auto& v : facade.Vertices)
			{
				v.TexCoord0[0] = v.TexCoord0[0] / 24.0f;
				v.TexCoord0[1] = v.TexCoord0[1] / 28.0f;
			}

			Engine::ProceduralMeshes::AppendMesh(Piece(FacadeMaterial(style)), facade, glm::vec3(0.0f));

			if (props)
			{
				const glm::vec3 size = main.Max - main.Min;

				for (int k = Int(1, 3); k > 0; --k)
				{
					const glm::vec3 at(Uniform(main.Min.x + 2.0f, main.Max.x - 3.5f), height, Uniform(main.Min.z + 2.0f, main.Max.z - 3.5f));
					SolidBox(CityMaterial::Metal, { at, at + glm::vec3(Uniform(1.4f, 2.6f), Uniform(1.0f, 1.8f), Uniform(1.4f, 2.4f)) }, 2.0f);
				}

				if (size.x > 14.0f && Uniform(0.0f, 1.0f) < 0.5f)
				{
					// A water tower on legs.
					const glm::vec3 c(Uniform(main.Min.x + 4.0f, main.Max.x - 4.0f), height, Uniform(main.Min.z + 4.0f, main.Max.z - 4.0f));
					static const MeshData drum = Engine::ProceduralMeshes::MakeCylinder(0.5f, 1.0f, 16);
					static const MeshData roof = Engine::ProceduralMeshes::MakeCone(0.5f, 1.0f, 16);
					auto& wood = Piece(CityMaterial::Wood);
					AddShape(wood, drum, c + glm::vec3(0, 6.0f, 0) - Set->Origin, Scale({ 4.0f, 4.0f, 4.0f }));
					AddShape(wood, roof, c + glm::vec3(0, 8.8f, 0) - Set->Origin, Scale({ 4.3f, 1.6f, 4.3f }));
					Solid({ c + glm::vec3(-2.0f, 4.0f, -2.0f), c + glm::vec3(2.0f, 9.6f, 2.0f) });

					for (int leg = 0; leg < 4; ++leg)
					{
						const glm::vec3 l = c + glm::vec3(leg % 2 == 0 ? -1.4f : 1.4f, 0.0f, leg < 2 ? -1.4f : 1.4f);
						AddBox(Piece(CityMaterial::Metal), { l - glm::vec3(0.1f, 0.0f, 0.1f), l + glm::vec3(0.1f, 4.0f, 0.1f) },
							Set->Origin, 1.0f);
					}
				}

				if (Uniform(0.0f, 1.0f) < 0.6f)
				{
					// A stair hut, and steam from a vent.
					const glm::vec3 at(Uniform(main.Min.x + 2.0f, main.Max.x - 5.0f), height, Uniform(main.Min.z + 2.0f, main.Max.z - 5.0f));
					SolidBox(CityMaterial::Stone, { at, at + glm::vec3(3.0f, 2.8f, 3.4f) }, 3.0f);
					Set->Steam.push_back(at + glm::vec3(4.0f, 0.2f, 1.0f));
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
					Gargoyle(at + inward * 0.25f, yaw);
					Set->Perches.push_back({ at + inward * 1.1f, yaw });
				}
			}

		}

		void Builder::Block(int i, int j)
		{
			const float cx = float(i) * BlockSpacing + BlockSpacing * 0.5f;
			const float cz = float(j) * BlockSpacing + BlockSpacing * 0.5f;
			const glm::vec3 origin(cx, 0.0f, cz);
			Begin("Block " + std::to_string(i) + " " + std::to_string(j), origin);
			const float half = BlockSize * 0.5f;
			// The pavement.
			SolidBox(CityMaterial::Sidewalk, { glm::vec3(cx - half, 0.0f, cz - half), glm::vec3(cx + half, 0.18f, cz + half) }, 12.0f, Top | Sides);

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
				const float height = std::round((Uniform(12.0f, 26.0f) + Uniform(0.0f, 44.0f) * tall * tall));
				const float pick = Uniform(0.0f, 1.0f);
				const FacadeStyle style = pick < 0.45f ? FacadeStyle::Brick : (pick < 0.8f ? FacadeStyle::Concrete : FacadeStyle::Glass);
				Building(lot, std::floor(height / 3.5f) * 3.5f + 0.18f, style, true, style != FacadeStyle::Glass);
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
			Begin("Square", glm::vec3(0.0f));
			SolidBox(CityMaterial::Sidewalk, { glm::vec3(-34.0f, 0.0f, -34.0f), glm::vec3(34.0f, 0.18f, 34.0f) }, 12.0f, Top | Sides);
			SolidBox(CityMaterial::Stone, { c + glm::vec3(-6.0f, 0.18f, -6.0f), c + glm::vec3(6.0f, 1.2f, 6.0f) }, 3.0f);
			SolidBox(CityMaterial::Stone, { c + glm::vec3(-4.5f, 1.2f, -4.5f), c + glm::vec3(4.5f, 36.0f, 4.5f) }, 3.0f);
			SolidBox(CityMaterial::Stone, { c + glm::vec3(-5.2f, 36.0f, -5.2f), c + glm::vec3(5.2f, 37.0f, 5.2f) }, 3.0f);
			SolidBox(CityMaterial::Stone, { c + glm::vec3(-4.0f, 37.0f, -4.0f), c + glm::vec3(4.0f, 45.0f, 4.0f) }, 3.0f);
			SolidBox(CityMaterial::Stone, { c + glm::vec3(-4.6f, 45.0f, -4.6f), c + glm::vec3(4.6f, 45.8f, 4.6f) }, 3.0f);
			static const MeshData spire = Engine::ProceduralMeshes::MakeCone(0.5f, 1.0f, 4);
			auto& roof = Piece(CityMaterial::Roof);
			AddShape(roof, spire, c + glm::vec3(0.0f, 52.0f, 0.0f) - Set->Origin, Yaw(Pi * 0.25f) * Scale({ 11.0f, 12.5f, 11.0f }));
			Solid({ c + glm::vec3(-3.0f, 45.8f, -3.0f), c + glm::vec3(3.0f, 50.0f, 3.0f) });

			// Glowing clock faces.
			static const MeshData disc = Engine::ProceduralMeshes::MakeCylinder(0.5f, 1.0f, 32);
			auto& faces = Piece(CityMaterial::ClockFace);
			const glm::vec3 clock = c + glm::vec3(0.0f, 41.0f, 0.0f) - Set->Origin;
			const glm::mat3 toZ = glm::mat3(glm::rotate(glm::mat4(1.0f), Pi * 0.5f, glm::vec3(1, 0, 0)));
			const glm::mat3 toX = glm::mat3(glm::rotate(glm::mat4(1.0f), Pi * 0.5f, glm::vec3(0, 0, 1)));
			AddShape(faces, disc, clock + glm::vec3(0.0f, 0.0f, 4.05f), toZ * Scale({ 6.0f, 0.1f, 6.0f }));
			AddShape(faces, disc, clock + glm::vec3(0.0f, 0.0f, -4.05f), toZ * Scale({ 6.0f, 0.1f, 6.0f }));
			AddShape(faces, disc, clock + glm::vec3(4.05f, 0.0f, 0.0f), toX * Scale({ 0.1f, 6.0f, 6.0f }));
			AddShape(faces, disc, clock + glm::vec3(-4.05f, 0.0f, 0.0f), toX * Scale({ 0.1f, 6.0f, 6.0f }));
			Light(c + glm::vec3(0.0f, 41.0f, 7.0f), Hex(0xfff0c0), 220.0f, 13.0f); // Soft on the clock face, not on the hero perched above.
			Light(c + glm::vec3(0.0f, 41.0f, -7.0f), Hex(0xfff0c0), 220.0f, 13.0f);
			Set->Perches.push_back({ c + glm::vec3(4.4f, 45.8f, 4.4f), -Pi * 0.75f }); // Facing out over the square (+x, +z).

			// Cafe tables, a fountain basin, lamps.
			const glm::vec3 arena = glm::vec3(0.0f, 0.18f, 10.0f);

			for (int t = 0; t < 4; ++t)
			{
				const glm::vec3 at(-12.0f + 8.0f * float(t), 0.18f, 22.0f + (t % 2 == 0 ? 0.0f : 2.5f));
				SolidBox(CityMaterial::Metal, { at + glm::vec3(-0.6f, 0.0f, -0.6f), at + glm::vec3(0.6f, 0.78f, 0.6f) }, 1.0f);
			}

			const glm::vec3 fountain(0.0f, 0.18f, 6.0f);
			SolidBox(CityMaterial::Stone, { fountain + glm::vec3(-3.0f, 0.0f, -3.0f), fountain + glm::vec3(3.0f, 0.7f, -2.4f) }, 2.0f);
			SolidBox(CityMaterial::Stone, { fountain + glm::vec3(-3.0f, 0.0f, 2.4f), fountain + glm::vec3(3.0f, 0.7f, 3.0f) }, 2.0f);
			SolidBox(CityMaterial::Stone, { fountain + glm::vec3(-3.0f, 0.0f, -2.4f), fountain + glm::vec3(-2.4f, 0.7f, 2.4f) }, 2.0f);
			SolidBox(CityMaterial::Stone, { fountain + glm::vec3(2.4f, 0.0f, -2.4f), fountain + glm::vec3(3.0f, 0.7f, 2.4f) }, 2.0f);
			SolidBox(CityMaterial::Stone, { fountain + glm::vec3(-0.5f, 0.0f, -0.5f), fountain + glm::vec3(0.5f, 2.2f, 0.5f) }, 2.0f);
			Set->Fires.push_back(arena + glm::vec3(9.0f, 0.0f, -2.0f));
			Set->Fires.push_back(arena + glm::vec3(-10.0f, 0.0f, 3.0f));

			for (int k = 0; k < 8; ++k)
			{
				const float a = float(k) / 8.0f * 2.0f * Pi;
				Lamp(glm::vec3(std::cos(a) * 29.0f, 0.18f, std::sin(a) * 29.0f), glm::vec3(-std::cos(a), 0.0f, -std::sin(a)));
			}
		}

		void Builder::Docks()
		{
			const glm::vec3 arena = glm::vec3(0.0f, 0.0f, 150.0f);
			Begin("Docks", arena);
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
							SolidBox(colours[Int(0, 2)], { at - glm::vec3(1.22f, 0.0f, 6.05f), at + glm::vec3(1.22f, 2.6f, 6.05f) }, 2.6f);
						}
					}
				}
			}

			// A gantry crane straddling the yard: braced legs, a truss, a container on the hook.
			for (const float z : { 163.0f, 170.0f })
			{
				for (const float x : { -20.4f, 20.4f })
				{
					SolidBox(CityMaterial::ContainerRed, { glm::vec3(x - 0.45f, 0.0f, z - 0.45f), glm::vec3(x + 0.45f, 19.0f, z + 0.45f) }, 2.0f);
				}

				SolidBox(CityMaterial::ContainerRed, { glm::vec3(-27.0f, 19.0f, z - 0.4f), glm::vec3(27.0f, 19.5f, z + 0.4f) }, 2.0f);
				SolidBox(CityMaterial::ContainerRed, { glm::vec3(-27.0f, 21.4f, z - 0.3f), glm::vec3(27.0f, 21.8f, z + 0.3f) }, 2.0f);

				for (int k = 0; k <= 18; ++k)
				{
					const float x = -27.0f + 3.0f * float(k);
					SolidBox(CityMaterial::ContainerRed, { glm::vec3(x - 0.12f, 19.5f, z - 0.12f), glm::vec3(x + 0.12f, 21.4f, z + 0.12f) }, 2.0f);
				}
			}

			for (const float x : { -20.4f, 20.4f })
			{
				for (int k = 1; k < 6; ++k)
				{
					SolidBox(CityMaterial::ContainerRed, { glm::vec3(x - 0.16f, 3.3f * float(k), 163.0f), glm::vec3(x + 0.16f, 3.3f * float(k) + 0.3f, 170.0f) }, 2.0f);
				}

				Light(glm::vec3(x, 18.0f, 166.5f), Hex(0xcfe4ff), 420.0f, 34.0f);
				Set->Perches.push_back({ glm::vec3(x, 22.0f, 163.0f), 0.0f });
			}

			SolidBox(CityMaterial::Metal, { glm::vec3(5.0f, 18.2f, 162.4f), glm::vec3(8.6f, 19.2f, 170.6f) }, 2.0f);
			SolidBox(CityMaterial::ContainerBlue, { glm::vec3(5.6f, 9.0f, 160.5f), glm::vec3(8.05f, 11.6f, 172.6f) }, 2.6f);

			for (const glm::vec2 at : { glm::vec2(5.9f, 161.5f), glm::vec2(7.75f, 161.5f), glm::vec2(5.9f, 171.6f), glm::vec2(7.75f, 171.6f) })
			{
				const float z = at.y < 165.0f ? 163.0f : 170.0f;
				SolidBox(CityMaterial::Metal, { glm::vec3(at.x - 0.03f, 11.6f, std::min(at.y, z) - 0.03f), glm::vec3(at.x + 0.03f, 18.4f, std::min(at.y, z) + 0.03f) }, 1.0f);
			}

			// Pallets and sheeted cargo between the rows.
			for (int k = 0; k < 14; ++k)
			{
				const glm::vec3 at((k % 2 == 0 ? -1.0f : 1.0f) * Uniform(17.6f, 20.0f), 0.0f, Uniform(122.0f, 182.0f));

				for (int s = 0; s < Int(2, 6); ++s)
				{
					const float slip = Uniform(-0.06f, 0.06f);
					SolidBox(CityMaterial::Wood, { at + glm::vec3(-0.6f + slip, 0.16f * float(s), -0.5f), at + glm::vec3(0.6f + slip, 0.16f * float(s) + 0.13f, 0.5f) }, 1.2f);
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
					SolidBox(colours[Int(0, 2)], { at - glm::vec3(size.x * 0.5f, 0.0f, size.z * 0.5f), at + glm::vec3(size.x * 0.5f, size.y, size.z * 0.5f) }, 2.6f);
				}
			}

			// Crates inside the ring.
			for (int k = 0; k < 6; ++k)
			{
				const float a = float(k) / 6.0f * 2.0f * Pi + 0.4f;
				const glm::vec3 at = arena + glm::vec3(std::cos(a) * 13.0f, 0.0f, std::sin(a) * 13.0f);
				SolidBox(CityMaterial::Wood, { at - glm::vec3(0.6f, 0.0f, 0.6f), at + glm::vec3(0.6f, 1.2f, 0.6f) }, 1.2f);
			}

			// The pier out over the water, its posts, a crane.
			SolidBox(CityMaterial::Wood, { glm::vec3(-14.0f, -0.6f, 189.0f), glm::vec3(14.0f, 0.0f, 230.0f) }, 3.0f);

			for (int k = 0; k < 10; ++k)
			{
				const glm::vec3 at(k % 2 == 0 ? -13.5f : 13.5f, 0.0f, 192.0f + 4.0f * float(k));
				SolidBox(CityMaterial::Wood, { at + glm::vec3(-0.3f, -6.0f, -0.3f), at + glm::vec3(0.3f, 1.1f, 0.3f) }, 1.0f);
			}

			const glm::vec3 crane(30.0f, 0.0f, 176.0f);
			SolidBox(CityMaterial::ContainerRed, { crane + glm::vec3(-1.0f, 0.0f, -1.0f), crane + glm::vec3(1.0f, 34.0f, 1.0f) }, 2.0f);
			SolidBox(CityMaterial::ContainerRed, { crane + glm::vec3(-26.0f, 34.0f, -0.9f), crane + glm::vec3(8.0f, 36.0f, 0.9f) }, 2.0f);
			SolidBox(CityMaterial::Metal, { crane + glm::vec3(4.0f, 30.0f, -1.6f), crane + glm::vec3(8.0f, 34.0f, 1.6f) }, 2.0f);
			Light(crane + glm::vec3(-25.0f, 35.0f, 0.0f), Hex(0xff3020), 300.0f, 10.0f);
			Set->Perches.push_back({ crane + glm::vec3(-25.0f, 36.0f, 0.0f), Pi * 0.5f });
			Set->Fires.push_back(arena + glm::vec3(-6.0f, 0.0f, -6.0f));
			Set->Fires.push_back(arena + glm::vec3(8.0f, 0.0f, 4.0f));

			for (int k = 0; k < 6; ++k)
			{
				Lamp(glm::vec3(-40.0f + 16.0f * float(k), 0.0f, 186.0f), glm::vec3(0, 0, 1));
			}
		}

		void Builder::Streets()
		{
			// The road surface over the whole island, the sea wall round it.
			const float h = IslandHalf;
			Begin("Streets", glm::vec3(0.0f));

			for (int gx = 0; gx < 4; ++gx)
			{
				for (int gz = 0; gz < 4; ++gz)
				{
					const float x0 = -h + float(gx) * h * 0.5f;
					const float z0 = -h + float(gz) * h * 0.5f;
					AddBox(Piece(CityMaterial::Asphalt),
						{ glm::vec3(x0, -1.0f, z0), glm::vec3(x0 + h * 0.5f, 0.0f, z0 + h * 0.5f) }, Set->Origin, 24.0f, Top);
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
					SolidBox(CityMaterial::Seawall, { wall.Min, glm::vec3(-14.0f, wall.Max.y, wall.Max.z) }, 3.0f);
					SolidBox(CityMaterial::Seawall, { glm::vec3(14.0f, wall.Min.y, wall.Min.z), wall.Max }, 3.0f);
					continue;
				}

				SolidBox(CityMaterial::Seawall, wall, 3.0f);
			}

			// Steam from manholes.
			for (int k = 0; k < 14; ++k)
			{
				const int line = Int(-4, 4);
				const float along = Uniform(-170.0f, 170.0f);
				const glm::vec3 p = Int(0, 1) == 0 ? glm::vec3(float(line) * BlockSpacing, 0.0f, along) : glm::vec3(along, 0.0f, float(line) * BlockSpacing);
				Set->Steam.push_back(p);
			}
		}

		void Builder::Backdrop()
		{
			Begin("Mainland", glm::vec3(0.0f));
			// The mainland across the water: a ring of skyline cards, mountains behind them.
			const auto ring = [&](float radius, float height, float base, int count, CityMaterial material)
			{
				auto& piece = Piece(material);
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
					Quad(piece, { p0 + top, p1 + top, p1, p0 }, normal,
						{ glm::vec2(u0, Top), glm::vec2(u0 + 0.25f, Top), glm::vec2(u0 + 0.25f, 1.0f), glm::vec2(u0, 1.0f) });
				}
			};
			ring(1500.0f, 190.0f, -8.0f, 24, CityMaterial::Skyline);
			ring(2900.0f, 430.0f, -20.0f, 20, /* A multiple of 4: the texture meets itself. */ CityMaterial::Mountains);
		}

		void Builder::Finish()
		{
			const float rows = float((Made.Signs.size() + SignColumns - 1) / SignColumns);

			for (CitySet& set : Made.Sets)
			{
				for (auto& [material, mesh] : set.Meshes)
				{
					if (material == CityMaterial::Signs)
					{
						for (auto& vertex : mesh.Vertices)
						{
							vertex.TexCoord0[1] /= rows;
						}
					}

					Engine::ProceduralMeshes::GenerateTangents(mesh);
				}
			}
		}

		City Build()
		{
			Builder b;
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
						b.Begin("Rooftop", { cx, 0.0f, cz });
						b.SolidBox(CityMaterial::Sidewalk, { glm::vec3(cx - 14.0f, 0.0f, cz - 14.0f), glm::vec3(cx + 14.0f, 0.18f, cz + 14.0f) }, 12.0f, Top | Sides);
						b.Building({ glm::vec3(cx - 12.4f, 0.18f, cz - 12.4f), glm::vec3(cx + 12.4f, 0.18f, cz + 12.4f) }, 31.68f, FacadeStyle::Concrete, false, true);
						const glm::vec3 arena = glm::vec3(cx, 31.68f, cz);
						// The H.
						auto& pad = b.Piece(CityMaterial::LampGlow);
						AddBox(pad, { arena + glm::vec3(-2.0f, 0.0f, -2.6f), arena + glm::vec3(-1.2f, 0.07f, 2.6f) }, b.Set->Origin, 1.0f, Top);
						AddBox(pad, { arena + glm::vec3(1.2f, 0.0f, -2.6f), arena + glm::vec3(2.0f, 0.07f, 2.6f) }, b.Set->Origin, 1.0f, Top);
						AddBox(pad, { arena + glm::vec3(-1.2f, 0.0f, -0.4f), arena + glm::vec3(1.2f, 0.07f, 0.4f) }, b.Set->Origin, 1.0f, Top);
						b.Light(arena + glm::vec3(8.0f, 2.0f, 8.0f), Hex(0xff4030), 200.0f, 12.0f);
						b.Light(arena + glm::vec3(-8.0f, 2.0f, -8.0f), Hex(0x80b0ff), 260.0f, 14.0f);
						continue;
					}

					b.Block(i, j);
				}
			}

			// Neon Row: signs over the crossing at (80, -80); the night market at (-80, 60).
			{
				b.Begin("Neon Crossing", { 80.0f, 0.0f, -80.0f });
				const glm::vec3 alley = glm::vec3(80.0f, 0.0f, -80.0f);
				b.Set->Fires.push_back(alley + glm::vec3(5.5f, 0.0f, -5.5f));
				b.Set->Fires.push_back(alley + glm::vec3(-5.5f, 0.0f, 5.5f));

				const glm::vec3 market = glm::vec3(-80.0f, 0.0f, 40.0f);
				b.Begin("Night Market", market);

				// Stalls along the street and strings of red lanterns.
				for (int k = 0; k < 6; ++k)
				{
					const float z = market.z - 15.0f + 6.0f * float(k);
					const float x = market.x + (k % 2 == 0 ? -4.6f : 4.6f);
					b.SolidBox(CityMaterial::Wood, { glm::vec3(x - 1.0f, 0.0f, z - 1.4f), glm::vec3(x + 1.0f, 1.0f, z + 1.4f) }, 1.5f);
					b.SolidBox(CityMaterial::ContainerRed, { glm::vec3(x - 1.2f, 2.3f, z - 1.6f), glm::vec3(x + 1.2f, 2.45f, z + 1.6f) }, 1.5f);

					for (const float px : { x - 1.0f, x + 1.0f })
					{
						AddBox(b.Piece(CityMaterial::Metal), { glm::vec3(px - 0.05f, 0.0f, z - 0.05f), glm::vec3(px + 0.05f, 2.3f, z + 0.05f) },
							market, 1.0f);
					}
				}

				static const MeshData lantern = Engine::ProceduralMeshes::MakeSphere(0.5f, 12, 8);
				auto& lanterns = b.Piece(CityMaterial::Lantern);

				for (int k = 0; k < 14; ++k)
				{
					const glm::vec3 at = market + glm::vec3(-5.0f + 10.0f * float(k % 2), 5.2f + 0.3f * std::sin(float(k)), -18.0f + 2.8f * float(k));
					AddShape(lanterns, lantern, at - market, Scale({ 0.55f, 0.7f, 0.55f }));

					if (k % 3 == 0)
					{
						b.Light(at - glm::vec3(0.0f, 0.6f, 0.0f), Hex(0xff5030), 160.0f, 9.0f);
					}
				}

			}

			// Signs: on the faces of buildings round the neon crossing and along the avenues.
			{
				b.Begin("Neon Signs", { 80.0f, 0.0f, -80.0f });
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

			return std::move(b.Made);
		}

		const char* GetMaterialName(CityMaterial material)
		{
			switch (material)
			{
			case CityMaterial::Brick: return "Brick";
			case CityMaterial::Concrete: return "Concrete";
			case CityMaterial::Glass: return "Glass";
			case CityMaterial::Roof: return "Roof";
			case CityMaterial::Stone: return "Stone";
			case CityMaterial::Asphalt: return "Asphalt";
			case CityMaterial::Sidewalk: return "Sidewalk";
			case CityMaterial::Metal: return "Metal";
			case CityMaterial::Wood: return "Wood";
			case CityMaterial::ContainerRed: return "ContainerRed";
			case CityMaterial::ContainerBlue: return "ContainerBlue";
			case CityMaterial::ContainerGreen: return "ContainerGreen";
			case CityMaterial::LampGlow: return "LampGlow";
			case CityMaterial::ClockFace: return "ClockFace";
			case CityMaterial::Skyline: return "Skyline";
			case CityMaterial::Mountains: return "Mountains";
			case CityMaterial::Seawall: return "Seawall";
			case CityMaterial::Lantern: return "Lantern";
			default: return "Signs";
			}
		}

	} // namespace

	const City& GetCity()
	{
		static const City city = Build();
		return city;
	}

	std::string GetModelPath(const std::string& set)
	{
		std::string name = set;
		std::replace(name.begin(), name.end(), ' ', '_');
		return "Models/City/" + name + ".glb";
	}

	void AddCityModels(Swim::AssetBaker::Baker& baker)
	{
		for (const CitySet& set : GetCity().Sets)
		{
			if (set.Meshes.empty())
			{
				continue; // Only lights and fires.
			}

			baker.AddModel(GetModelPath(set.Name),
				[&set](Swim::AssetBaker::ModelBuilder& model)
				{
					std::uint32_t mesh = Swim::AssetBaker::None;

					for (const auto& [kind, shape] : set.Meshes)
					{
						const std::uint32_t material = model.AddMaterial("Materials/City/" + std::string(GetMaterialName(kind)) + ".swimmat");

						if (mesh == Swim::AssetBaker::None)
						{
							mesh = model.AddMesh(set.Name, shape, material);
						}
						else
						{
							model.AddPart(mesh, shape, material);
						}
					}

					model.AddNode(set.Name, mesh);
				});
		}
	}

} // namespace ManCat::Bake

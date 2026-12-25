#include "Tools/Bake/Bake.h"

#include "Engine/Runtime/Spawning.h"

#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <utility>

// What is thrown and carried in Port Feline: his gadgets and their icons, the stars round a dazed
// head, the chairs. And the plain materials of the loading reel and of the marks in the game.
namespace ManCat::Bake
{

	namespace
	{

		using Engine::ProceduralMeshes::AppendMesh;
		using Engine::ProceduralMeshes::MeshData;

		constexpr float Pi = 3.14159265f;

		// Turns a +Y axis primitive (cylinder, cone, torus) to point down -Z (the model's front).
		const glm::mat3 AlongZ = glm::mat3(glm::rotate(glm::mat4(1.0f), -Pi * 0.5f, glm::vec3(1.0f, 0.0f, 0.0f)));

		glm::mat3 Turn(float degrees, const glm::vec3& axis)
		{
			return glm::mat3(glm::rotate(glm::mat4(1.0f), glm::radians(degrees), axis));
		}

		// A flat outline (star-shaped about the origin, either winding) given depth: front and
		// back fans and the walls round the edge. The outline lies in X (right) and Y (forward,
		// mapped to -Z); the depth is along Y.
		MeshData MakePrism(const std::vector<glm::vec2>& outline, float depth)
		{
			MeshData mesh;
			const auto face = [&](glm::vec3 a, glm::vec3 b, glm::vec3 c, const glm::vec3& n)
			{
				if (glm::dot(glm::cross(b - a, c - a), n) < 0.0f)
				{
					std::swap(b, c);
				}

				const auto ia = mesh.AddVertex({ a.x, a.y, a.z }, { n.x, n.y, n.z }, { 0.5f, 0.5f });
				const auto ib = mesh.AddVertex({ b.x, b.y, b.z }, { n.x, n.y, n.z }, { 0.5f, 0.5f });
				const auto ic = mesh.AddVertex({ c.x, c.y, c.z }, { n.x, n.y, n.z }, { 0.5f, 0.5f });
				mesh.AddTriangle(ia, ib, ic);
			};
			const auto at = [](const glm::vec2& p, float y) { return glm::vec3(p.x, y, -p.y); };
			const float h = depth * 0.5f;
			const std::size_t n = outline.size();

			for (std::size_t i = 0; i < n; ++i)
			{
				const glm::vec2 a = outline[i];
				const glm::vec2 b = outline[(i + 1) % n];
				// The faces bulge a touch at the middle, so the light runs across them.
				face(at(a, h), at(b, h), glm::vec3(0.0f, h * 1.6f, 0.0f), glm::vec3(0.0f, 1.0f, 0.0f));
				face(at(a, -h), at(b, -h), glm::vec3(0.0f, -h * 1.6f, 0.0f), glm::vec3(0.0f, -1.0f, 0.0f));
				const glm::vec2 edge = b - a;
				glm::vec3 out = glm::normalize(glm::vec3(edge.y, 0.0f, edge.x));

				if (glm::dot(out, at(a + b, 0.0f)) < 0.0f)
				{
					out = -out;
				}

				face(at(a, h), at(b, h), at(b, -h), out);
				face(at(a, h), at(b, -h), at(a, -h), out);
			}

			return mesh;
		}

		// The caterang: swept wings round a cat's head, two ears standing up off the leading
		// edge. Unit span; flies flat, spinning about its middle.
		MeshData MakeCaterang()
		{
			const std::vector<glm::vec2> outline = { { 1.0f, -0.35f }, { 0.5f, -0.3f }, { 0.25f, -0.22f }, { 0.0f, -0.15f }, { -0.25f, -0.22f },
				{ -0.5f, -0.3f }, { -1.0f, -0.35f }, { -0.6f, 0.12f }, { -0.3f, 0.2f }, { -0.24f, 0.5f }, { -0.1f, 0.26f }, { 0.1f, 0.26f },
				{ 0.24f, 0.5f }, { 0.3f, 0.2f }, { 0.6f, 0.12f } };
			return MakePrism(outline, 0.1f);
		}

		// The claw: a launcher barrel with three hooked prongs splayed off its nose.
		MeshData MakeClaw()
		{
			using namespace Engine::ProceduralMeshes;
			MeshData mesh;
			AppendMesh(mesh, MakeCylinder(0.045f, 0.2f, 14), { 0.0f, 0.0f, 0.0f }, AlongZ);
			AppendMesh(mesh, MakeTorus(0.05f, 0.012f, 16, 6), { 0.0f, 0.0f, 0.08f }, AlongZ);
			AppendMesh(mesh, MakeCone(0.04f, 0.05f, 12), { 0.0f, 0.0f, -0.125f }, AlongZ);

			for (int k = 0; k < 3; ++k)
			{
				const glm::mat3 around = Turn(float(k) * 120.0f, glm::vec3(0.0f, 0.0f, 1.0f));
				// Each prong: out and forward, then hooking back in at the tip.
				AppendMesh(mesh, MakeBox({ 0.011f, 0.011f, 0.06f }), around * glm::vec3(0.0f, 0.055f, -0.16f), around * Turn(-28.0f, glm::vec3(1, 0, 0)));
				AppendMesh(mesh, MakeBox({ 0.01f, 0.01f, 0.03f }), around * glm::vec3(0.0f, 0.07f, -0.225f), around * Turn(40.0f, glm::vec3(1, 0, 0)));
			}

			return mesh;
		}

		// The gel: a spray canister (nozzle forward) and the blob it lays down.
		MeshData MakeGelCanister()
		{
			using namespace Engine::ProceduralMeshes;
			MeshData mesh;
			AppendMesh(mesh, MakeCylinder(0.04f, 0.17f, 16), { 0.0f, 0.0f, 0.0f }, AlongZ);
			AppendMesh(mesh, MakeTorus(0.041f, 0.008f, 16, 6), { 0.0f, 0.0f, 0.03f }, AlongZ);
			AppendMesh(mesh, MakeTorus(0.041f, 0.008f, 16, 6), { 0.0f, 0.0f, -0.05f }, AlongZ);
			AppendMesh(mesh, MakeCone(0.035f, 0.035f, 14), { 0.0f, 0.0f, -0.1f }, AlongZ);
			AppendMesh(mesh, MakeCylinder(0.009f, 0.04f, 8), { 0.0f, 0.0f, -0.13f }, AlongZ);
			AppendMesh(mesh, MakeBox({ 0.012f, 0.03f, 0.02f }), { 0.0f, 0.045f, -0.06f });
			return mesh;
		}

		// The zapper: a stubby pistol, a coil-wrapped barrel and a glowing tip.
		MeshData MakeZapper()
		{
			using namespace Engine::ProceduralMeshes;
			MeshData mesh;
			AppendMesh(mesh, MakeBox({ 0.03f, 0.035f, 0.075f }), { 0.0f, 0.0f, 0.0f });
			AppendMesh(mesh, MakeBox({ 0.022f, 0.055f, 0.028f }), { 0.0f, -0.07f, 0.045f }, Turn(-14.0f, glm::vec3(1, 0, 0)));
			AppendMesh(mesh, MakeCylinder(0.016f, 0.11f, 10), { 0.0f, 0.008f, -0.12f }, AlongZ);

			for (int c = 0; c < 3; ++c)
			{
				AppendMesh(mesh, MakeTorus(0.024f, 0.0065f, 14, 6), { 0.0f, 0.008f, -0.09f - float(c) * 0.03f }, AlongZ);
			}

			AppendMesh(mesh, MakeSphere(0.022f, 10, 6), { 0.0f, 0.008f, -0.185f });
			AppendMesh(mesh, MakeBox({ 0.005f, 0.012f, 0.03f }), { 0.0f, 0.045f, -0.02f });
			return mesh;
		}

		// The ice grenade: a ball banded round the middle, crystals breaking out of it.
		MeshData MakeIceGrenade()
		{
			using namespace Engine::ProceduralMeshes;
			MeshData mesh;
			AppendMesh(mesh, MakeSphere(0.06f, 14, 8), { 0.0f, 0.0f, 0.0f });
			AppendMesh(mesh, MakeTorus(0.062f, 0.01f, 18, 6), { 0.0f, 0.0f, 0.0f });
			AppendMesh(mesh, MakeCylinder(0.014f, 0.025f, 8), { 0.0f, 0.07f, 0.0f });

			const glm::vec3 spikes[] = { { 1.0f, 0.5f, 0.2f }, { -0.8f, 0.4f, -0.5f }, { 0.1f, -0.6f, 0.9f }, { -0.3f, -0.4f, -1.0f }, { 0.7f, -0.8f, -0.3f } };

			for (const glm::vec3& s : spikes)
			{
				const glm::vec3 dir = glm::normalize(s);
				const glm::quat turn(glm::vec3(0.0f, 1.0f, 0.0f), dir);
				AppendMesh(mesh, MakeCone(0.018f, 0.06f, 5), dir * 0.07f, glm::mat3_cast(turn));
			}

			return mesh;
		}

		// --- Icons: drawn as distance fields, white on clear with a dark rim. ---

		float Segment(glm::vec2 p, glm::vec2 a, glm::vec2 b)
		{
			const glm::vec2 pa = p - a;
			const glm::vec2 ba = b - a;
			const float h = std::clamp(glm::dot(pa, ba) / glm::dot(ba, ba), 0.0f, 1.0f);
			return glm::length(pa - ba * h);
		}

		// Signed distance to a closed polygon (negative inside).
		float Polygon(glm::vec2 p, const std::vector<glm::vec2>& v)
		{
			float d = glm::dot(p - v[0], p - v[0]);
			float s = 1.0f;

			for (std::size_t i = 0, j = v.size() - 1; i < v.size(); j = i, ++i)
			{
				const glm::vec2 e = v[j] - v[i];
				const glm::vec2 w = p - v[i];
				const glm::vec2 b = w - e * std::clamp(glm::dot(w, e) / glm::dot(e, e), 0.0f, 1.0f);
				d = std::min(d, glm::dot(b, b));
				const bool c0 = p.y >= v[i].y;
				const bool c1 = p.y < v[j].y;
				const bool c2 = e.x * w.y > e.y * w.x;

				if ((c0 && c1 && c2) || (!c0 && !c1 && !c2))
				{
					s = -s;
				}
			}

			return s * std::sqrt(d);
		}

		float Box(glm::vec2 p, glm::vec2 centre, glm::vec2 half, float round)
		{
			const glm::vec2 q = glm::abs(p - centre) - half + glm::vec2(round);
			return glm::length(glm::max(q, glm::vec2(0.0f))) + std::min(std::max(q.x, q.y), 0.0f) - round;
		}

		// The shape of each gadget's icon, in [-1, 1] (y up).
		float IconShape(int gadget, glm::vec2 p)
		{
			switch (gadget)
			{
			case 1: // Caterang: the same silhouette as the model, eyes cut out.
			{
				static const std::vector<glm::vec2> outline = { { 1.0f, -0.35f }, { 0.5f, -0.3f }, { 0.25f, -0.22f }, { 0.0f, -0.15f },
					{ -0.25f, -0.22f }, { -0.5f, -0.3f }, { -1.0f, -0.35f }, { -0.6f, 0.12f }, { -0.3f, 0.2f }, { -0.24f, 0.5f }, { -0.1f, 0.26f },
					{ 0.1f, 0.26f }, { 0.24f, 0.5f }, { 0.3f, 0.2f }, { 0.6f, 0.12f } };
				const glm::vec2 q = p * 1.1f + glm::vec2(0.0f, 0.05f);
				float d = Polygon(q, outline) / 1.1f;
				const float eyes = std::min(glm::length(q - glm::vec2(-0.1f, 0.06f)), glm::length(q - glm::vec2(0.1f, 0.06f))) - 0.045f;
				return std::max(d, -eyes / 1.1f);
			}
			case 2: // Claw: the barrel and three hooked prongs.
			{
				float d = Segment(p, { 0.0f, -0.85f }, { 0.0f, -0.15f }) - 0.1f;
				d = std::min(d, glm::length(p - glm::vec2(0.0f, -0.05f)) - 0.2f);
				d = std::min(d, std::min(Segment(p, { 0.0f, 0.05f }, { 0.0f, 0.62f }), Segment(p, { 0.0f, 0.62f }, { -0.16f, 0.48f })) - 0.07f);

				for (const float side : { -1.0f, 1.0f })
				{
					d = std::min(d, std::min(Segment(p, { 0.1f * side, 0.0f }, { 0.55f * side, 0.4f }), Segment(p, { 0.55f * side, 0.4f }, { 0.4f * side, 0.66f })) - 0.07f);
				}

				return d;
			}
			case 3: // Gel: the canister, a nozzle, and spray in the air.
			{
				float d = Box(p, { -0.15f, -0.2f }, { 0.32f, 0.55f }, 0.1f);
				d = std::max(d, -Box(p, { -0.15f, -0.18f }, { 0.4f, 0.045f }, 0.0f));
				d = std::min(d, Box(p, { -0.15f, 0.43f }, { 0.13f, 0.1f }, 0.03f));
				d = std::min(d, glm::length(p - glm::vec2(0.32f, 0.62f)) - 0.08f);
				d = std::min(d, glm::length(p - glm::vec2(0.55f, 0.48f)) - 0.065f);
				d = std::min(d, glm::length(p - glm::vec2(0.52f, 0.8f)) - 0.055f);
				return d;
			}
			case 4: // Zapper: a lightning bolt.
			{
				static const std::vector<glm::vec2> bolt = { { 0.18f, 0.92f }, { -0.46f, 0.02f }, { -0.04f, 0.02f }, { -0.22f, -0.92f }, { 0.46f, 0.1f },
					{ 0.04f, 0.1f } };
				return Polygon(p, bolt);
			}
			default: // Ice: a six-armed crystal.
			{
				float d = 10.0f;

				for (int k = 0; k < 3; ++k)
				{
					const float a = float(k) * Pi / 3.0f + Pi * 0.5f;
					const glm::vec2 dir(std::cos(a), std::sin(a));
					d = std::min(d, Segment(p, -dir * 0.82f, dir * 0.82f) - 0.075f);

					for (const float end : { -1.0f, 1.0f })
					{
						const glm::vec2 base = dir * 0.5f * end;
						const glm::vec2 side(-dir.y, dir.x);
						d = std::min(d, Segment(p, base, base + (dir * end + side) * 0.2f) - 0.055f);
						d = std::min(d, Segment(p, base, base + (dir * end - side) * 0.2f) - 0.055f);
					}
				}

				return d;
			}
			}
		}

		// Icons are pictures in sRGB with straight alpha.
		Swim::Tooling::Image MakeIcon(int gadget)
		{
			constexpr int size = 64;
			Swim::Tooling::Image icon;
			icon.Width = icon.Height = size;
			icon.Rgba.resize(std::size_t(size * size * 4), 0);
			const float texel = 2.0f / float(size);

			for (int y = 0; y < size; ++y)
			{
				for (int x = 0; x < size; ++x)
				{
					// 4x supersampled for clean edges.
					float fill = 0.0f;
					float rim = 0.0f;

					for (int s = 0; s < 4; ++s)
					{
						const glm::vec2 p((float(x) + 0.25f + 0.5f * float(s % 2)) * texel - 1.0f, 1.0f - (float(y) + 0.25f + 0.5f * float(s / 2)) * texel);
						const float d = IconShape(gadget, p * 1.12f) / 1.12f;
						fill += std::clamp(0.5f - d / texel, 0.0f, 1.0f) * 0.25f;
						rim += std::clamp(0.5f - (d - texel * 2.5f) / texel, 0.0f, 1.0f) * 0.25f;
					}

					// White glyph, a soft dark rim round it.
					const float alpha = std::clamp(std::max(fill, rim * 0.55f), 0.0f, 1.0f);
					const float white = alpha > 0.0f ? std::clamp(fill / alpha, 0.0f, 1.0f) : 0.0f;
					std::uint8_t* out = &icon.Rgba[std::size_t((y * size + x) * 4)];
					out[0] = out[1] = out[2] = std::uint8_t((white <= 0.0031308f ? white * 12.92f : 1.055f * std::pow(white, 1.0f / 2.4f) - 0.055f) * 255.0f + 0.5f);
					out[3] = std::uint8_t(alpha * 255.0f + 0.5f);
				}
			}

			return icon;
		}

		// A five-pointed star, flat with a little depth (unit radius, in the XY plane).
		MeshData MakeStar()
		{
			MeshData mesh;
			constexpr float Depth = 0.28f;
			std::array<glm::vec3, 10> rim{};

			for (int i = 0; i < 10; ++i)
			{
				const float a = Pi * 0.5f + float(i) * Pi / 5.0f;
				const float r = i % 2 == 0 ? 1.0f : 0.45f;
				rim[std::size_t(i)] = glm::vec3(std::cos(a) * r, std::sin(a) * r, 0.0f);
			}

			const auto face = [&](glm::vec3 a, glm::vec3 b, glm::vec3 c, const glm::vec3& n)
			{
				if (glm::dot(glm::cross(b - a, c - a), n) < 0.0f)
				{
					std::swap(b, c);
				}

				const auto ia = mesh.AddVertex({ a.x, a.y, a.z }, { n.x, n.y, n.z }, { 0.5f, 0.5f });
				const auto ib = mesh.AddVertex({ b.x, b.y, b.z }, { n.x, n.y, n.z }, { 0.5f, 0.5f });
				const auto ic = mesh.AddVertex({ c.x, c.y, c.z }, { n.x, n.y, n.z }, { 0.5f, 0.5f });
				mesh.AddTriangle(ia, ib, ic);
			};

			const glm::vec3 front(0.0f, 0.0f, Depth * 0.5f);

			for (int i = 0; i < 10; ++i)
			{
				const glm::vec3 a = rim[std::size_t(i)];
				const glm::vec3 b = rim[std::size_t((i + 1) % 10)];
				// Each face is a shallow pyramid (a centre raised off the rim), so it catches light.
				const glm::vec3 nf = glm::normalize(glm::cross(b - a, front - a));
				face(a, b, front, nf.z > 0.0f ? nf : -nf);
				const glm::vec3 nb = glm::normalize(glm::cross(b - a, -front - a));
				face(a, b, -front, nb.z < 0.0f ? nb : -nb);
			}

			return mesh;
		}

		// A seat, four legs and a back.
		MeshData MakeChair()
		{
			using Engine::ProceduralMeshes::MakeBox;
			MeshData chair;
			AppendMesh(chair, MakeBox({ 0.24f, 0.03f, 0.24f }), { 0.0f, 0.46f, 0.0f });
			AppendMesh(chair, MakeBox({ 0.24f, 0.24f, 0.025f }), { 0.0f, 0.73f, 0.22f });

			for (int leg = 0; leg < 4; ++leg)
			{
				AppendMesh(chair, MakeBox({ 0.025f, 0.23f, 0.025f }), { leg % 2 == 0 ? -0.2f : 0.2f, 0.23f, leg < 2 ? -0.2f : 0.2f });
			}

			return chair;
		}

	} // namespace

	void AddProps(Swim::AssetBaker::Baker& baker)
	{
		baker.AddModelFolder("Models/Props",
			[](Swim::AssetBaker::ModelBuilder& model)
			{
				const auto add = [&](const char* name, MeshData mesh, const char* material)
				{
					Engine::ProceduralMeshes::GenerateTangents(mesh);
					model.AddNode(name, model.AddMesh(name, mesh, model.AddMaterial("Materials/Props/" + std::string(material) + ".swimmat")));
				};
				add("Caterang", MakeCaterang(), "Caterang");
				add("Claw", MakeClaw(), "Claw");
				add("Gel", MakeGelCanister(), "Gel");
				add("Zapper", MakeZapper(), "Zapper");
				add("Ice", MakeIceGrenade(), "Ice");
				add("Star", MakeStar(), "Star");
				add("Chair", MakeChair(), "ChairWood");
			});
		baker.AddModel("Models/City/Barrel.glb",
			[](Swim::AssetBaker::ModelBuilder& model)
			{
				MeshData barrel;
				AppendMesh(barrel, Engine::ProceduralMeshes::MakeCylinder(0.31f, 1.0f, 16), { 0.0f, 0.5f, 0.0f });
				Engine::ProceduralMeshes::GenerateTangents(barrel);
				model.AddNode("Barrel", model.AddMesh("Barrel", barrel, model.AddMaterial("Materials/City/Metal.swimmat")));
			});

		constexpr const char* Icons[] = { "", "Caterang", "Claw", "Gel", "Zapper", "Ice" };

		for (int gadget = 1; gadget <= 5; ++gadget)
		{
			baker.AddPicture("Textures/Icons/" + std::string(Icons[gadget]) + ".png", [gadget] { return MakeIcon(gadget); });
		}

		const auto add = [&baker](const char* path, const glm::vec3& color, float metallic, float roughness, const glm::vec3& emissive = glm::vec3(0.0f))
		{ AddMaterial(baker, "Materials/" + std::string(path) + ".swimmat", Plain(color, metallic, roughness, emissive)); };
		add("Props/Caterang", { 0.03f, 0.03f, 0.035f }, 0.8f, 0.4f);
		add("Props/Claw", { 0.5f, 0.5f, 0.52f }, 0.3f, 0.4f, { 0.2f, 0.1f, 0.02f });
		add("Props/Gel", { 0.85f, 0.9f, 1.0f }, 0.3f, 0.4f, { 0.9f, 2.2f, 4.0f });
		add("Props/Zapper", { 0.4f, 0.85f, 1.0f }, 0.3f, 0.2f, { 3.0f, 7.0f, 12.0f });
		add("Props/Ice", { 0.75f, 0.92f, 1.0f }, 0.3f, 0.4f, { 0.6f, 1.2f, 1.8f });
		add("Props/Star", Engine::SrgbColor(255, 214, 92), 0.0f, 0.35f, { 4.0f, 3.0f, 0.8f });
		add("Props/ChairWood", Engine::SrgbColor(96, 62, 36), 0.0f, 0.6f);
		add("Props/Rope", glm::vec3(0.02f), 0.6f, 0.4f);
		add("Props/Hook", glm::vec3(0.6f), 1.0f, 0.3f, { 0.4f, 0.2f, 0.05f });
		add("Props/AimMark", { 0.4f, 0.85f, 1.0f }, 0.0f, 0.5f, { 0.6f, 1.6f, 2.6f });
		add("Props/FightRing", glm::vec3(0.02f), 0.0f, 0.5f, { 3.0f, 0.5f, 0.3f });
		add("Reel/Facade", glm::vec3(0.16f, 0.085f, 0.07f), 0.0f, 0.75f);
		add("Reel/Windows", glm::vec3(0.9f, 0.62f, 0.32f), 0.0f, 0.4f, glm::vec3(2.6f, 1.6f, 0.7f));
		add("Reel/NeonPink", glm::vec3(1.0f, 0.18f, 0.58f), 0.0f, 0.3f, glm::vec3(7.0f, 1.0f, 3.6f));
		add("Reel/NeonCyan", glm::vec3(0.18f, 0.9f, 1.0f), 0.0f, 0.3f, glm::vec3(0.9f, 5.5f, 7.0f));
		add("Reel/NeonAmber", glm::vec3(1.0f, 0.7f, 0.15f), 0.0f, 0.3f, glm::vec3(7.0f, 4.0f, 0.7f));
		add("Reel/NeonViolet", glm::vec3(0.6f, 0.35f, 1.0f), 0.0f, 0.3f, glm::vec3(3.6f, 1.8f, 7.0f));
		add("Reel/Asphalt", glm::vec3(0.035f, 0.036f, 0.04f), 0.0f, 0.22f);
		add("Reel/Pavement", glm::vec3(0.16f, 0.155f, 0.15f), 0.0f, 0.55f);
		add("Reel/Kerb", glm::vec3(0.3f, 0.29f, 0.27f), 0.0f, 0.6f);
		add("Reel/Dash", glm::vec3(0.75f, 0.7f, 0.5f), 0.0f, 0.5f, glm::vec3(0.12f, 0.11f, 0.07f));
		add("Reel/Pole", glm::vec3(0.05f, 0.06f, 0.06f), 0.85f, 0.4f);
		add("Reel/LampHead", glm::vec3(1.0f, 0.8f, 0.5f), 0.0f, 0.3f, glm::vec3(9.0f, 6.0f, 2.6f));
		add("Reel/Car", glm::vec3(0.08f, 0.1f, 0.14f), 0.7f, 0.25f);
		add("Reel/Tail", glm::vec3(0.8f, 0.05f, 0.04f), 0.0f, 0.3f, glm::vec3(6.0f, 0.3f, 0.2f));
	}

} // namespace ManCat::Bake

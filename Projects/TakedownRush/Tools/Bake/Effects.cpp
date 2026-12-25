#include "Tools/Bake/Bake.h"

#include "Engine/Runtime/Procedural/UvMesh.h"

#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

// The flames of a boosting car, and the driver a wreck throws out (Racing/RaceFx.cpp and
// Racing/RaceDrivers.cpp move them).
namespace TakedownRush::Bake
{

	namespace
	{

		using namespace Engine::Procedural;

		float Wobble(float x)
		{
			const float i = std::floor(x);
			const float f = x - i;
			const auto h = [](float v) { return glm::fract(std::sin(v * 127.1f) * 43758.5453f); };
			return glm::mix(h(i), h(i + 1.0f), f * f * (3.0f - 2.0f * f));
		}

		// The jet side on, mouth at u = 0: a white-blue core with shock diamonds inside a blue
		// sheath that frays toward the tip.
		TextureImage MakeJetTexture(int variant)
		{
			TextureImage image(256, 96);
			const float seed = static_cast<float>(variant) * 37.3f;

			for (int y = 0; y < image.Height; ++y)
			{
				for (int x = 0; x < image.Width; ++x)
				{
					const float u = (static_cast<float>(x) + 0.5f) / static_cast<float>(image.Width);
					const float v = ((static_cast<float>(y) + 0.5f) / static_cast<float>(image.Height) - 0.5f) * 2.0f;
					const float lick = 0.16f * (Wobble(u * 7.0f + seed + (v > 0.0f ? 50.0f : 0.0f)) - 0.5f) * u;
					const float width = 0.62f * std::pow(std::max(1.0f - u, 0.0f), 0.55f) * (0.62f + 0.75f * std::min(u * 5.0f, 1.0f) * (1.0f - 0.35f * u)) + lick;
					const float d = std::abs(v) / std::max(width, 0.02f);
					const float sheath = std::pow(std::clamp(1.0f - d, 0.0f, 1.0f), 0.8f) * glm::smoothstep(1.0f, 0.55f, u);
					const float streak = 0.75f + 0.5f * Wobble(v * 9.0f + seed + u * 2.0f);
					const float diamonds = 0.65f + 0.35f * std::cos(u * 34.0f + static_cast<float>(variant));
					const float core = std::pow(std::clamp(1.0f - d * 2.1f, 0.0f, 1.0f), 1.2f) * glm::smoothstep(0.62f, 0.05f, u) * diamonds;
					const glm::vec3 blue = glm::mix(glm::vec3(0.16f, 0.42f, 1.0f), glm::vec3(0.2f, 0.16f, 0.95f), u);
					const glm::vec3 color = glm::mix(blue, glm::vec3(0.86f, 0.95f, 1.0f), std::clamp(core * 1.3f, 0.0f, 1.0f));
					image.Set(x, y, color, std::clamp(sheath * streak * 0.55f + core * 0.8f, 0.0f, 1.0f));
				}
			}

			return image;
		}

		// The mouth seen from behind: a hot point, a blue halo and thin star rays.
		TextureImage MakeStarTexture()
		{
			TextureImage image(128, 128);

			for (int y = 0; y < 128; ++y)
			{
				for (int x = 0; x < 128; ++x)
				{
					const glm::vec2 p((static_cast<float>(x) - 63.5f) / 63.5f, (static_cast<float>(y) - 63.5f) / 63.5f);
					const float r = glm::length(p);
					const float edge = glm::smoothstep(1.0f, 0.6f, r);
					const float halo = std::exp(-r * r * 11.0f) * 0.75f + std::exp(-r * 4.2f) * 0.22f;
					const float hot = std::exp(-r * r * 90.0f);
					const float ray = std::exp(-std::abs(p.y) * 55.0f) * std::exp(-std::abs(p.x) * 3.2f) * 0.6f + std::exp(-std::abs(p.x) * 70.0f) * std::exp(-std::abs(p.y) * 5.5f) * 0.3f;
					const float white = std::clamp(hot * 1.4f + ray * 0.35f, 0.0f, 1.0f);
					image.Set(x, y, glm::mix(glm::vec3(0.18f, 0.42f, 1.0f), glm::vec3(0.92f, 0.97f, 1.0f), white), std::clamp((halo + hot + ray) * edge, 0.0f, 1.0f));
				}
			}

			return image;
		}

		Engine::MaterialAsset Glow(const std::string& picture, float strength)
		{
			Engine::MaterialAsset material;
			material.BaseColor = glm::vec4(1.0f);
			material.Surface = Engine::MaterialSurface::Transparent;
			material.Unlit = true;
			material.DoubleSided = true;
			material.BaseColorTexture.Path = picture;
			material.EmissiveTexture.Path = picture;
			material.Emissive = glm::vec3(1.0f);
			material.EmissiveStrength = strength;
			return material;
		}

		// A limb along Y around its middle: `radius` thick, `half` from there to where the rounding begins.
		Engine::ProceduralMeshes::MeshData Limb(float radius, float half)
		{
			constexpr int Steps = 8;
			std::vector<glm::vec2> profile;

			for (const float end : { -1.0f, 1.0f })
			{
				for (int k = 0; k <= Steps; ++k)
				{
					const float angle = glm::half_pi<float>() * (static_cast<float>(k) / Steps - (end < 0.0f ? 1.0f : 0.0f));
					profile.push_back({ radius * std::cos(angle), end * half + radius * std::sin(angle) });
				}
			}

			profile.front().x = profile.back().x = 0.0f;
			FlatMesh mesh;
			mesh.Lathe(profile, 28, 0);
			mesh.SmoothNormals(50.0f);
			return Weld(mesh.ToMeshData());
		}

	} // namespace

	void AddEffects(Swim::AssetBaker::Baker& baker)
	{
		for (int k = 0; k < 3; ++k)
		{
			const std::string name = "Jet " + std::to_string(k + 1);
			baker.AddPicture("Textures/Flame/" + name + ".png", [k] { return ToImage(MakeJetTexture(k)); });
			AddMaterial(baker, "Materials/Flame/" + name + ".swimmat", Glow("Textures/Flame/" + name + ".png", 9.0f));
		}

		baker.AddPicture("Textures/Flame/Star.png", [] { return ToImage(MakeStarTexture()); });
		AddMaterial(baker, "Materials/Flame/Star.swimmat", Glow("Textures/Flame/Star.png", 11.0f));
		baker.AddModelFolder("Models/Flame",
			[](Swim::AssetBaker::ModelBuilder& model)
			{
				// Cards along +X from their left edge, facing +Z.
				UvMesh card;
				card.Quad({ 0.0f, -0.5f, 0.0f }, { 1.0f, -0.5f, 0.0f }, { 1.0f, 0.5f, 0.0f }, { 0.0f, 0.5f, 0.0f }, { 0, 1 }, { 1, 1 }, { 1, 0 }, { 0, 0 });

				for (const char* name : { "Jet 1", "Jet 2", "Jet 3", "Star" })
				{
					model.AddNode(name, model.AddMesh(name, Weld(card.ToMeshData()), model.AddMaterial(std::string("Materials/Flame/") + name + ".swimmat")));
				}
			});

		AddMaterial(baker, "Materials/Driver/Suit.swimmat", Plain({ 0.07f, 0.075f, 0.09f }, 0.0f, 0.75f));
		AddMaterial(baker, "Materials/Driver/Helmet.swimmat", Plain({ 0.75f, 0.72f, 0.66f }, 0.2f, 0.35f));
		AddMaterial(baker, "Materials/Driver/Visor.swimmat", Plain(glm::vec3(0.02f), 0.0f, 0.12f));
		baker.AddModel("Models/Driver/Driver.glb",
			[](Swim::AssetBaker::ModelBuilder& model)
			{
				const std::uint32_t suit = model.AddMaterial("Materials/Driver/Suit.swimmat");
				// The capsules of the engine's ragdoll, 1.8 m tall.
				// They stand together as a figure; the game hangs each on its bone. `side`: how far out
				// the left and the right one are.
				const auto part = [&](const std::string& name, float radius, float half, float height, float side = 0.0f)
				{
					const std::uint32_t mesh = model.AddMesh(name, Limb(radius, half), suit);
					model.AddNode(name, mesh, { side, height, 0.0f });

					if (side > 0.0f)
					{
						model.AddNode(name + " Left", mesh, { -side, height, 0.0f });
					}
				};
				part("Pelvis", 0.11f, 0.01f, 0.95f);
				part("Torso", 0.13f, 0.07f, 1.25f);
				part("Upper Arm", 0.05f, 0.09f, 1.27f, 0.2f);
				part("Lower Arm", 0.045f, 0.085f, 1.0f, 0.2f);
				part("Upper Leg", 0.07f, 0.14f, 0.68f, 0.1f);
				part("Lower Leg", 0.06f, 0.15f, 0.26f, 0.1f);

				const std::uint32_t head = model.AddMesh("Head", Limb(0.1f, 0.01f), model.AddMaterial("Materials/Driver/Helmet.swimmat"));
				// The visor: a band a little proud of the shell, across the front (-Z).
				FlatMesh band;
				constexpr int Steps = 12;
				const auto at = [](int step, float height)
				{
					const float angle = (static_cast<float>(step) / Steps - 0.5f) * 2.2f;
					const float radius = std::sqrt(0.108f * 0.108f - height * height);
					return glm::vec3(std::sin(angle) * radius, height, -std::cos(angle) * radius);
				};

				for (int k = 0; k < Steps; ++k)
				{
					const glm::vec3 out = at(k, 0.0f) + at(k + 1, 0.0f);

					for (const float low : { -0.02f, 0.01f })
					{
						band.Quad(at(k, low), at(k + 1, low), at(k + 1, low + 0.03f), at(k, low + 0.03f), 0, &out);
					}
				}

				band.SmoothNormals(50.0f);
				model.AddPart(head, Weld(band.ToMeshData()), model.AddMaterial("Materials/Driver/Visor.swimmat"));
				model.AddNode("Head", head, { 0.0f, 1.58f, 0.0f });
			});
	}

} // namespace TakedownRush::Bake

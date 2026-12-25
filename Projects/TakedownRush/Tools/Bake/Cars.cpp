#include "Tools/Bake/Bake.h"

#include "Racing/RacingContent.h"
#include "Tools/Bake/Generators/CarBody.h"
#include "Tools/Bake/Generators/CarModel.h"

#include <glm/gtc/constants.hpp>

#include <algorithm>
#include <cmath>
#include <map>
#include <string>

// Every car as a model: the racers in parts that a paint job can colour, the traffic in one material
// a paint. All of them are painted with swatches of one palette (Making.h), which is how the game
// tells glass from paint when a car is dented.
namespace TakedownRush::Bake
{

	namespace
	{

		using Swim::AssetBaker::ModelBuilder;

		constexpr std::uint32_t RacerWreckSeed = 7u;
		constexpr std::uint32_t TrafficWreckSeed = 11u;

		std::string LiveryFile(int swatch) { return "Materials/Cars/Livery" + std::to_string(swatch - SwLivery + 1) + ".swimmat"; }

		std::string PartFile(int part)
		{
			switch (part)
			{
			case SwPaint:
				return "Materials/Cars/Paint.swimmat";
			case SwDuo:
				return "Materials/Cars/Accent.swimmat";
			case SwRim:
				return "Materials/Cars/Rims.swimmat";
			case SwTaillight:
				return "Materials/Cars/TailLights.swimmat";
			case SwTrim:
				return "Materials/Cars/Details.swimmat";
			default:
				return LiveryFile(part);
			}
		}

		// A mesh with a material for each kind of part (CarPartOf).
		std::uint32_t AddParts(ModelBuilder& model, std::map<int, std::uint32_t>& materials, const std::string& name, const FlatMesh& mesh)
		{
			std::map<int, FlatMesh> parts;
			const auto& corners = mesh.Vertices();

			for (std::size_t i = 0; i + 2 < corners.size(); i += 3)
			{
				auto& part = parts[CarPartOf(corners[i].Swatch)].Vertices();
				part.insert(part.end(), corners.begin() + static_cast<std::ptrdiff_t>(i), corners.begin() + static_cast<std::ptrdiff_t>(i) + 3);
			}

			std::uint32_t made = Swim::AssetBaker::None;

			for (const auto& [part, triangles] : parts)
			{
				const auto [material, added] = materials.try_emplace(part);

				if (added)
				{
					material->second = model.AddMaterial(PartFile(part));
				}

				if (made == Swim::AssetBaker::None)
				{
					made = model.AddMesh(name, Weld(triangles.ToMeshData()), material->second);
				}
				else
				{
					model.AddPart(made, Weld(triangles.ToMeshData()), material->second);
				}
			}

			return made;
		}

		// All four, where they stand; the left ones are the right ones turned round.
		void AddWheels(ModelBuilder& model, BodyStyle style, std::uint32_t front, std::uint32_t rear)
		{
			constexpr const char* names[] = { "Wheel Front Left", "Wheel Front Right", "Wheel Rear Left", "Wheel Rear Right" };
			const auto places = WheelPositions(style);

			for (std::size_t i = 0; i < places.size(); ++i)
			{
				const glm::quat turn = places[i].x < 0.0f ? glm::angleAxis(glm::pi<float>(), glm::vec3(0, 1, 0)) : glm::quat(1.0f, 0.0f, 0.0f, 0.0f);
				model.AddNode(names[i], i < 2 ? front : rear, places[i], turn);
			}
		}

		void AddRacer(Swim::AssetBaker::Baker& baker, BodyStyle style)
		{
			const std::string file = std::string(GetStyleFile(style)) + ".glb";
			baker.AddModel("Models/Cars/" + file,
				[style](ModelBuilder& model)
				{
					model.SetCompressed(true);
					std::map<int, std::uint32_t> materials;
					model.AddNode("Body", AddParts(model, materials, "Body", BuildCarBody(style)));
					AddWheels(model, style, AddParts(model, materials, "Wheel Front", BuildWheel(style, false)), AddParts(model, materials, "Wheel Rear", BuildWheel(style, true)));

					// Where the boost comes out: move one and its flame goes along.
					FlatMesh mouth;
					mouth.Cylinder(glm::vec3(0.0f, 0.0f, -0.12f), glm::vec3(0, 0, 1), 0.03f, 0.001f, 12, SwInterior, SwInterior);
					std::uint32_t mesh = Swim::AssetBaker::None;
					int pipe = 0;

					for (const glm::vec3& at : ExhaustPositions(style))
					{
						mesh = mesh == Swim::AssetBaker::None ? AddParts(model, materials, "Exhaust", mouth) : mesh;
						model.AddNode("Exhaust " + std::to_string(++pipe), mesh, at);
					}
				});
			baker.AddModel("Models/Cars/Wrecks/" + file,
				[style](ModelBuilder& model)
				{
					model.SetCompressed(true);
					std::map<int, std::uint32_t> materials;
					model.AddNode("Wreck", AddParts(model, materials, "Wreck", CrumpleBody(BuildCarBody(style), style, RacerWreckSeed)));
				});
		}

		void AddTraffic(Swim::AssetBaker::Baker& baker, BodyStyle style)
		{
			const std::string file = std::string(GetStyleFile(style)) + ".glb";
			// The paint it has in the editor; the game picks one for each car.
			const std::string paint = std::string("Materials/Traffic/") + TrafficPaints[static_cast<std::size_t>(style) % TrafficPaints.size()] + ".swimmat";
			baker.AddModel("Models/Traffic/" + file,
				[style, paint](ModelBuilder& model)
				{
					model.SetCompressed(true);
					const std::uint32_t material = model.AddMaterial(paint);
					model.AddNode("Body", model.AddMesh("Body", Weld(BuildCarBody(style).ToMeshData()), material));
					AddWheels(model, style, model.AddMesh("Wheel Front", Weld(BuildWheel(style, false).ToMeshData()), material), model.AddMesh("Wheel Rear", Weld(BuildWheel(style, true).ToMeshData()), material));
				});
			baker.AddModel("Models/Traffic/Wrecks/" + file,
				[style, paint](ModelBuilder& model)
				{
					model.SetCompressed(true);
					model.AddNode("Wreck", model.AddMesh("Wreck", Weld(CrumpleBody(BuildCarBody(style, true), style, TrafficWreckSeed).ToMeshData()), model.AddMaterial(paint)));
				});
		}

		float Linear(float srgb) { return srgb <= 0.04045f ? srgb / 12.92f : std::pow((srgb + 0.055f) / 1.055f, 2.4f); }

		// A lamp's colour (sRGB) under its white lens.
		glm::vec3 LampLight(const glm::vec3& color, float strength)
		{
			const glm::vec3 c = glm::min(color * LampLens, glm::vec3(1.0f));
			return glm::vec3(Linear(c.r), Linear(c.g), Linear(c.b)) * strength;
		}

		void AddRacerMaterials(Swim::AssetBaker::Baker& baker)
		{
			const std::string lacquer = "Textures/Cars/Lacquer";
			const std::string details = "Textures/Cars/Details";
			const std::string burnt = "Textures/Cars/Burnt";
			AddPalette(baker, lacquer, [] { return MakeCarLacquer(); }, false);
			AddPalette(baker, details, [] { return MakeCarDetails(); });
			AddPalette(baker, burnt, [] { return MakeBurntPalette(); });

			// The colours are the first car's, for the editor: the game lays each paint job over them.
			Engine::MaterialAsset paint = PaletteMaterial(lacquer);
			paint.Rain = Engine::MaterialRain::Body;
			paint.Kind = Engine::MaterialKind::CarPaint;
			paint.BaseColor = { 0.91f, 0.57f, 0.004f, 1.0f };
			paint.Metallic = 0.0f;
			paint.Roughness = 0.06f;
			paint.PaintEdge = { 0.6f, 0.38f, 0.003f, 1.0f };
			AddMaterial(baker, "Materials/Cars/Paint.swimmat", paint);

			Engine::MaterialAsset accent = PaletteMaterial(lacquer);
			accent.Rain = Engine::MaterialRain::Body;
			accent.BaseColor = { 0.003f, 0.003f, 0.003f, 1.0f };
			accent.Metallic = 0.0f;
			accent.Roughness = 0.08f;
			AddMaterial(baker, "Materials/Cars/Accent.swimmat", accent);

			// One for each way the accent patterns overlap: the game gives it the paint or the accent colour.
			for (int bits = 1; bits < 16; ++bits)
			{
				AddMaterial(baker, LiveryFile(SwLivery + bits - 1), (bits & LiveryFactory) != 0 ? accent : paint);
			}

			Engine::MaterialAsset rims = accent;
			rims.BaseColor = { 0.68f, 0.69f, 0.75f, 1.0f };
			rims.Metallic = 1.0f;
			rims.Roughness = 0.15f;
			AddMaterial(baker, "Materials/Cars/Rims.swimmat", rims);

			Engine::MaterialAsset trim = PaletteMaterial(details, 6.0f);
			trim.Rain = Engine::MaterialRain::Body;
			AddMaterial(baker, "Materials/Cars/Details.swimmat", trim);

			Engine::MaterialAsset lamps = trim;
			lamps.EmissiveStrength = 1.0f;
			lamps.Emissive = LampLight(glm::vec3(0.9f, 0.04f, 0.02f) * 0.45f, 6.0f);
			AddMaterial(baker, "Materials/Cars/TailLights.swimmat", lamps);
			lamps.Emissive = LampLight({ 1.0f, 0.1f, 0.06f }, 9.0f);
			AddMaterial(baker, "Materials/Cars/BrakeLights.swimmat", lamps);

			Engine::MaterialAsset shell = PaletteMaterial(burnt, 6.0f);
			shell.Rain = Engine::MaterialRain::Body;
			AddMaterial(baker, "Materials/Cars/Burnt.swimmat", shell);
		}

		void AddTrafficMaterials(Swim::AssetBaker::Baker& baker)
		{
			// In the order of TrafficPaints: dull, sun-faded.
			constexpr glm::vec3 colors[] = { { 0.42f, 0.44f, 0.46f }, { 0.62f, 0.6f, 0.55f }, { 0.2f, 0.26f, 0.38f }, { 0.45f, 0.12f, 0.1f }, { 0.25f, 0.33f, 0.22f },
				{ 0.78f, 0.77f, 0.72f }, { 0.1f, 0.1f, 0.11f }, { 0.55f, 0.47f, 0.3f }, { 0.35f, 0.42f, 0.5f }, { 0.6f, 0.52f, 0.18f } };
			static_assert(std::size(colors) == TrafficPaints.size());

			for (std::size_t i = 0; i < TrafficPaints.size(); ++i)
			{
				const std::string name = TrafficPaints[i];
				const glm::vec3 color = colors[i];
				AddPalette(baker, "Textures/Traffic/" + name, [color] { return MakeCarPalette(color, color * 0.7f, false, 0.15f); });
				Engine::MaterialAsset material = PaletteMaterial("Textures/Traffic/" + name, 6.0f);
				material.Rain = Engine::MaterialRain::Body;
				AddMaterial(baker, "Materials/Traffic/" + name + ".swimmat", material);
			}
		}

	} // namespace

	void AddCars(Swim::AssetBaker::Baker& baker)
	{
		AddRacerMaterials(baker);
		AddTrafficMaterials(baker);

		for (int i = 0; i < static_cast<int>(BodyStyle::Count); ++i)
		{
			const auto style = static_cast<BodyStyle>(i);

			if (IsRacer(style))
			{
				AddRacer(baker, style);
			}

			if (IsTraffic(style))
			{
				AddTraffic(baker, style);
			}
		}
	}

} // namespace TakedownRush::Bake

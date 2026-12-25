#pragma once

#include "Engine/Components/MeshRenderer.h"
#include "Engine/Systems/Renderer/Runtime/MeshLibrary.h"
#include "Racing/Making.h"
#include "Racing/RaceTypes.h"

#include <glm/glm.hpp>

#include <array>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace Engine
{
	class Scene;
	struct MaterialDesc;
	struct ModelKit;
	namespace ProceduralMeshes
	{
		struct MeshData;
	}
} // namespace Engine

// The cars as the game shows them: models from Assets/Models/Cars and Assets/Models/Traffic, dressed
// in materials that start from Assets/Materials/Cars. TakedownRushBaker makes the files (Tools/Bake).
namespace TakedownRush
{

	// Reads every car and paint of the game behind a loading screen. The Get functions below work
	// before that too: they wait for the files they need.
	class VehicleContent
	{

	  public:

		// Starts reading unless that has been done.
		static void Start(Engine::Scene& scene);

		// True once all of it is read.
		static bool Update(Engine::Scene& scene);

		static bool IsReady();

		// On the GPU too.
		static bool IsResident(Engine::Scene& scene);

	};

	// Whether all the pictures of a material are on the graphics card: without them it shows white.
	bool HasPictures(Engine::Scene& scene, const Engine::MaterialDesc& material);

	// A boosting car's flames, and the driver a wreck throws out (Tools/Bake/Effects.cpp).
	inline constexpr const char* FlameFile = "Models/Flame";
	inline constexpr const char* DriverFile = "Models/Driver/Driver.glb";

	// A model file, now, whatever it takes: behind a loading screen it is there already.
	const Engine::ModelKit& NeedKit(Engine::Scene& scene, const std::string& path, bool geometry = false);

	// What a node of a model file shows. VehicleContent reads those two along with the cars.
	std::vector<Engine::MeshRendererPart> GetKitParts(Engine::Scene& scene, const char* file, const std::string& node);

	// The swatch of the car palette that a corner of a car's model is painted with.
	int SwatchAt(const glm::vec2& uv);

	// What a swatch is made of, named by one swatch of that kind: SwPaint, SwDuo (the accent
	// colour), SwRim, SwTaillight, SwTrim (all that no paint job changes), or the livery swatch itself.
	int CarPartOf(int swatch);

	// One material's share of a car.
	struct CarPart
	{
		MeshHandle Mesh;
		int Swatch = SwPaint; // As CarPartOf names them.
	};

	using CarParts = std::vector<CarPart>;
	using CarGeometry = std::vector<std::shared_ptr<const Engine::ProceduralMeshes::MeshData>>;

	struct CarModel
	{
		CarParts Body;
		CarParts Wreck;
		CarParts WheelFront; // For the right side; turned round for the left.
		CarParts WheelRear;
		CarGeometry Geometry;			// Of the body, for the dents.
		std::vector<glm::vec3> Exhausts; // The mouths of its pipes; empty when none are on show.
	};

	const CarModel& GetCarModel(Engine::Scene& scene, BodyStyle style);

	// A paint job: a material for each kind of part.
	struct CarPaint
	{
		std::uint32_t Paint = 0;
		std::uint32_t Accent = 0;
		std::uint32_t Rims = 0;
		std::uint32_t Details = 0;
		std::uint32_t TailLights = 0;
		std::uint32_t BrakeLights = 0;
		CarAccents Accents = CarAccents::None;

		std::uint32_t Get(int part, bool braking) const;
	};

	CarPaint GetCarPaint(Engine::Scene& scene, const CarLook& look);

	// The same for every part: what is left of any car when it has burnt.
	CarPaint GetBurntPaint(Engine::Scene& scene);

	std::vector<Engine::MeshRendererPart> Dress(const CarParts& parts, const CarPaint& paint, bool braking = false);

	// Everyday cars: one material each.
	struct TrafficModel
	{
		MeshHandle Body; // Without wheels.
		MeshHandle WheelFront;
		MeshHandle WheelRear;
		MeshHandle Wreck;  // The same, crumpled.
		float Bottom = 0.0f; // Of the wheels, from the body's middle.
	};

	const TrafficModel& GetTrafficModel(Engine::Scene& scene, BodyStyle style);

	// Civilian paint jobs: dull, sun-faded colours (index wraps).
	inline constexpr std::array TrafficPaints = { "Gunmetal", "FadedBeige", "Navy", "Oxblood", "Olive", "DirtyWhite", "Black", "Bronze", "SlateBlue", "Mustard" };

	std::uint32_t GetTrafficMaterial(Engine::Scene& scene, int index);

	// Every body has its files: the racers in Models/Cars, the traffic in Models/Traffic.
	const char* GetStyleFile(BodyStyle style);

	bool IsRacer(BodyStyle style);
	bool IsTraffic(BodyStyle style);

} // namespace TakedownRush

#pragma once

#include "Engine/Components/MeshRenderer.h"
#include "Racing/RaceFx.h"
#include "Racing/RaceLook.h"
#include "Racing/RacingContent.h"
#include "Racing/ShowCar.h"
#include "Racing/Track.h"

#include <entt/entt.hpp>
#include <glm/glm.hpp>

#include <array>
#include <cstdint>
#include <random>
#include <string>
#include <vector>

namespace Engine
{
	class Scene;
} // namespace Engine

// The attract-mode reel behind the loading and title screens: a car flat out down an endless
// street, weaving through traffic (and past a rival), filmed from a set of camera setups that
// cut to a new place every few seconds. The street is a ring of tiles
// that leap ahead of the car as it passes them, so it never ends; each cut puts the car back
// at the start in a new environment (a track theme's sky, sun and buildings).
namespace TakedownRush
{

	// The street's measures and files, for TakedownRushBaker too (Tools/Bake/Reel.cpp).
	namespace ReelStreet
	{
		inline constexpr float LaneWidth = 3.6f;
		inline constexpr float RoadHalf = 7.2f;
		inline constexpr float KerbWidth = 4.5f;
		inline constexpr float TileLength = 24.0f;
		inline constexpr int HouseStyles = 4; // The facade's quadrants: glass tower, brick, stucco, eastern timber.
		inline constexpr int MostStoreys = 4; // Of 14 m.
		inline constexpr const char* StreetFile = "Models/Reel/Street";

		// The node of a house.
		std::string HouseName(int style, int storeys);

		// Lined with houses; the others get their own trees, rocks and works.
		bool IsStreet(Scenery kind);

		// "Canyon", as in Materials/Reel/Canyon Land.swimmat.
		const char* GetCountry(Scenery kind);

		// Its roadsides.
		std::string GetCountryFile(Scenery kind);
	} // namespace ReelStreet

	class Showreel
	{

	  public:

		enum class Mode
		{
			Loading, // Every setup, ten seconds each.
			Title,	 // High, top-down chase shots, shaking hard.
		};

		// `origin`: where the street starts (it runs along -Z from there). `themeIndex`: the
		// first setup's environment (the next ones are picked at random).
		void Build(Engine::Scene& scene, Mode mode, const glm::vec3& origin, int carType, const CarLook& look, int themeIndex);

		void Destroy(Engine::Scene& scene);

		// Reads the cars and the street ahead of Build; true once a reel would be up at
		// once (the scene before it stays on screen until then).
		static bool Warm(Engine::Scene& scene, int themeIndex);

		// Goes on reading the other places, one after another, so that no loading screen waits for its
		// own. Once a frame while there is time.
		static void WarmAll(Engine::Scene& scene);

		// All of the picture is there. Before that something would be seen to appear.
		bool Complete() const { return built && !waiting; }

		// Moves everything; with `ownsCamera` it also films it (camera, blur, shake).
		void Update(Engine::Scene& scene, float dt, bool ownsCamera);

		// The reel's sun, sky and grade on or off (off while another set is on screen).
		void ShowLook(Engine::Scene& scene, bool on);

		// The hero car's paint job / model, when the player changes it.
		void SetCar(Engine::Scene& scene, int carType, const CarLook& look);

		// The cars and the street are there (until then, only the sky; see VehicleContent).
		bool Built() const { return built; }

		// The current environment's name (for a caption).
		const char* PlaceName() const;

	  private:

		struct Tile
		{
			float Z = 0.0f; // Centre, along the street (relative to the origin).
			int Index = 0;	// Which tile of the ring (for its looks).
			entt::entity Road = entt::null;
			entt::entity Ground = entt::null;
			std::array<entt::entity, 2> Kerb{ entt::null, entt::null };
			std::array<entt::entity, 2> Building{ entt::null, entt::null };
			entt::entity Lamp = entt::null;
			entt::entity LampHead = entt::null;
			entt::entity Gantry = entt::null;
		};

		struct Traffic
		{
			entt::entity Entity = entt::null;
			std::array<entt::entity, 4> Wheels{ entt::null, entt::null, entt::null, entt::null };
			BodyStyle Style = BodyStyle::Sedan;
			float X = 0.0f;
			float Target = 0.0f; // The lane it is moving into (out of a racer's way).
			float Vx = 0.0f;	 // Sideways speed (eased, never a jump).
			bool Yielded = false; // Already moved over once (it never dithers back and forth).
			float Spin = 0.0f;
			float Z = 0.0f;
			float Speed = 20.0f; // Along -Z; oncoming cars go the other way.
			bool Oncoming = false;
			// Hit: thrown, tumbling, until it is far behind.
			bool Loose = false;
			float Y = 0.0f; // Above where it stands.
			glm::vec3 Velocity{ 0.0f };
			glm::vec3 Tumble{ 0.0f };
			glm::quat Turn{ 1.0f, 0.0f, 0.0f, 0.0f };
			float LastHit = -1.0f;
		};

		struct Racer
		{
			float X = 1.8f;
			float Target = 1.8f;
			float Vx = 0.0f;
			float Z = 0.0f;
			float Yaw = 0.0f;
			float Roll = 0.0f;
			float Seek = 0.0f; // Seconds until it looks for a new lane anyway.
			float Lock = 0.0f; // Seconds before it may change its mind about the lane it chose.
			float Spin = 0.0f; // Wheel roll angle.
		};

		// The rest of Build, once its content is made.
		void Finish(Engine::Scene& scene);

		void TakeContent(Engine::Scene& scene);

		void Setup(Engine::Scene& scene, bool first);

		void PlaceTile(Engine::Scene& scene, Tile& tile);

		// The land, trees and rocks of the map, read in the background; true once they can be used.
		bool Landscape(Engine::Scene& scene);

		void Respawn(Traffic& car, float aheadOf);

		// Traffic about to be run into by a racer moves over to the free lane on its side.
		void Yield(Traffic& car, float dt);


		void Drive(Racer& racer, float dt, float z, bool rival);

		// Nothing passes through anything: racers lean on each other, whatever else they reach is sent
		// flying, and that takes the next car along.
		void Collide(float dt);

		void Knock(Traffic& car, const glm::vec3& velocity, const glm::vec3& at);

		// Seconds until a car in lane `x` at `z` would run into traffic (99: never).
		float TimeToHit(float x, float z) const;

		void Film(Engine::Scene& scene, float dt);

		// The camera position moved clear of the street's buildings, poles and gantries and
		// lifted over any car it would be inside.
		glm::vec3 Clear(glm::vec3 eye, float dt);

		// Rolls the next procedural close shot.
		void PlanClose();

		struct ClosePlan
		{
			float Azimuth = 45.0f; // Degrees from straight behind, toward the right flank.
			float Drift = 0.0f;	   // Degrees it swings through over the shot.
			float Elevation = 25.0f;
			float Distance = 5.0f;
			float Fov = 46.0f;
			float Height = 0.5f; // Where it looks: above the car's ground point...
			float Lead = 0.0f;	 // ...and along it (- toward the nose).
		};

		void Pose(Engine::Scene& scene, entt::entity entity, const glm::vec3& position, const glm::quat& rotation);

		Mode mode = Mode::Loading;
		glm::vec3 origin{ 0.0f };
		bool built = false;
		bool pending = false; // Built as soon as its content is ready.
		bool lookOn = false;
		RaceLook look;
		TrackTheme theme{};
		std::vector<std::vector<Engine::MeshRendererPart>> roadside; // Of this theme; none for a street.
		std::uint32_t landMaterial = 0;
		bool waiting = false; // For them.
		int themeIndex = 0;
		int setupCount = 0;
		std::mt19937 random{ 7u };
		ShowCar hero;
		ShowCar rival;
		int heroType = 0;
		CarLook heroLook;
		std::vector<Tile> tiles;
		std::vector<Traffic> traffic;
		Racer heroDrive;
		Racer rivalDrive;
		RaceFx fx;
		float lastShunt = -1.0f;
		float distance = 0.0f; // How far the car has gone since the cut.
		float shotTime = 0.0f;
		float shotLength = 10.0f;
		float clock = 0.0f;
		float cameraLift = 0.0f;
		float wheelSide = 1.0f; // The flank the wheel camera is bolted to.
		bool bandAbove = false; // The shot keeps above the overhead lamps and gantries.
		float rivalOffset = 8.0f; // The rival's distance behind the hero (- ahead).
		ClosePlan plan;
		std::array<int, 3> recentShots{ -1, -1, -1 };
		int shot = 0;
		float kick = 0.0f;
		bool cut = true;
		glm::vec3 eyeSmooth{ 0.0f };
		// Content handles.
		std::vector<Engine::MeshRendererPart> road;
		std::vector<Engine::MeshRendererPart> ground;
		std::vector<Engine::MeshRendererPart> kerb;
		std::vector<Engine::MeshRendererPart> lamp;
		std::vector<Engine::MeshRendererPart> lampHead;
		std::vector<Engine::MeshRendererPart> gantry;
		std::array<MeshHandle, ReelStreet::HouseStyles * ReelStreet::MostStoreys> houses{};
		std::uint32_t facadeDay = 0;
		std::uint32_t facadeNight = 0;
	};

} // namespace TakedownRush

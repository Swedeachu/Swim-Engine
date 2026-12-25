#pragma once

#include "City/ManCatCity.h"
#include "City/ManCatLook.h"

#include "Engine/Runtime/GameGraphics.h"
#include "Engine/Systems/Reflection/TypeRegistry.h"
#include "Engine/Systems/SceneFile/SceneBuilder.h"
#include "Engine/Systems/SceneFile/SceneDocument.h"

#include <memory>
#include <optional>
#include <string>
#include <vector>

// The city as a scene of the project (Scenes/PortFeline.swimscene): one entity with the component
// Port Feline, a model for each block with its lights, fires, solid boxes and perches under it, an
// entity for each fight with its chairs, where the cat begins, and the settings Storm, Hero Moves
// and Fight Rules. Play starts the night there. Everything else somebody puts in stands there in
// the game too.
namespace ManCat
{

	struct HeroMoves
	{
		float JogSpeed = 5.4f;
		float SprintSpeed = 10.5f;
		float JumpSpeed = 7.4f;
		float Gravity = 22.0f;
		float ReelSpeed = 26.0f;
		float GlideSpeed = 13.0f;
		float DiveTopSpeed = 36.0f;

		bool operator==(const HeroMoves&) const = default;
	};

	struct FightRules
	{
		int Lives = 9;
		float Health = 100.0f;
		float HealthBack = 9.0f; // A second, away from fights.
		float ThugHealth = 4.0f; // In plain blows.
		float BatThugHealth = 5.0f;
		float NinjaHealth = 6.0f;
		float ThugWindup = 0.75f; // Seconds between showing an attack and landing it.
		float BatThugWindup = 0.85f;
		float NinjaWindup = 0.5f;
		float ThugDamage = 10.0f;
		float BatThugDamage = 18.0f;
		float NinjaDamage = 14.0f;
		float ChairDamage = 16.0f;
		int TakedownCost = 5; // Hits of a combo.
		int CaterangStormCost = 8;
		int WhirlCost = 6;
		int NineLivesCost = 12;
		int GelCharges = 3;

		bool operator==(const FightRules&) const = default;
	};

	// What the scene says, as the game uses it.
	struct Level
	{
		StormSettings Storm;
		HeroMoves Moves;
		FightRules Rules;
		std::vector<Arena> Arenas;
		std::vector<Box> Solids;	// The static boxes.
		std::vector<Perch> Perches; // The stone cats.
		float Barrier = 420.0f;
		std::optional<Perch> Start; // Else a stone cat over the square.
	};

	void RegisterCityTypes(Engine::TypeRegistry& types);

	// Whether the scene is a city.
	bool HasCity(const Engine::SceneDocument& document);

	// What of the scene stands in the game: scenery, and what is solid.
	bool IsCityRecord(const Engine::EntityRecord& record);

	Level ReadLevel(const Engine::TypeRegistry& types, const Engine::SceneDocument& document);

	// Main thread. Reads the scene again: what was played from the editor, else the project's file.
	void LoadLevel(Engine::Scene& scene);

	const Level& GetLevel();

	// The scene it was read from (null before that).
	std::shared_ptr<const Engine::SceneDocument> GetLevelScene();

	// The scene that is played, as it is in the editor, saved or not. Null: the file again.
	void SetPlayedCity(std::shared_ptr<const Engine::SceneDocument> document);

	// 1 the takedown, 2 the storm, 3 the whirl, 4 the nine lives.
	int GetSpecialCost(int which);

	// The city as the game reckons with it.
	std::shared_ptr<const CityData> MakeLevelCity(const Level& level);

	class CityPreview : public Engine::SceneBuilder
	{

	  public:

		explicit CityPreview(const Engine::TypeContext& context) : scene(context.Target) {}

		void Update(const Engine::SceneDocument& document, std::uint64_t revision, double dt) override;

		void Leave() override;

		std::vector<std::string> GetProblems() const override { return problems; }

		std::optional<float> GetGround(float x, float z) const override;

	  private:

		void Read(const Engine::SceneDocument& document);

		void TakeAway(std::vector<entt::entity>& entities);

		void ShowFights();

		Engine::Scene& scene;
		Engine::GameGraphics::Look look{ GraphicsSettings() };
		NightCity night;
		std::uint64_t readRevision = ~0ull;
		std::optional<Level> wanted;
		std::shared_ptr<const CityData> city; // As shown.
		std::vector<entt::entity> fights; // Their rings and chairs.
		std::vector<std::string> problems;
		bool entered = false;
		bool fightsChanged = false;

	};

	// When the city's scene is played.
	class CityPlay : public Engine::SceneBuilder
	{

	  public:

		explicit CityPlay(const Engine::TypeContext& context) : scene(context.Target) {}

		void Update(const Engine::SceneDocument& document, std::uint64_t revision, double dt) override;

	  private:

		Engine::Scene& scene;
		bool started = false;

	};

} // namespace ManCat

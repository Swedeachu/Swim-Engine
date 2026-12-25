#pragma once

#include "Art/GoalNets.h"
#include "Art/GroundParts.h"
#include "Art/MatchLook.h"
#include "Art/Stadium.h"
#include "Sim/Rules.h"
#include "StrikersGraphics.h"

#include "Engine/Runtime/GameGraphics.h"
#include "Engine/Systems/Reflection/TypeRegistry.h"
#include "Engine/Systems/SceneFile/SceneBuilder.h"
#include "Engine/Systems/SceneFile/SceneInsert.h"

#include <chrono>
#include <memory>
#include <optional>
#include <string>
#include <vector>

// The five grounds as scenes of the project. A scene has one entity with a Street Ground, which says
// which ground, for how many players and for whom, and the setting Match Weather. What stands round
// the pitch is a prefab beside it (Tools/Bake makes it), whose parts can be moved,
// replaced and added to like any others; the pitch and the people are laid by the game as it is
// shown. Play starts a match there. All of the scene stands there in every match on that ground.
namespace SuperStrikers
{

	struct StreetGround
	{
		StadiumId Ground = StadiumId::Scrapyard;
		int Players = 5; // A side, the keeper too.
		int PitchSize = 100;
		bool Walls = true;
		int Home = 0;
		int Away = 2;
		int Minutes = 4;

		bool operator==(const StreetGround&) const = default;
	};

	void RegisterGroundTypes(Engine::TypeRegistry& types);

	class GroundPreview : public Engine::SceneBuilder
	{

	  public:

		explicit GroundPreview(const Engine::TypeContext& context);

		void Update(const Engine::SceneDocument& document, std::uint64_t revision, double dt) override;

		void Leave() override;

		std::string GetStatus() const override;

		std::vector<std::string> GetProblems() const override;

		std::optional<float> GetGround(float x, float z) const override;

	  private:

		void TakeAway();

		Engine::Scene& scene;
		Engine::SceneContent* content;
		Engine::GameGraphics::Look look{ GraphicsSettings() };
		std::uint64_t readRevision = ~0ull;
		std::optional<StreetGround> wanted;
		std::optional<StreetGround> shown; // Also while it is being put there.
		std::uint64_t clubs = 0;		   // Their version as wanted,
		std::uint64_t builtFor = 0;		   // and in what is shown.
		Weather weather;
		Stadium stadium;
		MatchLook light;
		GoalNets nets;
		Pitch pitch;
		MatchSnapshot snapshot;
		bool misfits = false; // Its parts were baked round a pitch of another size.
		bool standing = false;
		bool entered = false;
		std::chrono::steady_clock::time_point changed;
		std::chrono::steady_clock::time_point filesRead;

	};

	// When a ground's scene is played: a match there, against the computer.
	class GroundMatch : public Engine::SceneBuilder
	{

	  public:

		explicit GroundMatch(const Engine::TypeContext& context);

		void Update(const Engine::SceneDocument& document, std::uint64_t revision, double dt) override;

	  private:

		Engine::Scene& scene;
		bool started = false;

	};

	// The scene a ground was last played with: it may not be saved.
	void SetGroundScene(int stadium, std::shared_ptr<const Engine::SceneDocument> document);

	void ForgetGroundScenes();

	// That, or the scene in the project's files. Null when there is none.
	std::shared_ptr<const Engine::SceneDocument> ReadGroundScene(int stadium);

	// The pitch a ground's scene asks for.
	Pitch GetScenePitch(const Engine::SceneDocument& document);

	// The pitch that a size of ground is baked round: the smallest is its scene's.
	Pitch GetBakedPitch(int stadium, GroundSize size);

	GroundSize GetNearestSize(int stadium, const Pitch& pitch);

	// A ground's scene for a match on a pitch of any size: what is round it comes from whichever of the
	// three sizes that are baked is nearest, and stands further out or in.
	Engine::SceneDocument LayGround(int stadium, const Pitch& pitch);

	// How a part that stands `at` makes room for another pitch than it was put round.
	glm::vec3 MakeRoom(const GroundFrame& built, const Pitch& pitch, const glm::vec3& at);

	// What of it a match wants: everything seen or heard, and what brings that to life.
	bool IsGroundRecord(const Engine::EntityRecord& record);

	// What such a file may hold: the engine's kinds of components and the game's.
	const Engine::TypeRegistry& GetGroundTypes();

} // namespace SuperStrikers

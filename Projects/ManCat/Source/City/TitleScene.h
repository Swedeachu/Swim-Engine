#pragma once

#include "City/ManCatCity.h"
#include "City/ManCatLook.h"

#include "Engine/Runtime/GameGraphics.h"
#include "Engine/Systems/Reflection/TypeRegistry.h"
#include "Engine/Systems/SceneFile/SceneBuilder.h"
#include "Engine/Systems/SceneFile/SceneInsert.h"

#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

// The title screen as a scene of the project (Scenes/Title.swimscene): the places in the city
// where its frozen moments happen. The city itself is Scenes/PortFeline.swimscene, in the editor too.
namespace ManCat
{

	enum class TitlePlace : std::uint8_t
	{
		Roof,	// On a stone cat over the square.
		Street, // Mid-brawl.
		Wall,	// Hanging off a tower on the grapnel line.
		Sky,	// High over the streets.
		Hook,	// Where that line is caught.
	};

	inline constexpr std::size_t TitlePlaceCount = 5;

	using TitlePlaces = std::array<std::optional<Perch>, TitlePlaceCount>;

	void RegisterTitleTypes(Engine::TypeRegistry& types);

	TitlePlaces ReadTitlePlaces(const Engine::TypeRegistry& types, const Engine::SceneDocument& document);

	// Of the scene as last played from the editor, else of the project's file.
	TitlePlaces GetTitlePlaces(Engine::Scene& scene);

	void SetPlayedTitle(std::shared_ptr<const Engine::SceneDocument> document);

	// While it is edited: the city round the places, in its storm, and Man Cat on his roof.
	class TitlePreview : public Engine::SceneBuilder
	{

	  public:

		explicit TitlePreview(const Engine::TypeContext& context) : scene(context.Target) {}

		void Update(const Engine::SceneDocument& document, std::uint64_t revision, double dt) override;

		void Leave() override;

		std::string GetStatus() const override;

		std::vector<std::string> GetProblems() const override { return problems; }

	  private:

		void Enter();

		void ShowHero(const Perch& at);

		void TakeHeroAway();

		Engine::Scene& scene;
		Engine::GameGraphics::Look look{ GraphicsSettings() };
		NightCity night;
		StormSettings storm;
		Engine::SceneInsert props;
		TitlePlaces places;
		std::vector<entt::entity> hero;
		std::vector<std::string> problems;
		std::uint64_t readRevision = ~0ull;
		bool entered = false;
		bool failed = false;

	};

	// Played: the title screen has the places as they are now.
	class TitlePlay : public Engine::SceneBuilder
	{

	  public:

		explicit TitlePlay(const Engine::TypeContext& context) : scene(context.Target) {}

		void Update(const Engine::SceneDocument& document, std::uint64_t revision, double dt) override;

	  private:

		Engine::Scene& scene;
		bool kept = false;

	};

} // namespace ManCat

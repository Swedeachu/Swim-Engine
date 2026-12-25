#pragma once

#include "Chambers/PortalArt.h"

#include "Engine/Systems/Reflection/TypeRegistry.h"
#include "Engine/Systems/Scene/SceneLoader.h"
#include "Engine/Systems/SceneFile/SceneBuilder.h"

#include <entt/entt.hpp>

#include <array>
#include <cstdint>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace Engine
{
	class MurkSurfaces;
}

namespace Portals
{

	// While a chamber is edited: its parts look as they do in the game, and its water is there.
	class ChamberPreview : public Engine::SceneBuilder
	{

	  public:

		explicit ChamberPreview(const Engine::TypeContext& context);

		void Update(const Engine::SceneDocument& document, std::uint64_t revision, double dt) override;

		void Leave() override;

		std::vector<std::string> GetProblems() const override { return problems; }

	  private:

		// A cube that is shown as a part.
		struct Shown
		{
			Part Is;
			std::string Mesh; // Registered for it ("" while it is still being changed).
			double Since = 0.0;
			bool Seen = false;
		};

		void ShowParts();

		void ShowWater(double dt);

		void Forget(Shown& shown);

		Engine::Scene& scene;
		std::unordered_map<entt::entity, Shown> parts;
		std::unordered_map<std::string, int> meshes; // How many parts use each.
		std::shared_ptr<Engine::MurkSurfaces> water;
		std::vector<std::string> problems;
		std::uint64_t checked = ~0ull;
		double time = 0.0;

	};

	// When such a scene is played: hands it to the C++ scene that plays it.
	class ChamberPlay : public Engine::SceneBuilder
	{

	  public:

		explicit ChamberPlay(const Engine::TypeContext& context) : scene(context.Target) {}

		void Update(const Engine::SceneDocument& document, std::uint64_t revision, double dt) override;

	  private:

		Engine::Scene& scene;
		bool started = false;

	};

} // namespace Portals

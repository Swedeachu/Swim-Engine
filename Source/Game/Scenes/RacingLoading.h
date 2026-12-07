#pragma once

#include "Engine/Systems/Scene/Scene.h"
#include "Engine/Systems/Scene/SceneLook.h"
#include "Engine/Systems/UI/UiDocument.h"
#include "Game/Racing/RaceInput.h"
#include "Game/Racing/Showreel.h"
#include "Game/Racing/Track.h"

#include <future>
#include <memory>
#include <random>
#include <string>
#include <vector>

namespace Game
{

	// Between the menu and a race: the reel plays (a car flat out through traffic, the camera
	// cutting between setups) under a band with a driving tip and a hazard-striped loading
	// bar, while the track is generated on another thread. Then on to RacingRace.
	class RacingLoading : public Engine::Scene
	{

	  public:

		using Engine::Scene::Scene;

		int Init() override;

		void Update(double dt) override;

		int Exit() override;

	  private:

		void BuildUi();

		void ShowTip(int index);

		void Art(Swim::UI::UiNodeId node, float repeat);

		Engine::SceneLook look;
		Racing::RaceInput input;
		Racing::Showreel reel;
		std::future<std::unique_ptr<Racing::Track>> building;
		std::shared_ptr<Swim::UI::UiDocument> document;
		Swim::UI::UiNodeId fill{};
		Swim::UI::UiNodeId tipTitle{};
		Swim::UI::UiNodeId tipText{};
		Swim::UI::UiNodeId status{};
		std::vector<std::pair<Swim::UI::UiNodeId, float>> pendingArt;
		std::uint32_t hazardIndex = 0;
		std::uint32_t artSampler = 0;
		std::mt19937 random{ 3u };
		int tip = 0;
		float time = 0.0f;
		float tipTime = 0.0f;
		float shown = 0.0f; // The bar as drawn.
		bool ready = false;
		bool leaving = false;
	};

} // namespace Game

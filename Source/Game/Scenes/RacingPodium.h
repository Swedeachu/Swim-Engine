#pragma once

#include "Engine/Systems/Audio/AudioSystem.h"
#include "Engine/Systems/Scene/Scene.h"
#include "Game/GameGraphics.h"
#include "Game/Racing/PreparedTrack.h"
#include "Game/Racing/RaceFx.h"
#include "Game/Racing/RaceInput.h"
#include "Game/Racing/RaceLook.h"
#include "Game/Racing/ShowCar.h"

#include <array>
#include <memory>
#include <random>

namespace Swim::UI
{
	class UiDocument;
} // namespace Swim::UI

namespace Game
{

	// After an event: the top three cars on a podium at the start line of the course they
	// raced on, the trophy, the crowd and fireworks, the camera circling; then back to the racing menu.
	class RacingPodium : public Engine::Scene
	{

	  public:

		using Engine::Scene::Scene;

		int Init() override;

		void Update(double dt) override;

		int Exit() override;

	  private:

		void BuildStage();

		void BuildBanner();

		Graphics::Look look{ Graphics::Game::Racing };
		std::unique_ptr<Racing::Course> course;
		Racing::RaceLook raceLook;
		glm::vec3 at{ 0.0f }; // The podium on the course.
		glm::quat turn{ 1.0f, 0.0f, 0.0f, 0.0f };
		Racing::RaceFx fx;
		Racing::RaceInput input;
		std::array<Racing::ShowCar, 3> cars;
		std::shared_ptr<Swim::UI::UiDocument> document;
		Engine::VoiceHandle crowd{};
		float time = 0.0f;
		float nextFirework = 1.0f;
		int shownFor = 0; // Frames.
		bool leaving = false;
		std::mt19937 random{ 9u };
	};

} // namespace Game

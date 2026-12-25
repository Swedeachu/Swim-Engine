#pragma once

#include "Engine/Systems/Audio/AudioSystem.h"
#include "Engine/Systems/Scene/Scene.h"
#include "Engine/Runtime/GameGraphics.h"
#include "Engine/Runtime/UiPage.h"
#include "Racing/RaceCommands.h"
#include "Racing/CourseProps.h"
#include "Racing/PreparedTrack.h"
#include "Racing/RaceFx.h"
#include "Racing/RaceInput.h"
#include "Racing/RaceLook.h"
#include "Racing/ShowCar.h"

#include <array>
#include <memory>
#include <random>

namespace TakedownRush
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

		Engine::GameGraphics::Look look{ TakedownRush::GraphicsSettings() };
		std::unique_ptr<TakedownRush::Course> course;
		TakedownRush::CourseProps props;
		TakedownRush::RaceLook raceLook;
		glm::vec3 at{ 0.0f }; // The podium on the course.
		glm::quat turn{ 1.0f, 0.0f, 0.0f, 0.0f };
		TakedownRush::RaceFx fx;
		TakedownRush::RaceInput input;
		std::array<TakedownRush::ShowCar, 3> cars;
		std::unique_ptr<Engine::UiPage> banner;
		Engine::VoiceHandle crowd{};
		float time = 0.0f;
		float nextFirework = 1.0f;
		int shownFor = 0; // Frames.
		bool leaving = false;
		std::mt19937 random{ 9u };
	};

} // namespace TakedownRush

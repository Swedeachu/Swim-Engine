#pragma once

#include "Engine/Systems/Scene/Scene.h"
#include "Engine/Runtime/GameGraphics.h"
#include "Racing/RaceCommands.h"
#include "Racing/RaceFx.h"
#include "Racing/CourseProps.h"
#include "Racing/PreparedTrack.h"
#include "Racing/RaceLook.h"

#include <glm/glm.hpp>

#include <memory>
#include <string>
#include <vector>

namespace TakedownRush
{

	// A course without a race on it, to look at while it is being built: the racing_tour command
	// photographs it from a fixed set of places, racing_view from one.
	class RacingTour : public Engine::Scene
	{

	  public:

		struct View
		{
			std::string Name;
			glm::vec3 Eye{ 0.0f };
			glm::vec3 Target{ 0.0f };
			float Fov = 65.0f;
			int Stunt = -1; // A stunt's show, held...
			float Clock = 0.0f; // ...at this moment of it.
		};

		// What the next tour does. Folder empty: only the first view is shown, until told otherwise.
		struct Request
		{
			int Track = 0;
			std::string Folder;
			std::string Set = "all"; // all, road, air, shortcuts, or "at <metres> <height> <yaw> <pitch>".
			bool Quit = false;
		};

		static Request& Next();

		using Engine::Scene::Scene;

		int Init() override;

		void Update(double dt) override;

		int Exit() override;

	  private:

		std::vector<View> views;
		std::unique_ptr<TakedownRush::Course> course;
		TakedownRush::CourseProps props;
		TakedownRush::RaceLook raceLook;
		Engine::GameGraphics::Look look{ TakedownRush::GraphicsSettings() };
		std::size_t shown = 0;
		int settled = 0; // Frames since the camera moved.
		std::size_t playingView = ~std::size_t{ 0 };
		float playing = 0.0f; // Where the show of the current view is.
		TakedownRush::RaceFx fx;
		float age = 0.0f; // Seconds since the scene came up.
		bool done = false;
	};

} // namespace TakedownRush

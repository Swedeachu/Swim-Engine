#pragma once

#include "Engine/Systems/Scene/Scene.h"
#include "Engine/Runtime/GameGraphics.h"
#include "Racing/CourseProps.h"
#include "Racing/GarageScene.h"
#include "Racing/RaceCommands.h"
#include "Racing/RaceInput.h"
#include "Racing/RaceUi.h"
#include "Racing/ShowCar.h"
#include "Racing/Showreel.h"

#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace TakedownRush
{

	// Takedown Rush's front end, driven by keyboard or gamepad: pick the event, the track (with
	// its map), the car (paint and stat sliders on a turntable), the event settings, and the
	// options (units, the music folder). Starts RacingRace with TakedownRush::CurrentSession().
	class RacingMenu : public Engine::Scene
	{

	  public:

		using Engine::Scene::Scene;

		int Init() override;

		void Update(double dt) override;

		int Exit() override;

	  private:

		enum class Page
		{
			Main,
			Cup,
			Graphics,
			Track,
			Car,
			Event,
			Options,
			Audio,
			Count
		};

		struct Row
		{
			std::string Label;
			std::string Value;
			std::function<void(int)> Adjust; // Left / right.
			std::function<void()> Activate;	 // Confirm.
			float Bar = -1.0f;				 // 0..10: a stat slider.
			bool Header = false;			 // Not selectable.
		};


		void BuildUi();

		// Says what is on the page that is up, again whenever something changed.
		void Refresh();

		std::vector<Row> MakeRows();

		void Go(Page next);

		void Back();

		// Changes what is on the screen, with a swipe.
		void Turn(std::function<void()> change);

		void ShowCarModel();

		void ShowTrack();

		void StartRace();

		void WarmCourse();

		// The garage set (lamps, the turntable camera, its own picture) on the car page; the
		// reel everywhere else.
		void ShowGarage(bool on);

		void SetAttract(bool on);

		void BeginFolderEdit();

		void EndFolderEdit(bool apply);

		Engine::GameGraphics::Look look{ TakedownRush::GraphicsSettings() };
		TakedownRush::RaceInput input;
		TakedownRush::ShowCar car;
		TakedownRush::Showreel reel;
		bool garage = false;
		TakedownRush::CourseProps furniture; // The garage, from Scenes/Menu.swimscene.
		TakedownRush::GarageStage stage;
		float cardOpacity = 0.0f; // The loading card, until the reel is ready.
		float cardTime = 0.0f;
		bool mapPending = false; // The track is shown without its map.
		bool attract = false; // The title screen: "press start" over the reel.
		std::unique_ptr<Engine::UiPage> screen; // Assets/Ui/Menu.swimprefab, and the others beside it.
		std::unique_ptr<Engine::UiPage> title;
		std::unique_ptr<Engine::UiPage> folder; // While the music folder is typed.
		RowList list;
		Swim::UI::UiNodeId mapDots{};
		int mapShown = -1; // The course they are of.
		std::vector<Row> rows;
		Page page = Page::Main;
		int selected[static_cast<int>(Page::Count)]{};
		int shownCarType = -1;
		TakedownRush::CarLook shownLook;
		float time = 0.0f;
		float spin = 0.0f;
		bool leaving = false;
		bool turning = false; // The page that comes is not up yet.
		bool toRace = false; // Leaving for one, as soon as its loading screen can be shown.
		int shownFor = 0;	 // Frames.
	};

} // namespace TakedownRush

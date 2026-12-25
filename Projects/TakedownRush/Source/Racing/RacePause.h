#pragma once

#include "Engine/Runtime/ThemedPause.h"
#include "Racing/RaceInput.h"
#include "Racing/RaceUi.h"

#include <functional>
#include <memory>
#include <string>
#include <vector>

// The pause screen of a race, Assets/Ui/Pause.swimprefab: pages of rows (the engine's PausePage), and
// beside them what the picked one does. Up and down pick a row, left and right change its value or
// the page, Q E / LB RB the page, Enter / A presses, Escape / B / Start goes back to the race.
namespace TakedownRush
{

	class RacePause
	{

	  public:

		// `event`: the line under the title.
		void Build(Engine::Scene& scene, const std::string& event, std::vector<Engine::PausePage> list);

		// Once a frame. True while it is up (and for the frame it closes): the race ignores the input.
		bool Update(Engine::Scene& scene, const RaceInput& input, float dt);

		void Show(Engine::Scene& scene, int page = 0, int row = 0);

		void Close(Engine::Scene& scene);

		// For another scene: OnLeave, then the pause ends and the console command runs.
		void Leave(Engine::Scene& scene, const std::string& command);

		void Reset();

		std::function<void(bool press)> OnSound; // Each move and change, and each press (true).
		std::function<void(std::function<void()> go)> OnLeave; // Calls `go` when nothing of the screen is seen.

	  private:

		void Hide(Engine::Scene& scene);

		void Select(int page, int row, bool sound);

		void Change(int direction);

		void SetValue(Engine::PauseRow& data, float value);

		void Activate();

		// Says what is in the rows, again every frame: values change by themselves.
		void Refresh(bool gamepad);

		void ListenToSlider(Engine::UiView& view, const std::string& kind, std::size_t index);

		std::unique_ptr<Engine::UiPage> screen;
		std::vector<Engine::PausePage> pages;
		RowList list;
		Engine::EscapeKey escape;
		std::vector<Swim::UI::UiNodeId> tabs; // Those that are listened to.
		std::vector<Swim::UI::UiNodeId> tracks;
		int page = 0;
		int row = 0;
		int clickedTab = -1;
		int clickedStep = 0;	   // The arrows of a slider: -1 or 1.
		float clickedShare = -1.0f; // Where on a slider's track.
		bool open = false;
		bool pausedHere = false;
		bool seenPaused = false;
		bool left = false;

	};

} // namespace TakedownRush

#pragma once

#include "Engine/Runtime/ThemedPause.h"
#include "Engine/Runtime/UiPage.h"

#include <array>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace Engine
{
	class Scene;
} // namespace Engine

// Man Cat's pause screen (Assets/Ui/Pause.swimprefab) and the title screen's settings
// (Assets/Ui/Settings.swimprefab): pages of rows, and what the picked one does.
namespace ManCat
{

	struct Settings
	{
		float Look = 0.5f;	  // 0 .. 1: mouse and stick speed, 0.5 the default.
		float Shake = 1.0f;	  // Camera shake.
		float Effects = 1.0f; // Zooms, flashes, chromatic kicks on hits.
		bool InvertY = false;
		bool SlowMotion = true; // Finishers and big hits slow time.

		float LookScale() const { return 0.3f + Look * 1.4f; }
	};

	// Kept for the run (both the title screen and the game read it).
	Settings& GetSettings();

	// Up and down pick a row, left and right change its value or the page, Q E / LB RB the page,
	// Enter / A presses, Escape / B / Start goes back.
	class PauseScreen
	{

	  public:

		// `pauses`: the game stands still while it is up.
		void Build(Engine::Scene& scene, const std::string& prefab, std::vector<Engine::PausePage> list, bool pauses);

		// Once a frame. True while it is up (and for the frame it closes): the scene ignores its own
		// input then. Escape opens it unless `escapeOpens` is false.
		bool Update(Engine::Scene& scene, float dt, bool escapeOpens = true);

		void Show(Engine::Scene& scene, int page = 0, int row = 0);

		void Close(Engine::Scene& scene);

		// For another scene: the pause ends and the console command runs.
		void Leave(Engine::Scene& scene, const std::string& command);

		void Reset(); // Before the scene goes.

		bool IsOpen() const { return open; }

		std::function<void(bool press)> OnSound; // Each move and change, and each press (true).
		std::function<void(int page, int row)> OnHighlight;

	  private:

		void Select(int page, int row, bool sound);

		void Change(int direction);

		void SetValue(Engine::PauseRow& data, float value);

		void Activate();

		void Refresh(); // Every frame: values change by themselves.

		void Listen(Engine::UiView& view, const std::string& kind, std::size_t index);

		Engine::PauseRow* Picked();

		std::unique_ptr<Engine::UiPage> screen;
		std::vector<Engine::PausePage> pages;
		Engine::EscapeKey escape;
		std::vector<Swim::UI::UiNodeId> heard; // Those that are listened to.
		int page = 0;
		int row = 0;
		// What the pointer did since the last frame.
		int overRow = -1;
		int clickedRow = -1;
		int clickedTab = -1;
		int clickedStep = 0;		// The arrows of a slider: -1 or 1.
		float clickedShare = -1.0f; // Where on a slider's track.
		std::array<bool, 9> padWas{};
		int held = 0; // The direction held, and when it counts again.
		float repeat = 0.0f;
		bool gamepad = false;
		bool pausing = true;
		bool open = false;
		bool pausedHere = false;
		bool seenPaused = false;

	};

	// CONTROLS, GRAPHICS, AUDIO and GAMEPLAY.
	std::vector<Engine::PausePage> MakeSettingsPages(Engine::Scene& scene);

} // namespace ManCat

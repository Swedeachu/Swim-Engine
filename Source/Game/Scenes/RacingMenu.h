#pragma once

#include "Engine/Systems/Scene/Scene.h"
#include "Engine/Systems/Scene/SceneLook.h"
#include "Engine/Systems/UI/UiDocument.h"
#include "Game/Racing/RaceInput.h"
#include "Game/Racing/ShowCar.h"
#include "Game/Racing/Showreel.h"

#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace Game
{

	// Takedown Rush's front end, driven by keyboard or gamepad: pick the event, the track (with
	// its map), the car (paint and stat sliders on a turntable), the event settings, and the
	// options (units, the music folder). Starts RacingRace with Racing::CurrentSession().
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
			Track,
			Car,
			Event,
			Options,
			Audio,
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

		void BuildGarage();

		void BuildUi();

		void Rebuild();

		std::vector<Row> MakeRows();

		void Go(Page next);

		// Puts the hazard or grunge texture on a node (now, or once it is resident). `repeat`:
		// how many times the hazard stripes repeat across it (they keep their 4:1 shape).
		void Art(Swim::UI::UiNodeId node, bool hazard, float repeat = 1.0f);

		void Back();

		void ShowCarModel();

		void BuildTrackPanel(Swim::UI::UiNodeId parent);

		void StartRace();

		// The garage set (lamps, the turntable camera, its own picture) on the car page; the
		// reel everywhere else.
		void ShowGarage(bool on);

		void SetAttract(bool on);

		void BeginFolderEdit();

		void EndFolderEdit(bool apply);

		Engine::SceneLook look;
		Racing::RaceInput input;
		Racing::ShowCar car;
		Racing::Showreel reel;
		Swim::UI::UiNodeId attractNode{};
		Swim::UI::UiNodeId pressStart{};
		Swim::UI::UiNodeId hintNode{};
		bool garage = false;
		bool attract = false; // The title screen: "press start" over the reel.
		std::shared_ptr<Swim::UI::UiDocument> document;
		std::shared_ptr<Swim::UI::UiDocument> fieldDocument;
		Swim::UI::UiNodeId root{};
		Swim::UI::UiNodeId side{};
		Swim::UI::UiNodeId content{};
		Swim::UI::UiNodeId trackPanel{};
		Swim::UI::UiNodeId songLabel{};
		Swim::UI::UiNodeId fieldPanel{};
		Swim::UI::UiNodeId field{};
		std::vector<Row> rows;
		std::vector<Swim::UI::UiNodeId> rowNodes;
		Page page = Page::Main;
		int selected[6]{};
		int shownCarType = -1;
		int shownPaint = -1;
		float time = 0.0f;
		float spin = 0.0f;
		bool editingFolder = false;
		bool leaving = false;
		struct PendingArt
		{
			Swim::UI::UiNodeId Node;
			bool Hazard = false;
			float Repeat = 1.0f;
		};

		std::vector<PendingArt> pendingArt;
		std::uint32_t hazardIndex = 0;
		std::uint32_t grungeIndex = 0;
		std::uint32_t artSampler = 0;
		int hoverRow = -1; // Row the mouse moved onto (handled in Update).
		int clickRow = -1; // Row the mouse clicked.
	};

} // namespace Game

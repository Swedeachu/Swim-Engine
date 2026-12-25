#pragma once

#include "Engine/Jobs/BackgroundTask.h"
#include "Engine/Systems/Scene/Scene.h"
#include "GroundScene.h"
#include "StrikersGraphics.h"
#include "Art/Cast.h"
#include "Art/GoalNets.h"
#include "Art/MatchLook.h"
#include "Art/Stadium.h"
#include "Play/ArenaCoach.h"
#include "Play/MatchCamera.h"
#include "Play/MatchFeel.h"
#include "Play/MatchFx.h"
#include "Play/PitchThings.h"
#include "Sim/MatchDay.h"
#include "StrikersAudio.h"
#include "StrikersInput.h"
#include "Ui/StrikersHud.h"
#include "Ui/StrikersPause.h"

#include <deque>
#include <functional>
#include <memory>
#include <optional>

namespace SuperStrikers
{

	// Super Strikers: a match as the menus set it up in SuperStrikers::CurrentSession(), played, coached
	// or watched, with its replays; the arena's training; and for a round of a cup all the matches
	// of it at once, any of which can be switched to. The ground and the players are made on helper
	// threads behind the fight poster and put into the scene a little every frame.
	class StrikersMatch : public Engine::Scene
	{

	  public:

		using Engine::Scene::Scene;

		int Init() override;

		void Update(double dt) override;

		int Exit() override;

	  private:

		enum class Stage : std::uint8_t
		{
			Making, // On the helper threads, and up to the GPU.
			Ground, // Into the scene.
			People,
			Settle, // Shadows and probes catch up, unseen.
			Leaving, // The poster swipes away.
			Playing,
		};

		void SetUp();
		void Load(float realDt);
		void MakeReady();	  // Asks for the ground and the players of `next`.
		bool IsMade();
		bool PutGround(double seconds);
		void PutPeople();
		void TakeAway();
		void Reveal();

		// The match goes on by `seconds` of its own time.
		void Play(float seconds, bool person);
		void Handle(const SuperStrikers::MatchEvent& event);
		float Pace(float realDt);

		void Goals(float realDt);
		void Stoppages();
		void SkipDead();
		void Through(std::function<void()> then); // Behind a wipe, so that nothing jumps.
		void StartReplay(bool last);
		void StartFoulReplay();
		void BeginReplay();
		void EndReplay();

		// The round's other matches.
		void Channels(float realDt);
		void SwitchTo(int channel);
		void Swap();

		void FullTime(float realDt);
		void Finish();
		void KeepResult(const SuperStrikers::Match& match);

		void Draw(float dt, float realDt, bool paused);
		void DrawHud(const SuperStrikers::MatchSnapshot& view, float realDt, bool paused);
		void Lens(float realDt);
		void BuildPause();
		void Restart();
		bool Live() const; // Somebody plays at this moment.
		void HoldPointer(bool hold);
		void Leave(const std::string& command);
		void Log(const SuperStrikers::MatchEvent& event) const;

		SuperStrikers::Match& Game() { return *day->LiveMatch(); }

		int Person() const; // The side played or coached, on the channel shown; else -1.

		Engine::GameGraphics::Look look{ SuperStrikers::GraphicsSettings() };
		Stage stage = Stage::Making;
		SuperStrikers::MatchSetup next; // What is being made ready.
		Swim::Jobs::BackgroundTask<bool> nettings;
		float loadTime = 0.0f;
		int settle = 0;
		int shownFor = 0;
		int arriving = 0;
		bool started = false;
		bool leaving = false;
		bool drawn = false; // There is a renderer.
		bool pointerHeld = false; // In the window, unseen: a click must not land beside it.

		std::unique_ptr<SuperStrikers::MatchDay> day;
		int own = 0;	 // The channel this scene was opened for.
		int wanted = -1; // The one being made ready.
		bool swapping = false;
		float overFor = 0.0f;
		bool overSkipped = false;
		bool finishing = false;
		bool wandering = false; // Own match over, looking at the others.

		SuperStrikers::MatchSnapshot before;
		SuperStrikers::MatchSnapshot now;
		SuperStrikers::MatchSnapshot shown;
		float owed = 0.0f;
		bool cut = true;
		float hitStop = 0.0f;
		float pace = 1.0f;
		float flightSlow = 0.0f;

		SuperStrikers::MatchReel reel;
		std::deque<SuperStrikers::MatchEvent> past; // As long as the reel.
		SuperStrikers::ReplayDirector replay;
		double replayTick = 0.0;
		std::optional<SuperStrikers::Highlight> goal; // To be shown again.
		std::optional<SuperStrikers::MatchEvent> strike; // The last shot.
		std::optional<SuperStrikers::Highlight> foul; // The last one,
		SuperStrikers::CardColor foulCard = SuperStrikers::CardColor::None; // what it brought,
		float foulWeight = 0.0f;
		float cardSince = -1.0f; // and when, by the stoppage's clock; -1 nothing yet.
		bool foulAgain = false; // It is what the replay shows.
		float goalFor = 0.0f;
		float whip = 0.0f; // Blur between the picture and a replay.
		bool replayAsked = false;

		SuperStrikers::ArenaCoach coach;
		bool arena = false;

		SuperStrikers::StrikersInput input;
		SuperStrikers::MatchCamera camera;
		SuperStrikers::MatchFeel feel;
		SuperStrikers::MatchWeight weight;
		SuperStrikers::View picture;
		SuperStrikers::Stadium stadium;
		SuperStrikers::MatchLook light;
		SuperStrikers::GoalNets nets;
		SuperStrikers::PlayerFigures people;
		SuperStrikers::BallFigure ball;
		SuperStrikers::PitchThings things;
		SuperStrikers::MatchFx fx;
		SuperStrikers::StrikersAudio audio;
		SuperStrikers::StrikersMusic music;
		SuperStrikers::StrikersHud hud;
		SuperStrikers::StrikersPause pause;
	};

} // namespace SuperStrikers

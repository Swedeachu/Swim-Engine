#pragma once

#include "Engine/Jobs/LoadTimer.h"
#include "Engine/Runtime/GameGraphics.h"

#include <chrono>
#include <cstdint>
#include <optional>
#include <string>
#include <utility>

namespace Swim::Commands
{
	class CommandRegistry;
} // namespace Swim::Commands

// Takedown Rush's console commands and variables (registered before --exec runs):
//
//   racing_race [track 0-9] [race|roadrage|eliminator] [autopilot 0/1] [opponents] [traffic 0-2]
//       Starts an event straight away (test runs: --exec "racing_race 3 roadrage 1").
//   racing_chain 1      Autopilot runs go on to the next track and mode after the podium.
//   racing_log 0..2     Race reports on stdout (1: events and results, 2: also every 10 s).
//   racing_press <button>, racing_callout <size> <text>   A menu button, a line in the race (test runs).
//   racing_music_folder <path>   Where the music is streamed from (saved).
//   racing_next_song    Skips to the next song.
//   racing_look 0..2    The picture: PS2/PS3 console, soft TV, blocky pixels (saved).
//   racing_drift_assist_level 0-3   Drift assist through corners: off, low (default), medium, strong (saved).
namespace TakedownRush
{

	enum class Pad : std::uint8_t;

	void RegisterRaceCommands(Swim::Commands::CommandRegistry& commands);

	// This game's graphics settings (racing_graphics_profile, ...).
	Engine::GameGraphics::Game& GraphicsSettings();

	// racing_log (0 when the variable is missing).
	int RaceLogLevel();

	// With racing_log 2: prints how long a part of a load held up the main thread.
	class LoadTimer : public Swim::Jobs::LoadTimer
	{

	  public:

		explicit LoadTimer(const char* name) : Swim::Jobs::LoadTimer("Racing", name, RaceLogLevel() >= 2) {}

	};


	// racing_breaker_test: race seconds at which an autopilot run wrecks the player and sets off
	// the crash breaker (0: never).
	float BreakerTestTime();

	// racing_start: once, when the menu is to start the race it would.
	bool TakeRaceStart();

	// racing_wreck: once, when the player's car is to crash.
	bool TakeWreck();

	// racing_press: a button of the menus pressed for a frame, once.
	std::optional<Pad> TakePress();

	// racing_callout: a line for the middle of the screen, once.
	struct CalloutLine
	{
		std::string Text;
		std::string Under;
		float Size = 80.0f;
	};

	std::optional<CalloutLine> TakeCallout();

	// racing_film: where pictures of the player's stunt jumps go (empty: none are taken).
	const std::string& FilmFolder();

	// racing_boost_test: the autopilot player holds a full boost (test pictures).
	bool BoostTest();

	// racing_ram_test: the autopilot player drives at every bus and truck, and each hit is judged on
	// stdout. 2 also aims off centre.
	int ReelShot(); // The one camera the loading reel is held to for pictures, or -1.
	int RamTest();

	// racing_ragdolls: drivers thrown out of the hard crashes (off).
	bool ThrownDrivers();

	// racing_chain.
	bool ChainRuns();

	// The page racing_garage or racing_menu asked for (once, then empty).
	std::string TakeMenuPage();

	// racing_pause: the page and row of the pause screen to open, once.
	std::optional<std::pair<int, int>> TakePausePage();

	// racing_look: 0 PS2/PS3 console picture (default), 1 soft TV (the earlier 380-line look),
	// 2 blocky pixels (the first retro look).
	int RaceLookStyle();

	// Drift assist level: 0 off, 1 low (the default), 2 medium, 3 strong.
	int DriftAssistLevel();
	void SetDriftAssistLevel(int level);
	// The share of the assisted line a drift takes at that level (0 off .. 1 strong).
	float DriftAssistStrength();
	const char* DriftAssistName(int level);

	// How hard a controller shakes, 0..1: the engine's own setting (input_rumble).
	float Vibration();
	void SetVibration(float value);

} // namespace TakedownRush

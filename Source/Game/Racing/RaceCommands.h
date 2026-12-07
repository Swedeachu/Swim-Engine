#pragma once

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
//   racing_music_folder <path>   Where the music is streamed from (saved).
//   racing_next_song    Skips to the next song.
//   racing_look 0..2    The picture: PS2/PS3 console, soft TV, blocky pixels (saved).
//   racing_drift_assist_level 0-3   Drift assist through corners: off, low (default), medium, strong (saved).
namespace Game::Racing
{

	void RegisterRaceCommands(Swim::Commands::CommandRegistry& commands);

	// racing_log (0 when the variable is missing).
	int RaceLogLevel();

	// racing_breaker_test: race seconds at which an autopilot run wrecks the player and sets off
	// the crash breaker (0: never).
	float BreakerTestTime();

	// racing_chain.
	bool ChainRuns();

	// racing_look: 0 PS2/PS3 console picture (default), 1 soft TV (the earlier 380-line look),
	// 2 blocky pixels (the first retro look).
	int RaceLookStyle();

	// Drift assist level: 0 off, 1 low (the default), 2 medium, 3 strong.
	int DriftAssistLevel();
	void SetDriftAssistLevel(int level);
	// The share of the assisted line a drift takes at that level (0 off .. 1 strong).
	float DriftAssistStrength();
	const char* DriftAssistName(int level);

} // namespace Game::Racing

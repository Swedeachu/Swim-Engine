#pragma once

#include <string>

namespace Swim::Commands
{
	class CommandRegistry;
} // namespace Swim::Commands

// Super Strikers' console commands and variables (registered before --exec runs):
//
//   strikers_match [home] [away] [stadium] [autopilot 0/1] [preset] [minutes]
//       A match straight away. Teams and grounds by number or the start of a name ("rust", 3).
//   strikers_watch [home] [away] [stadium] [minutes]      Computer against computer.
//   strikers_arena [captain] [drill 0-3] [stadium]        Training against the keeper.
//   strikers_cup [format 0-3] [team, or -1 to watch] [minutes] [seed]   A new cup, on its page.
//   strikers_menu [page]     main, side, opponent, setup, rules, weather, sliders, cup, board, arena,
//                            game, graphics, audio, music, controls, basics, tricks, powers, captains.
//   strikers_results [home] [away] [seed]   Plays a match out unseen and shows its results.
//   strikers_log 0..3        Reports on stdout (1 results, 2 what the game decides, 3 every event).
//   strikers_music_folder <path>   And the saved strikers_rules, _tuning, _weather, _options, _controls, ...
namespace SuperStrikers
{

	// Everything above, and the session's own variables.
	void RegisterCommands(Swim::Commands::CommandRegistry& commands);

	// How hard the controller shakes, 0..1: the engine's `input_rumble`.
	float Rumble();
	void SetRumble(float strength);

	// strikers_log. One comparison while it is off.
	int LogLevel();

	// The page strikers_menu asked for (once, then empty).
	std::string TakeMenuPage();

	// The same for the game's own scenes: the menu opens there next.
	void SetMenuPage(std::string page);

} // namespace SuperStrikers

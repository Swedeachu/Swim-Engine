#pragma once

#include <cstdint>
#include <string>

// What the player has found on each map, kept between runs (racing_progress): the billboards
// smashed, the takedown spots used and the big jumps landed. All of a map's pays with its paint.
namespace Swim::Commands
{
	class CommandRegistry;
}

namespace Game::Racing
{

	enum class Find : std::uint8_t
	{
		Board,
		Target,
		Jump,
	};

	struct FindCount
	{
		int Found = 0;
		int Total = 0;
	};

	void RegisterProgress(Swim::Commands::CommandRegistry& commands);

	// True the first time.
	bool MarkFound(int track, Find what, int id);

	bool IsFound(int track, Find what, int id);

	FindCount CountFinds(int track, Find what);

	// Everything on the map is found: its paint is in the garage.
	bool MapComplete(int track);

	// The paints there are to choose from: the usual ones and those won (any index GetPaint takes).
	bool PaintOwned(int paint);

	// The text it is stored as, and back (for the tests).
	std::string SaveProgress();
	void LoadProgress(const std::string& text);

} // namespace Game::Racing

#pragma once

#include "Game/Racing/Track.h"

#include <memory>

// A track generated ahead of time (the loading screen builds it on another thread while the
// reel plays), handed to the race when it starts.
namespace Game::Racing
{

	void StorePreparedTrack(int index, std::unique_ptr<Track> track);

	// The prepared track if it is the one for `index` (and forgets it); otherwise null.
	std::unique_ptr<Track> TakePreparedTrack(int index);

} // namespace Game::Racing

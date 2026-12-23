#pragma once

#include <functional>

namespace Game::Racing
{

	// Runs task(0 .. count - 1) on a few helper threads that give way to the ones making
	// frames, and waits. Called from inside a task it uses fewer (the outer ones are busy).
	// The first exception a task throws is thrown here.
	void ForEachTask(int count, const std::function<void(int)>& task, int workers = 0);

	// Something that works in the background for longer than a scene lives says how to stop it
	// (main thread, once each). At the end of the program it must not run on: the tables it uses
	// go away with the other statics.
	void AtShutdown(std::function<void()> stop);

	// Ends all of that work, giving up on what is not done: ForEachTask throws from here on.
	void StopWork();

} // namespace Game::Racing

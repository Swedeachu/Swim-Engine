#pragma once

#include <functional>

namespace Swim::Jobs
{

	// Whose work it is: every program and library has one of its own, for a game's library leaves
	// the editor without the work of the others ending.
	struct HelperOwner
	{
	};

	namespace Detail
	{
		inline constinit HelperOwner ThisModule;

		void ForEachTask(const HelperOwner& owner, int count, const std::function<void(int)>& task, int workers);
		void AtShutdown(const HelperOwner& owner, std::function<void()> stop);
		void StopWork(const HelperOwner& owner);
		void ResumeWork(const HelperOwner& owner);
	} // namespace Detail

	// Runs task(0 .. count - 1) on a few helper threads that give way to the ones making
	// frames, and waits. Called from inside a task it uses fewer (the outer ones are busy).
	// The first exception a task throws is thrown here.
	inline void ForEachTask(int count, const std::function<void(int)>& task, int workers = 0) { Detail::ForEachTask(Detail::ThisModule, count, task, workers); }

	// Something that works in the background for longer than a scene lives says how to stop it
	// (main thread, once each). At the end of the program it must not run on: the tables it uses
	// go away with the other statics.
	inline void AtShutdown(std::function<void()> stop) { Detail::AtShutdown(Detail::ThisModule, std::move(stop)); }

	// Ends all of that work, giving up on what is not done: ForEachTask throws from here on...
	inline void StopWork() { Detail::StopWork(Detail::ThisModule); }

	// ...until this (the editor went back to code it had stopped).
	inline void ResumeWork() { Detail::ResumeWork(Detail::ThisModule); }

} // namespace Swim::Jobs

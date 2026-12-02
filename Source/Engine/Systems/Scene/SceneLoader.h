#pragma once

#include "Engine/Jobs/BackgroundTask.h"

#include <atomic>
#include <cstddef>
#include <deque>
#include <functional>
#include <string>
#include <vector>

namespace Engine
{

	// What a scene still has to do before it can run, spread over frames so that each of them
	// can still be shown (by LoadingScreen, say). A scene adds to its own (Scene::GetLoader)
	// from Init, or later to start over; until all of it is done, SceneSystem neither updates
	// the scene nor steps its physics.
	//
	// The parts run one after another, in the order they were added, except that tasks right
	// after each other run side by side:
	//   AddTask   away from the main thread. It must not touch the scene: it fills in what it
	//             was given, and a step after it puts that to use. It should look at the flag
	//             it gets, and give up once that is set.
	//   AddStep   on the main thread, again and again until it returns 1, with how far along
	//             it is until then. Each call should be short; as many are made in a frame as
	//             fit in its share.
	//
	// The text says what is being done (an empty one leaves the last). The weight is the
	// share of all the work it roughly is. A part may add others, but progress can only take
	// those into account from then on. What a part throws is thrown on, by Run or Finish, and
	// the rest is dropped.
	class SceneLoader
	{

	  public:

		using Task = std::function<void(const std::atomic<bool>& cancelled)>;
		using Step = std::function<float()>;

		void AddTask(std::string text, Task task, float weight = 1.0f);

		void AddStep(std::string text, Step step, float weight = 1.0f);

		// Something done at once.
		void AddCall(std::string text, std::function<void()> call, float weight = 1.0f);

		// Goes on for about this long. True once there is nothing left.
		bool Run(double seconds);

		// All of it, now.
		void Finish();

		// Drops what is left, after waiting for the tasks at work.
		void Clear();

		bool IsDone() const { return next >= parts.size(); }

		float GetProgress() const;

		const std::string& GetText() const { return text; }

	  private:

		struct Part
		{
			std::string Text;
			Task Work;
			Step Call;
			float Weight = 1.0f;
		};

		// True when the part is done.
		bool RunPart(bool wait);

		// Until it is done, or has gone on for this long. With `wait` it waits for tasks too.
		bool RunParts(bool wait, double seconds);

		std::vector<Part> parts;
		std::size_t next = 0;
		float partProgress = 0.0f;
		std::string text;
		std::deque<Swim::Jobs::BackgroundTask<bool>> tasks; // From the one that is next on.

	};

} // namespace Engine

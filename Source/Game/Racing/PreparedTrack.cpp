#include "Game/Racing/PreparedTrack.h"
#include "Game/Racing/CourseFile.h"

#include "Engine/Jobs/BackgroundTask.h"
#include "Engine/Platform/Thread.h"
#include "Engine/Runtime/UiRuntime.h"
#include "Engine/Systems/Renderer/Runtime/RenderServices.h"
#include "Game/Racing/RaceCommands.h"
#include "Game/Racing/RacingWork.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <iostream>
#include <string>
#include <utility>

namespace Game::Racing
{

	namespace
	{

		// Longest the main thread spends on publishing per frame.
		constexpr double RegisterSeconds = 0.003;

		struct Loader
		{
			Swim::Jobs::BackgroundTask<std::unique_ptr<Course>> Task;
			int Making = -1;
			std::unique_ptr<Course> Ready;
			bool Registered = false;
			bool Resident = false;
			bool Stale = false; // Reload was called.
			std::uint64_t Serial = 0; // Of the UI (and renderer) it is published to.
		};

		Loader& State()
		{
			static Loader loader;
			static const bool stops = (AtShutdown([] { loader.Task.Stop(); }), true);
			(void)stops;
			return loader;
		}

		std::unique_ptr<Course> Make(int index, bool visuals, const std::filesystem::path& textures, const std::atomic<bool>* cancelled)
		{
			LoadTimer timer("course, made");
			auto course = std::make_unique<Course>();
			course->Index = index;
			course->Road = std::make_unique<Track>();
			course->Road->Generate(GetCourse(index));
			timer.Mark("road");
			course->Scenery.Prepare(*course->Road, index, visuals, textures, cancelled);
			return course;
		}

		void Free(Engine::RenderServices* render, std::unique_ptr<Course>& course)
		{
			if (course && render)
			{
				course->Scenery.Unregister(*render);
			}

			course.reset();
		}

	} // namespace

	void CourseLoader::Begin(Engine::RenderServices* render, const std::filesystem::path& textures, int index)
	{
		Loader& loader = State();

		// Published to a renderer that is gone, its pictures and meshes given away: made again.
		if (const std::uint64_t serial = render && render->Ui ? render->Ui->GetSerial() : 0; serial != loader.Serial)
		{
			loader.Serial = serial;
			loader.Ready.reset();
			loader.Registered = loader.Resident = false;
		}

		if (loader.Stale)
		{
			loader.Stale = false;
			loader.Task.Stop();
			Free(render, loader.Ready);
			loader.Making = -1;

			if (const std::string wrong = ReloadCourses(); !wrong.empty())
			{
				std::cerr << "[Racing] " << wrong << '\n';
			}
		}

		if (loader.Ready && loader.Ready->Index == index)
		{
			return;
		}

		if (loader.Task.IsActive() && loader.Making == index)
		{
			return;
		}

		loader.Task.Stop();
		Free(render, loader.Ready);
		loader.Registered = loader.Resident = false;
		loader.Making = index;
		loader.Task.Start("Racing course",
			[index, visuals = render && render->HasRenderer(), textures](const std::atomic<bool>& cancelled)
			{
				Swim::Platform::SetCurrentThreadBackground();
				return Make(index, visuals, textures, &cancelled);
			});
	}

	bool CourseLoader::Update(Engine::RenderServices* render)
	{
		Loader& loader = State();

		if (!loader.Ready)
		{
			if (!loader.Task.IsReady())
			{
				return false;
			}

			loader.Ready = loader.Task.Take();
			return false; // Publishing starts with the next frame.
		}

		if (!render || !render->HasRenderer())
		{
			loader.Registered = loader.Resident = true;
		}

		if (!loader.Registered)
		{
			loader.Registered = loader.Ready->Scenery.Register(*render, RegisterSeconds);
			return false;
		}

		loader.Resident = loader.Resident || loader.Ready->Scenery.IsResident(*render);
		return loader.Resident;
	}

	float CourseLoader::GetProgress()
	{
		const Loader& loader = State();
		return loader.Resident ? 1.0f : loader.Registered ? 0.9f : loader.Ready ? 0.75f : 0.0f;
	}

	std::unique_ptr<Course> CourseLoader::Take(Engine::RenderServices* render, const std::filesystem::path& textures, int index)
	{
		Loader& loader = State();
		Begin(render, textures, index);

		if (!loader.Ready)
		{
			loader.Ready = loader.Task.Take();
		}

		return std::move(loader.Ready);
	}

	void CourseLoader::Keep(std::unique_ptr<Course> course)
	{
		Loader& loader = State();

		if (!loader.Ready && !loader.Task.IsActive())
		{
			loader.Ready = std::move(course);
			loader.Registered = loader.Resident = true; // It was just on screen.
		}
	}

	void CourseLoader::Reload() { State().Stale = true; }

	void CourseLoader::Drop(Engine::RenderServices* render)
	{
		Loader& loader = State();
		loader.Task.Stop();
		Free(render, loader.Ready);
		loader.Registered = loader.Resident = false;
	}

	const Track* FindTrackPreview(int index)
	{
		struct Previews
		{
			std::array<std::unique_ptr<Track>, CourseCount> Tracks;
			std::array<std::atomic<bool>, CourseCount> Done{};
			Swim::Jobs::BackgroundTask<bool> Task; // Last: it stops before the tracks go.
			bool Started = false;
		};

		static Previews previews;

		if (!previews.Started)
		{
			previews.Started = true;
			AtShutdown([] { previews.Task.Stop(); });
			previews.Task.Start("Racing maps",
				[](const std::atomic<bool>& cancelled)
				{
					Swim::Platform::SetCurrentThreadBackground();
					ForEachTask(
						CourseCount,
						[&](int i)
						{
							if (cancelled.load(std::memory_order_relaxed))
							{
								return;
							}

							const auto at = static_cast<std::size_t>(i);
							previews.Tracks[at] = std::make_unique<Track>();
							previews.Tracks[at]->Generate(GetCourse(i));
							previews.Done[at].store(true, std::memory_order_release);
						},
						4);
					return true;
				});
		}

		const auto at = static_cast<std::size_t>(std::clamp(index, 0, CourseCount - 1));
		return previews.Done[at].load(std::memory_order_acquire) ? previews.Tracks[at].get() : nullptr;
	}

} // namespace Game::Racing

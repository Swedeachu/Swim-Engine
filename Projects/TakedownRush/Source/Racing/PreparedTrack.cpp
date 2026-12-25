#include "Racing/PreparedTrack.h"
#include "Racing/CourseFile.h"
#include "Racing/CourseProps.h"

#include "Engine/Jobs/BackgroundTask.h"
#include "Engine/Platform/Thread.h"
#include "Engine/Runtime/UiRuntime.h"
#include "Engine/Systems/Renderer/Runtime/RenderServices.h"
#include "Engine/Systems/Scene/Scene.h"
#include "Racing/RaceCommands.h"
#include "Racing/RaceFiles.h"
#include "Racing/Making.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <iostream>
#include <string>
#include <utility>

namespace TakedownRush
{

	namespace
	{

		struct Loader
		{
			Swim::Jobs::BackgroundTask<std::unique_ptr<Course>> Task;
			int Making = -1;
			std::uint64_t Version = 0; // Of the courses, for the one being read.
			std::unique_ptr<Course> Ready;
			bool Resident = false;
			bool Stale = false; // Reload was called.
			std::uint64_t Serial = 0; // Of the UI (and renderer) its models are on.
			std::string Error;
		};

		Loader& State()
		{
			static Loader loader;
			static const bool stops = (AtShutdown([] { loader.Task.Stop(); }), true);
			(void)stops;
			return loader;
		}

		// `next`: the place that is wanted now, whose files stay.
		void Free(Engine::Scene& scene, std::unique_ptr<Course>& course, const std::string& next = {})
		{
			if (course && scene.GetContent() && course->Scenery.Data().Place != next)
			{
				course->Scenery.Release(*scene.GetContent());
			}

			course.reset();
		}

		std::unique_ptr<Course> ReadWhole(int index)
		{
			LoadTimer timer("course, read");
			auto course = std::make_unique<Course>();
			course->Index = index;
			course->Road = std::make_unique<Track>();
			course->Road->Generate(GetCourse(index));
			timer.Mark("road");
			course->Scenery.Load(*course->Road, index / TrackCount);

			if (const auto scene = GetCourseScene(index % TrackCount))
			{
				course->Models = CourseProps::GetModels(*scene);
			}

			return course;
		}

		// What the task made, or why it could not.
		void Collect(Loader& loader)
		{
			try
			{
				loader.Ready = loader.Task.Take();
			}
			catch (const std::exception& problem)
			{
				loader.Error = problem.what();
				std::cerr << "[Racing] " << loader.Error << '\n';
			}
		}

	} // namespace

	void CourseLoader::Begin(Engine::Scene& scene, int index)
	{
		Loader& loader = State();
		const auto* render = scene.GetRenderServices();

		// Read for a renderer that is gone, its pictures and meshes with it.
		if (const std::uint64_t serial = render && render->Ui ? render->Ui->GetSerial() : 0; serial != loader.Serial)
		{
			loader.Serial = serial;
			loader.Ready.reset();
			loader.Resident = false;
		}

		const std::string place = GetPlaceName(GetCourse(index));

		if (loader.Stale)
		{
			loader.Stale = false;
			loader.Task.Stop();
			Free(scene, loader.Ready);
			loader.Making = -1;

			if (const std::string wrong = ReloadCourses(); !wrong.empty())
			{
				std::cerr << "[Racing] " << wrong << '\n';
			}

			if (const std::string wrong = ReloadCars(); !wrong.empty())
			{
				std::cerr << "[Racing] " << wrong << '\n';
			}
		}

		const std::uint64_t version = GetCoursesVersion();

		if (loader.Ready && loader.Ready->Index == index && loader.Ready->Version == version)
		{
			return;
		}

		if (loader.Making == index && loader.Version == version && (loader.Task.IsActive() || !loader.Error.empty()))
		{
			return;
		}

		loader.Task.Stop();
		Free(scene, loader.Ready, place);
		loader.Resident = false;
		loader.Error.clear();
		loader.Making = index;
		loader.Version = version;
		loader.Task.Start("Racing course",
			[index, version](const std::atomic<bool>&)
			{
				Swim::Platform::SetCurrentThreadBackground();
				auto course = ReadWhole(index);
				course->Version = version;
				return course;
			});
	}

	bool CourseLoader::Update(Engine::Scene& scene)
	{
		Loader& loader = State();

		if (!loader.Ready && loader.Task.IsReady())
		{
			Collect(loader);
		}

		if (!loader.Ready)
		{
			return !loader.Error.empty();
		}

		loader.Resident = loader.Resident || loader.Ready->Scenery.Prepare(scene, loader.Ready->Models);
		return loader.Resident;
	}

	float CourseLoader::GetProgress()
	{
		const Loader& loader = State();
		return loader.Resident ? 1.0f : loader.Ready ? 0.3f : 0.0f;
	}

	std::unique_ptr<Course> CourseLoader::Take(Engine::Scene& scene, int index)
	{
		Loader& loader = State();
		Begin(scene, index);

		if (!loader.Ready && loader.Error.empty())
		{
			Collect(loader);
		}

		return std::move(loader.Ready);
	}

	const std::string& CourseLoader::GetError() { return State().Error; }

	void CourseLoader::Keep(std::unique_ptr<Course> course)
	{
		Loader& loader = State();

		if (!loader.Ready && !loader.Task.IsActive())
		{
			loader.Ready = std::move(course);
			loader.Resident = true; // It was just on screen.
		}
	}

	void CourseLoader::Reload() { State().Stale = true; }

	void CourseLoader::Drop(Engine::Scene& scene)
	{
		Loader& loader = State();
		loader.Task.Stop();
		Free(scene, loader.Ready);
		loader.Resident = false;
	}

	const Track* FindTrackPreview(int index)
	{
		struct Previews
		{
			std::array<std::unique_ptr<Track>, CourseCount> Tracks;
			std::array<std::atomic<bool>, CourseCount> Done{};
			Swim::Jobs::BackgroundTask<bool> Task; // Last: it stops before the tracks go.
			std::uint64_t Version = 0;
		};

		static Previews previews;
		static const bool stops = (AtShutdown([] { previews.Task.Stop(); }), true);
		(void)stops;

		if (const std::uint64_t version = GetCoursesVersion(); version != previews.Version)
		{
			previews.Task.Stop();
			previews.Version = version;

			for (auto& done : previews.Done)
			{
				done.store(false, std::memory_order_relaxed);
			}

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

} // namespace TakedownRush

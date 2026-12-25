#include "Engine/Systems/Scene/Scene.h"
#include "Racing/CourseFile.h"
#include "Racing/RaceCar.h"
#include "Racing/Track.h"
#include "Racing/TrackScenery.h"
#include "Tests/Framework/Test.h"
#include "Tests/Suites/Engine/HeadlessEngine.h"

#include <algorithm>
#include <cmath>
#include <sstream>
#include <string>

// Drives the player's car at every fork of every course: hands off it goes straight on, and
// steered for either road it ends up on that road. Nothing may take the wheel there.
namespace
{

	using namespace TakedownRush;

	class ForkScene : public Engine::Scene
	{

	  public:

		using Engine::Scene::Scene;

		int Init() override { return 0; }

		void FixedUpdate(unsigned int) override
		{
			if (!driving)
			{
				return;
			}

			clock += 1.0f / 60.0f;
			DriveInput input;
			// No faster than the bend it is in allows, as anyone would take it.
			const TrackPath& on = track.GetPath(std::max(car.Location.Path, 0));
			const float bend = car.Location.Valid ? std::abs(on.Samples[static_cast<std::size_t>(car.Location.Index)].Curvature) : 0.0f;
			const float limit = std::min(52.0f, std::sqrt(30.0f / std::max(bend, 0.001f)));
			input.Throttle = car.ForwardSpeed < limit ? 1.0f : car.ForwardSpeed < limit + 4.0f ? 0.3f : 0.0f;
			input.Brake = car.ForwardSpeed > limit + 4.0f ? 0.5f : 0.0f;

			if (aim >= 0)
			{
				// Toward a point on the wanted road, thirty metres on.
				const bool onBranch = car.Location.Path == aim && aim > 0;
				const TrackSplit& split = *fork;
				float before = split.MainDistance - car.MainDistance;
				before -= track.GetLength() * std::round(before / track.GetLength());
				glm::vec3 target;

				if (aim > 0 && before > 6.0f && before < 90.0f)
				{
					// The middle of the opening beside the bumper.
					target = split.Position + glm::normalize(glm::cross(split.Forward, glm::vec3(0.0f, 1.0f, 0.0f))) * (static_cast<float>(split.Side) * 6.5f);
				}
				else if (aim > 0 && (onBranch || before <= 6.0f))
				{
					const float along = onBranch ? car.Location.Along : std::max(track.LocateNear(aim, car.Position).Along, 0.0f);
					target = track.Sample(aim, along + 30.0f).Position;
				}
				else
				{
					const TrackFrame ahead = track.Sample(0, car.MainDistance + 30.0f);
					target = ahead.Position + ahead.Right * (static_cast<float>(split.Side) * (aim > 0 ? ahead.HalfWidth - 4.0f : 0.0f));
				}

				const glm::vec3 to = target - car.Position;
				input.Steer = std::clamp(std::atan2(glm::dot(to, car.Right()), glm::dot(to, car.Forward())) * 3.0f, -1.0f, 1.0f);
			}

			car.FixedStep(*this, track, 1.0f / 60.0f, input, clock);
		}

		void Open(int course)
		{
			track.Generate(GetCourse(course));
			land = std::make_unique<TrackScenery>();
			land->Load(track, course / TrackCount);
			land->Spawn(*this);
		}

		void Close() { land->Destroy(*this); }

		// From `back` metres before the split, `lateral` across, toward road `path` (-1: hands off).
		void Begin(const TrackSplit& split, float back, float lateral, int path)
		{
			fork = &split;
			aim = path;
			CarSetup setup;
			setup.Name = "YOU";
			setup.Style = GetCarType(0).Style;
			setup.Stats = GetCarType(0).Stats;
			setup.Player = true;
			car = RaceCar();
			car.Create(*this, setup, track.Sample(0, split.MainDistance - back + track.GetLength()), lateral, 50.0f);
			driving = true;
			clock = 0.0f;
		}

		void End()
		{
			driving = false;
			car.Destroy(*this);
		}

		Track track;
		std::unique_ptr<TrackScenery> land;
		RaceCar car;
		const TrackSplit* fork = nullptr;
		int aim = -1;
		float clock = 0.0f;
		bool driving = false;
	};

	float Heading(const RaceCar& car) { return std::atan2(car.Forward().x, -car.Forward().z); }

	// Half the courses each, so the two halves run at the same time in different shards.
	std::string DriveForks(int first)
	{
		Swim::Tests::HeadlessEngine engine([](Engine::SceneSystem& scenes) { scenes.RegisterSceneType<ForkScene>("Forks"); }, "Forks");

		if (!engine.Started() || !engine.Tick(2))
		{
			return "no engine";
		}

		auto& scene = *engine.SceneAs<ForkScene>();
		std::ostringstream wrong;

		for (int course = first; course < CourseCount; course += 2)
		{
			scene.Open(course);

			for (const TrackSplit& split : scene.track.GetSplits())
			{
				const auto say = [&]() -> std::ostream& { return wrong << "\n    course " << course << " fork " << split.Path << " at " << split.MainDistance << " m: "; };
				const float side = static_cast<float>(split.Side);

				{
					scene.Begin(split, 75.0f, side * 4.0f, -1);
					engine.Tick(12); // Down on its springs.
					const float from = Heading(scene.car);
					float most = 0.0f;

					for (int i = 0; i < 50; ++i)
					{
						engine.Tick();

						if (std::abs(scene.car.ImpactDelta.x) + std::abs(scene.car.ImpactDelta.z) > 3.0f)
						{
							break; // A wall, not a hand on the wheel.
						}

						const float turned = Heading(scene.car) - from;
						most = std::max(most, std::abs(std::atan2(std::sin(turned), std::cos(turned))));
					}

					if (most > glm::radians(2.5f))
					{
						say() << "hands off it turned " << glm::degrees(most) << " degrees";
					}

					scene.End();
				}

				for (const int path : { 0, split.Path })
				{
					scene.Begin(split, 110.0f, side * (path ? 5.0f : 2.0f), path);
					float slowest = 100.0f;
					int seen = 0;
					std::string stopped;

					for (int i = 0; i < 260; ++i)
					{
						engine.Tick();

						if (scene.car.Speed() < 25.0f && stopped.empty())
						{
							const glm::vec3 d = scene.car.Position - split.Position;
							std::ostringstream at;
							at << ", stopped " << glm::dot(d, split.Forward) << " m past the bumper, " << glm::dot(d, glm::cross(split.Forward, glm::vec3(0, 1, 0))) * side
							   << " m to the shortcut's side, on road " << scene.car.Location.Path << " at " << scene.car.Location.Along << " lateral " << scene.car.Location.Lateral;
							stopped = at.str();
						}

						slowest = std::min(slowest, scene.car.Speed());
						seen += i >= 200 && scene.car.Location.Path == path ? 1 : 0;
					}

					if (seen < 45 || slowest < 25.0f || scene.car.Wrecked)
					{
						say() << "steered for road " << path << " it was on it " << seen << " of 60 steps, slowest " << slowest << (scene.car.Wrecked ? ", wrecked" : "") << ", now on "
							  << scene.car.Location.Path << " lateral " << scene.car.Location.Lateral << stopped;
					}

					scene.End();
				}
			}

			scene.Close();
		}

		return wrong.str();
	}

	SWIM_TEST("TakedownRushForksEven", "TheDriverKeepsTheWheel")
	{
		const std::string wrong = DriveForks(0);
		SWIM_CHECK_MESSAGE(wrong.empty(), wrong);
	}

	SWIM_TEST("TakedownRushForksOdd", "TheDriverKeepsTheWheel")
	{
		const std::string wrong = DriveForks(1);
		SWIM_CHECK_MESSAGE(wrong.empty(), wrong);
	}

} // namespace

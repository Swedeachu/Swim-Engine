#include "Scenes/RacingTour.h"

#include "Engine/Systems/SceneFile/SceneContent.h"
#include "Engine/Platform/FileSystem.h"
#include "Engine/Systems/Camera/CameraSystem.h"
#include "Engine/Systems/Renderer/Runtime/RenderServices.h"
#include "Racing/CourseFile.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <sstream>

namespace TakedownRush
{


	namespace
	{
		constexpr int SettleFrames = 45; // Exposure, shadows and temporal filters come to rest.
		constexpr int FirstFrames = 150;
		constexpr float FirstSeconds = 3.0f; // The loading screen has faded by then, however fast the frames come.

		std::string Numbered(const char* kind, int number)
		{
			char text[48];
			std::snprintf(text, sizeof(text), "%s_%02d", kind, number);
			return text;
		}

		void AddViews(const Course& course, const std::string& set, std::vector<RacingTour::View>& views)
		{
			const Track& track = *course.Road;
			const bool all = set.empty() || set == "all";

			if (set.rfind("at", 0) == 0)
			{
				std::istringstream in(set.substr(2));
				float metres = 0.0f;
				float height = 2.0f;
				float yaw = 0.0f;
				float pitch = -4.0f;
				float side = 0.0f;
				in >> metres >> height >> yaw >> pitch >> side;
				const TrackFrame at = track.Sample(0, metres);
				const float heading = std::atan2(at.Forward.x, -at.Forward.z) + glm::radians(yaw);
				const float down = glm::radians(pitch);
				const glm::vec3 eye = at.Position + at.Right * side + glm::vec3(0, height, 0);
				views.push_back({ "at", eye, eye + 100.0f * glm::vec3(std::sin(heading) * std::cos(down), std::sin(down), -std::cos(heading) * std::cos(down)), 70.0f });
				return;
			}

			glm::vec3 lo(1e9f);
			glm::vec3 hi(-1e9f);

			for (const auto& s : track.Main().Samples)
			{
				lo = glm::min(lo, s.Position);
				hi = glm::max(hi, s.Position);
			}

			const glm::vec3 centre = (lo + hi) * 0.5f;
			const float reach = glm::length(hi - lo) * 0.5f;

			if (all || set == "air")
			{
				for (int i = 0; i < 4; ++i)
				{
					const float a = glm::radians(45.0f + 90.0f * static_cast<float>(i));
					views.push_back({ Numbered("air", i), centre + glm::vec3(std::cos(a) * reach * 1.15f, reach * 0.62f, std::sin(a) * reach * 1.15f), centre, 60.0f });
				}
			}

			if (all || set == "road")
			{
				const int count = std::clamp(static_cast<int>(track.GetLength() / 220.0f), 10, 24);

				for (int i = 0; i < count; ++i)
				{
					const float d = track.GetLength() * static_cast<float>(i) / static_cast<float>(count);
					const TrackFrame at = track.Sample(0, d);
					const TrackFrame ahead = track.Sample(0, d + 60.0f);
					views.push_back({ Numbered("road", i), at.Position + at.Up * 2.6f, ahead.Position + glm::vec3(0, 2.0f, 0), 72.0f });
				}
			}

			if (set == "photo")
			{
				// The loading screen's: low over the road at the place the course file names.
				const float d = track.GetDesign().Photo;
				const TrackFrame at = track.Sample(0, d);
				const TrackFrame ahead = track.Sample(0, d + 70.0f);
				views.push_back({ "photo", at.Position + at.Up * 1.5f - at.Right * 4.5f, ahead.Position + glm::vec3(0, 6.0f, 0), 62.0f });
			}

			if (all || set == "side")
			{
				// Over the shoulder and away from the road: what stands beside it and on what.
				const int count = 10;

				for (int i = 0; i < count; ++i)
				{
					const float d = track.GetLength() * (static_cast<float>(i) + 0.5f) / static_cast<float>(count);
					const TrackFrame at = track.Sample(0, d);
					const float side = i % 2 ? 1.0f : -1.0f;
					const glm::vec3 eye = at.Position + glm::vec3(0, 16.0f, 0) - at.Forward * 45.0f - at.Right * side * 20.0f;
					views.push_back({ Numbered("side", i), eye, at.Position + at.Right * side * 45.0f + at.Forward * 25.0f, 65.0f });
				}
			}

			if (all || set == "roads")
			{
				// The mouths of the shut roads, as a driver comes up to them, and the way down them.
				for (int p = track.GetPathCount(); p < track.GetRoadCount(); ++p)
				{
					const float in = static_cast<float>(track.GetPath(p).EntryIndex) * track.Main().Spacing;
					const TrackFrame before = track.Sample(0, in - 25.0f);
					views.push_back({ Numbered("shut", p * 10), before.Position + before.Up * 2.8f, track.Sample(p, 70.0f).Position + glm::vec3(0, 1.5f, 0), 72.0f });
					const TrackFrame down = track.Sample(p, 60.0f);
					views.push_back({ Numbered("shut", p * 10 + 1), down.Position + down.Up * 6.0f, track.Sample(p, 150.0f).Position + glm::vec3(0, 4.0f, 0), 72.0f });
				}
			}

			if (all || set == "tunnels")
			{
				int k = 0;

				for (int p = 0; p < track.GetPathCount(); ++p)
				{
					const auto& samples = track.GetPath(p).Samples;
					const float spacing = track.GetPath(p).Spacing;

					for (std::size_t i = 1; i < samples.size(); ++i)
					{
						if (!(samples[i].Flags & TrackTunnel) || (samples[i - 1].Flags & TrackTunnel))
						{
							continue;
						}

						std::size_t end = i;

						while (end < samples.size() && (samples[end].Flags & TrackTunnel))
						{
							++end;
						}

						// The way in, inside, and the way out.
						const float from = static_cast<float>(i) * spacing;
						const float to = static_cast<float>(end) * spacing;

						for (const float d : { p == 0 ? from - 38.0f : from - 12.0f, from + 14.0f, (from + to) * 0.5f, to - 40.0f })
						{
							const TrackFrame at = track.Sample(p, d);
							views.push_back({ Numbered("tunnel", k++), at.Position + at.Up * 2.4f, track.Sample(p, d + 24.0f).Position + glm::vec3(0, 2.8f, 0), 75.0f });
						}
					}
				}
			}

			if (all || set == "stunts")
			{
				int k = 0;

				for (std::size_t s = 0; s < track.GetStunts().size(); ++s)
				{
					const TrackStunt& stunt = track.GetStunts()[s];
					const auto add = [&](const glm::vec3& eye, const glm::vec3& target, float fov, float clock) { views.push_back({ Numbered("stunt", k++), eye, target, fov, static_cast<int>(s), clock }); };

					// As it is driven: up the ramp from behind the car, then as the camera films the flight.
					for (const float clock : { -2.4f, -1.4f, -0.6f })
					{
						const TrackFrame from = track.Sample(0, stunt.Lip + clock * 60.0f);
						const TrackFrame to = track.Sample(0, stunt.Lip + clock * 60.0f + 12.0f);
						add(from.Position + from.Up * 1.9f, to.Position + to.Up * 1.7f, 80.0f, clock);
					}

					for (const float clock : { 0.1f, 0.45f, 0.8f })
					{
						const glm::vec3 car = track.Sample(0, stunt.Lip).Position + stunt.Forward * (62.0f * clock) + glm::vec3(0, 8.0f * clock - 5.0f * clock * clock, 0);
						add(stunt.FilmedFrom(car), stunt.FilmedAt(car), 54.0f, clock);
					}
				}
			}

			if (all || set == "shortcuts" || set == "forks")
			{
				for (const TrackSplit& split : track.GetSplits())
				{
					views.push_back({ Numbered("fork", split.Path * 10), split.Position - split.Forward * 26.0f + glm::vec3(0, 2.6f, 0), split.Position + glm::vec3(0, 1.6f, 0), 65.0f });
					views.push_back({ Numbered("fork", split.Path * 10 + 1), split.Position - split.Forward * 11.0f + glm::vec3(0, 7.0f, 0), split.Position + split.Forward * 6.0f, 65.0f });
				}
			}

			if (all || set == "places")
			{
				int number = 0;

				for (const glm::vec4& place : course.Scenery.Data().Places)
				{
					// As a driver sees them, from across the road and a little above.
					const glm::vec3 front(-std::sin(place.w), 0.0f, -std::cos(place.w));
					const glm::vec3 along(front.z, 0.0f, -front.x);
					const glm::vec3 at(place.x, place.y, place.z);
					views.push_back({ Numbered("place", number++), at + front * 25.0f + along * 9.0f + glm::vec3(0, 6.0f, 0), at + glm::vec3(0, 3.2f, 0), 62.0f });
				}
			}

			if (all || set == "extras")
			{
				// A billboard, every takedown spot, and along each shortcut as it is driven.
				int boards = 0;

				for (const LooseThing& thing : course.Scenery.Extras().Things)
				{
					if (thing.Kind == LooseKind::Board && boards++ < 1)
					{
						const glm::vec3 front(std::sin(thing.Yaw), 0.0f, std::cos(thing.Yaw));
						views.push_back({ "extra_board", thing.At + front * 13.0f + glm::vec3(0, 2.0f, 0), thing.At + glm::vec3(0, 1.6f, 0), 60.0f });
					}
				}

				for (const TargetSpot& spot : course.Scenery.Extras().Targets)
				{
					const TrackFrame from = track.Sample(0, spot.Along - 48.0f);
					views.push_back({ Numbered("extra_target", spot.Id), from.Position + from.Up * 2.6f, spot.At + glm::vec3(0, 4.0f, 0), 62.0f });
				}

				for (int p = 1; p < track.GetPathCount(); ++p)
				{
					int number = 0;

					if (track.GetPath(p).Style == WayStyle::Stairs)
					{
						for (const TrackSample& s : track.GetPath(p).Samples)
						{
							if (s.Distance > 40.0f && s.Forward.y > 0.05f)
							{
								const TrackFrame from = track.Sample(p, s.Distance - 26.0f);
								views.push_back({ Numbered("extra_stairs", p), from.Position + from.Up * 3.0f, s.Position + s.Forward * 24.0f, 70.0f });
								break;
							}
						}
					}

					for (const float share : { 0.2f, 0.42f, 0.68f })
					{
						const float at = track.GetPath(p).Length * share;
						const TrackFrame from = track.Sample(p, at);
						views.push_back({ Numbered("extra_way", p * 10 + number++), from.Position + from.Up * 3.0f, track.Sample(p, at + 40.0f).Position + glm::vec3(0, 1.8f, 0), 70.0f });
					}
				}
			}

			if (all || set == "shortcuts")
			{
				for (int p = 1; p < track.GetPathCount(); ++p)
				{
					const TrackPath& path = track.GetPath(p);
					const TrackFrame before = track.Sample(0, track.ToMainDistance(p, 0.0f) - 40.0f);
					views.push_back({ Numbered("cut", p * 10), before.Position + before.Up * 3.0f, track.Sample(p, 45.0f).Position + glm::vec3(0, 1.5f, 0), 72.0f });
					const TrackFrame middle = track.Sample(p, path.Length * 0.4f);
					views.push_back({ Numbered("cut", p * 10 + 1), middle.Position + middle.Up * 2.6f, track.Sample(p, path.Length * 0.4f + 50.0f).Position + glm::vec3(0, 2.0f, 0), 72.0f });
				}
			}
		}
	} // namespace

	RacingTour::Request& RacingTour::Next()
	{
		static Request request;
		return request;
	}

	int RacingTour::Init()
	{
		look.Enter(*this);
		const Engine::GameGraphics::FrameScope graphics(*this);
		course = CourseLoader::Take(*this, Next().Track);
		views.clear();
		done = false;

		if (!course)
		{
			return 0;
		}

		course->Scenery.Spawn(*this);
		props.StartAll(*this, *course);

		if (auto* content = GetContent())
		{
			content->Finish(*this); // The first time its files are cooked.
		}

		raceLook.Apply(*this, course->Road->GetTheme(), course->Scenery);
		fx.Start(*this);
		playingView = ~std::size_t{ 0 };
		AddViews(*course, Next().Set, views);
		shown = 0;
		settled = SettleFrames - FirstFrames;
		age = 0.0f;
		return 0;
	}

	void RacingTour::Update(double dt)
	{
		if (!course)
		{
			return;
		}

		props.Update();
		const Engine::GameGraphics::FrameScope graphics(*this);
		raceLook.Update(*this, static_cast<float>(dt));

		if (!views.empty() && !done && views[shown].Stunt >= 0)
		{
			// Played up to its moment, and held there.
			const View& now = views[shown];
			playing = playingView != shown ? now.Clock - 1.6f : std::min(playing + static_cast<float>(dt), now.Clock);
			playingView = shown;
			settled = playing < now.Clock ? std::min(settled, SettleFrames - 3) : settled;
			course->Scenery.Show(now.Stunt, playing);

			for (const SceneryBurst& burst : course->Scenery.TakeBursts())
			{
				fx.Show(burst);
			}
		}

		course->Scenery.Animate(*this, static_cast<float>(dt));
		fx.Update(static_cast<float>(dt), views.empty() ? glm::vec3(0.0f) : views[std::min(shown, views.size() - 1)].Eye);
		auto* cameras = GetCameraSystem();

		if (!cameras || views.empty() || done)
		{
			return;
		}

		age += static_cast<float>(dt);
		const View& view = views[shown];
		auto& camera = cameras->GetCamera();
		camera.SetFieldOfView(view.Fov);
		camera.LookAt(view.Eye, view.Target);

		if (settled++ == SettleFrames - FirstFrames || settled == 1)
		{
			cameras->RequestCameraCut();
		}

		const std::string& folder = Next().Folder;

		if (settled == SettleFrames && age < FirstSeconds)
		{
			--settled; // Hold here.
			return;
		}

		if (settled == SettleFrames && !folder.empty())
		{
			DispatchCommand("capture " + folder + "/t" + std::to_string(Next().Track) + "_" + view.Name + ".ppm");
		}

		if (settled > SettleFrames + 2 && !folder.empty())
		{
			settled = 0;

			if (++shown >= views.size())
			{
				shown = views.size() - 1;
				done = true;

				if (Next().Quit)
				{
					DispatchCommand("quit");
				}
			}
		}
	}

	int RacingTour::Exit()
	{
		fx.Stop(*this);
		raceLook.Remove(*this);

		props.Stop();

		if (course)
		{
			course->Scenery.Destroy(*this);
			CourseLoader::Keep(std::move(course));
		}

		look.Leave(*this);
		return 0;
	}

} // namespace TakedownRush

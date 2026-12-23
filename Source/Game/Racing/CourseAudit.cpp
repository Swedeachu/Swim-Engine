#include "Game/Racing/CourseAudit.h"
#include "Game/Racing/CourseFile.h"
#include "Game/Racing/TrackScenery.h"

#include <algorithm>
#include <cmath>
#include <cstdarg>
#include <cstdio>

namespace Game::Racing
{

	namespace
	{
		std::string Say(const char* format, ...)
		{
			char text[256];
			va_list args;
			va_start(args, format);
			std::vsnprintf(text, sizeof(text), format, args);
			va_end(args);
			return text;
		}

		std::string Where(const Track& track, int path, float along)
		{
			return path == 0 ? Say("at corner %.2f", track.CornerAt(along)) : Say("on shortcut %d, %.0f m in", path, along);
		}

	} // namespace

	CourseReport AuditCourse(const Track& track)
	{
		CourseReport report;
		const TrackPath& main = track.Main();
		report.Length = main.Length;
		report.TightestRadius = 1e9f;
		const auto say = [&](const std::string& what) { report.Problems.push_back(what); };

		if (track.GetPathCount() - 1 != static_cast<int>(track.GetDesign().Shortcuts.size()))
		{
			say("a shortcut could not be built (it may not cross the start line)");
		}

		for (int p = 0; p < track.GetPathCount(); ++p)
		{
			const TrackPath& path = track.GetPath(p);
			const int count = static_cast<int>(path.Samples.size());
			const auto at = [&](int i) -> const TrackSample& {
				return path.Samples[static_cast<std::size_t>(path.Closed ? (i % count + count) % count : std::clamp(i, 0, count - 1))];
			};
			std::vector<char> ramp(static_cast<std::size_t>(count), 0);

			for (int i = 0; i < count; ++i)
			{
				if (at(i).Flags & TrackJump)
				{
					for (int k = -24; k <= 12; ++k)
					{
						ramp[static_cast<std::size_t>(((i + k) % count + count) % count)] = 1;
					}
				}
			}

			float worstTurn = 0.0f;
			int turnAt = 0;
			float worstGrade = 0.0f;
			int gradeAt = 0;
			int straight = 0;

			// The loop's straights run on over the line.
			for (int i = 0; p == 0 && i < 2 * count; ++i)
			{
				straight = std::abs(at(i).Curvature) < 1.0f / 900.0f ? straight + 1 : 0;
				report.LongestStraight = std::max(report.LongestStraight, static_cast<float>(straight) * path.Spacing);
			}

			for (int i = 0; i < count; ++i)
			{
				const TrackSample& s = at(i);

				if (std::abs(s.Curvature) > worstTurn)
				{
					worstTurn = std::abs(s.Curvature);
					turnAt = i;
				}

				if (!ramp[static_cast<std::size_t>(i)] && path.Style != WayStyle::Stairs) // Steps are meant to be steep.
				{
					const float grade = std::abs(at(i + 3).Position.y - at(i - 3).Position.y) / (6.0f * path.Spacing);

					if (grade > worstGrade)
					{
						worstGrade = grade;
						gradeAt = i;
					}
				}

				if ((s.Flags & TrackJump) && !(at(i - 1).Flags & TrackJump))
				{
					// The longest flight (Track::FlightReach), and then road to settle on.
					float gap = 0.0f;

					for (int k = 1; k < 60; ++k)
					{
						gap += (at(i + k).Flags & TrackGap) ? path.Spacing : 0.0f;
					}

					const float need = p == 0 ? Track::FlightReach(gap) + 60.0f : 60.0f;
					float free = 0.0f;

					while (free < 400.0f && std::abs(at(i + static_cast<int>(free / path.Spacing)).Curvature) < 1.0f / 260.0f)
					{
						free += path.Spacing;
					}

					report.ShortestLanding = std::min(report.ShortestLanding, free);

					if (free < need)
					{
						say(Say("the jump %s lands %.0f m before a bend (needs %.0f)", Where(track, p, s.Distance).c_str(), free, need));
					}

					// And to slow down on: where the longest flight ends, flat out is still a speed the
					// next bend can be taken from.
					if (const TrackSample& down = at(i + static_cast<int>((Track::FlightReach(gap) + 20.0f) / path.Spacing)); p == 0 && down.MaxSpeed < 82.0f)
					{
						say(Say("the jump %s lands where the next bend already asks for %.0f km/h", Where(track, p, s.Distance).c_str(), down.MaxSpeed * 3.6f));
					}

					for (int k = -8; k < 60; ++k)
					{
						if (at(i + k).Flags & TrackTunnel)
						{
							say(Say("the jump %s flies into a tunnel", Where(track, p, s.Distance).c_str()));
							break;
						}
					}

					for (int k = -30; k < 0; ++k)
					{
						if (std::abs(at(i + k).Curvature) > 1.0f / 200.0f)
						{
							say(Say("the jump %s takes off out of a bend", Where(track, p, s.Distance).c_str()));
							break;
						}
					}
				}
			}

			const float radius = worstTurn > 1e-5f ? 1.0f / worstTurn : 1e9f;

			if (p == 0)
			{
				report.TightestRadius = radius;
				report.SteepestGrade = worstGrade * 100.0f;
			}

			if (radius < (p == 0 ? 36.0f : 30.0f))
			{
				say(Say("a bend of only %.0f m radius %s", radius, Where(track, p, static_cast<float>(turnAt) * path.Spacing).c_str()));
			}

			if (worstGrade > 0.13f)
			{
				say(Say("a grade of %.0f %% %s", worstGrade * 100.0f, Where(track, p, static_cast<float>(gradeAt) * path.Spacing).c_str()));
			}

			if (p > 0)
			{
				const float saving = path.MainSpan - path.Length;
				report.ShortcutSaving.push_back(saving);

				if (saving < 15.0f || saving > 420.0f)
				{
					say(Say("shortcut %d saves %.0f m (15 to 420 is worth taking and fair)", p, saving));
				}
			}

			for (int i = 0; i < count; ++i)
			{
				for (const float side : { -1.0f, 1.0f })
				{
					if ((at(i).Flags & (side > 0.0f ? TrackNoWallRight : TrackNoWallLeft)) && track.OpenEdge(p, i, side))
					{
						say(Say("a gap in the barrier onto nothing %s", Where(track, p, at(i).Distance).c_str()));
						i = count;
						break;
					}
				}
			}
		}

		if (report.LongestStraight < 300.0f)
		{
			say(Say("no real straight (the longest is %.0f m)", report.LongestStraight));
		}

		if (report.Length < 3600.0f || report.Length > 6500.0f)
		{
			say(Say("a lap of %.0f m (3600 to 6500 is a good race)", report.Length));
		}

		// Roads through each other: near in plan, neither well above the other, and not where a
		// shortcut leaves or joins.
		for (int p = 0; p < track.GetRoadCount(); ++p)
		{
			const TrackPath& a = track.GetPath(p);

			for (int q = p; q < track.GetRoadCount(); ++q)
			{
				const TrackPath& b = track.GetPath(q);
				bool told = false;

				for (std::size_t i = 0; i < a.Samples.size() && !told; i += 3)
				{
					for (std::size_t k = 0; k < b.Samples.size(); k += 3)
					{
						const TrackSample& s = a.Samples[i];
						const TrackSample& t = b.Samples[k];

						if (p == q)
						{
							const float apart = std::abs(s.Distance - t.Distance);

							if (std::min(apart, a.Closed ? a.Length - apart : apart) < 170.0f)
							{
								continue;
							}
						}
						else if (p == 0)
						{
							const float in = std::abs(s.Distance - static_cast<float>(b.EntryIndex) * a.Spacing);
							const float out = std::abs(s.Distance - static_cast<float>(b.ExitIndex) * a.Spacing);

							if ((in < 170.0f && t.Distance < 170.0f) || (b.Joins && out < 170.0f && b.Length - t.Distance < 170.0f))
							{
								continue;
							}
						}

						const float d = glm::length(glm::vec2(s.Position.x - t.Position.x, s.Position.z - t.Position.z));
						const float height = std::abs(s.Position.y - t.Position.y);

						if (d < s.HalfWidth + t.HalfWidth + 7.0f && height < 7.5f)
						{
							say(Say("roads %.0f m apart (%.1f m in height) %s and %s", d, height, Where(track, p, s.Distance).c_str(), Where(track, q, t.Distance).c_str()));
							told = true;
							break;
						}
					}
				}
			}
		}

		// A shortcut parts from the road once and joins it once, each time peeling off to one side.
		// One that wanders back over the road, or crosses it to come in from the far side, runs into
		// that road's barriers.
		for (int q = 1; q < track.GetPathCount(); ++q)
		{
			const TrackPath& main = track.GetPath(0);
			const TrackPath& path = track.GetPath(q);
			const int count = static_cast<int>(path.Samples.size());
			int start = -1;
			float left = 0.0f;
			float right = 0.0f;

			for (int i = 0; i <= count; ++i)
			{
				bool shared = false;

				if (i < count)
				{
					const TrackSample& s = path.Samples[static_cast<std::size_t>(i)];
					const TrackLocation on = track.LocateOnPath(0, s.Position, 0, static_cast<int>(main.Samples.size()));
					shared = on.Valid && std::abs(on.Height) < 5.5f && std::abs(on.Lateral) < main.Samples[static_cast<std::size_t>(on.Index)].HalfWidth + s.HalfWidth;

					if (shared)
					{
						start = start < 0 ? i : start;
						left = std::min(left, on.Lateral);
						right = std::max(right, on.Lateral);
					}
				}

				if (shared || start < 0)
				{
					continue;
				}

				const std::string where = Where(track, q, path.Samples[static_cast<std::size_t>(start)].Distance);
				const float length = static_cast<float>(i - start) * path.Spacing;

				if (start > 0 && i < count)
				{
					say(Say("the shortcut runs over the road again %s", where.c_str()));
				}
				else if (left < -6.0f && right > 6.0f)
				{
					say(Say("the shortcut crosses the road %s to join it from the far side", where.c_str()));
				}
				else if (length > 125.0f)
				{
					say(Say("the shortcut shares the road for %.0f m %s (125 at most)", length, where.c_str()));
				}

				start = -1;
				left = right = 0.0f;
			}
		}

		return report;
	}

	void AuditScenery(const Track& track, const TrackScenery& scenery, CourseReport& report)
	{
		const CourseDesign& design = track.GetDesign();

		for (int p = 0; p < track.GetPathCount(); ++p)
		{
			const TrackPath& path = track.GetPath(p);
			float through = 0.0f;
			float throughAt = 0.0f;
			float lifted = 0.0f;
			float liftedAt = 0.0f;
			float drownedAt = -1.0f;

			for (const TrackSample& s : path.Samples)
			{
				for (const float across : { -1.0f, -0.5f, 0.0f, 0.5f, 1.0f })
				{
					const glm::vec3 at = s.Position + s.Right * across * s.HalfWidth;
					const float ground = scenery.GroundHeight(at.x, at.z);

					if (ground - at.y > through)
					{
						through = ground - at.y;
						throughAt = s.Distance;
					}

					if (!(s.Flags & (TrackBridge | TrackJump)) && at.y - ground > lifted)
					{
						lifted = at.y - ground;
						liftedAt = s.Distance;
					}
				}

				float level = 0.0f;

				if (WaterDistance(design, s.Position.x, s.Position.z, &level) < 0.0f && s.Position.y < level + 1.5f)
				{
					drownedAt = s.Distance;
				}
			}

			if (through > 0.0f)
			{
				report.Problems.push_back(Say("ground comes %.1f m through the road %s", through, Where(track, p, throughAt).c_str()));
			}

			if (lifted > 9.0f)
			{
				report.Problems.push_back(Say("the road stands %.1f m off the ground without a bridge %s", lifted, Where(track, p, liftedAt).c_str()));
			}

			if (drownedAt >= 0.0f)
			{
				report.Problems.push_back(Say("the road runs into water %s", Where(track, p, drownedAt).c_str()));
			}
		}

		for (const std::string& fault : scenery.Faults())
		{
			report.Problems.push_back(fault);
		}
	}

} // namespace Game::Racing

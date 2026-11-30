#include "Engine/Systems/Replay/EditCameraLint.h"

#include "Engine/Systems/Replay/EditOps.h"
#include "Engine/Systems/Replay/EditPlayer.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <set>
#include <sstream>

namespace Swim::Replay
{

	namespace
	{

		namespace A = Animation;

		constexpr float Still = 0.05f; // Units per second (or the turn equivalent) that count as not moving.

		struct LintFrame
		{
			double Time = 0.0; // Timeline.
			double Source = 0.0;
			Vec3 Position{};
			Quat Rotation = A::IdentityQuat;
			bool HasSubject = false;
			Vec3 Subject{};
			std::string SubjectProblem;
			bool WorldReady = true;
		};

		struct LintShot
		{
			const EditClip* Clip = nullptr;
			std::string Camera;
			NodeId Subject = NoNode;
			std::vector<LintFrame> Frames;
		};

		Vec3 Normalized(const Vec3& v)
		{
			const float length = A::Length(v);
			return length > 1.0e-6f ? A::Scale(v, 1.0f / length) : Vec3{ 0.0f, 0.0f, 0.0f };
		}

		float AngleBetween(const Vec3& a, const Vec3& b)
		{
			const float dot = a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
			return std::acos(std::clamp(dot, -1.0f, 1.0f));
		}

		float AngleBetween(const Quat& a, const Quat& b)
		{
			return 2.0f * std::acos(std::clamp(std::abs(A::Dot(a, b)), 0.0f, 1.0f));
		}

		const NodeState* FindNode(const std::vector<NodeState>& nodes, NodeId id)
		{
			const auto it = std::lower_bound(nodes.begin(), nodes.end(), id,
				[](const NodeState& n, NodeId value)
				{
					return n.Id < value;
				});
			return it != nodes.end() && it->Id == id ? &*it : nullptr;
		}

		// A node's world position through its parents.
		Vec3 WorldPosition(const std::vector<NodeState>& nodes, const NodeState& node)
		{
			Vec3 position = node.Pose.Position;
			const NodeState* parent = FindNode(nodes, node.Parent);

			for (int depth = 0; parent && depth < 64; ++depth)
			{
				position = A::Add(parent->Pose.Position, A::Rotate(parent->Pose.Rotation, A::Mul(parent->Pose.Scale, position)));
				parent = FindNode(nodes, parent->Parent);
			}

			return position;
		}

		NodeId DefaultSubject(const EditClip& clip, const std::string& camera)
		{
			const auto it = clip.Project.Cameras.find(camera);

			if (camera.empty() || it == clip.Project.Cameras.end())
			{
				return NoNode;
			}

			const CameraRig& rig = it->second;

			for (const NodeId id : { rig.RelativeTo, rig.LookAtNode, rig.OrbitNode, rig.FocusNode })
			{
				if (id != NoNode)
				{
					return id;
				}
			}

			return NoNode;
		}

		std::string Fixed(double value, int digits = 2)
		{
			char buffer[64];
			std::snprintf(buffer, sizeof(buffer), "%.*f", digits, value);
			return buffer;
		}

		// Runs of consecutive true flags as (first, last) indices.
		std::vector<std::pair<std::size_t, std::size_t>> Runs(const std::vector<bool>& flags)
		{
			std::vector<std::pair<std::size_t, std::size_t>> runs;

			for (std::size_t i = 0; i < flags.size(); ++i)
			{
				if (!flags[i])
				{
					continue;
				}

				if (!runs.empty() && runs.back().second + 1 == i)
				{
					runs.back().second = i;
				}
				else
				{
					runs.push_back({ i, i });
				}
			}

			return runs;
		}

		float Correlation(std::span<const float> a, std::span<const float> b, float minSpread)
		{
			const auto n = static_cast<float>(a.size());
			float ma = 0.0f;
			float mb = 0.0f;

			for (std::size_t i = 0; i < a.size(); ++i)
			{
				ma += a[i];
				mb += b[i];
			}

			ma /= n;
			mb /= n;
			float cov = 0.0f;
			float va = 0.0f;
			float vb = 0.0f;

			for (std::size_t i = 0; i < a.size(); ++i)
			{
				cov += (a[i] - ma) * (b[i] - mb);
				va += (a[i] - ma) * (a[i] - ma);
				vb += (b[i] - mb) * (b[i] - mb);
			}

			// Both must actually vary: a steady pan past a still subject is not tracking.
			if (std::sqrt(va / n) < minSpread || std::sqrt(vb / n) < minSpread)
			{
				return 0.0f;
			}

			return cov / std::sqrt(va * vb);
		}

		// Samples the sequence every frame into shots (same clip, same camera, contiguous).
		std::vector<LintShot> SampleShots(const EditProject& project, const EditSequence& sequence, const CameraLintDesc& desc, double fps,
			std::vector<std::string>& warnings)
		{
			std::vector<LintShot> shots;
			std::set<ClipId> warned;
			auto count = static_cast<std::size_t>(std::floor(sequence.Length() * fps));
			const auto first = static_cast<std::size_t>(std::max(0.0, std::floor(desc.From * fps)));

			if (desc.To > desc.From)
			{
				count = std::min(count, static_cast<std::size_t>(std::max(0.0, std::ceil(desc.To * fps))));
			}

			bool open = false;

			for (std::size_t k = first; k < count; ++k)
			{
				const double t = (static_cast<double>(k) + 0.5) / fps;
				const EditHit hit = ResolveVideo(project, sequence, t);
				ReplayPlayer* player = hit.Clip && desc.Player ? desc.Player(*hit.Clip) : nullptr;

				if (!player)
				{
					if (hit.Clip && warned.insert(hit.Clip->Id).second)
					{
						warnings.push_back("clip " + std::to_string(hit.Clip->Id) + ": no player, not checked");
					}

					open = false;
					continue;
				}

				const ReplayView view = player->Peek(hit.Source);

				if (!view.Camera.Valid)
				{
					open = false;
					continue;
				}

				if (!open || shots.back().Clip != hit.Clip || shots.back().Camera != view.Camera.Camera)
				{
					LintShot shot;
					shot.Clip = hit.Clip;
					shot.Camera = view.Camera.Camera;
					shot.Subject = desc.Subject ? desc.Subject(*hit.Clip, shot.Camera) : DefaultSubject(*hit.Clip, shot.Camera);
					shots.push_back(std::move(shot));
					open = true;
				}

				LintShot& shot = shots.back();
				LintFrame frame;
				frame.Time = t;
				frame.Source = hit.Source;
				frame.Position = view.Camera.Position;
				frame.Rotation = view.Camera.Rotation;

				if (shot.Subject != NoNode)
				{
					const NodeState* node = FindNode(view.Nodes, shot.Subject);
					frame.HasSubject = node != nullptr;

					if (node)
					{
						frame.Subject = WorldPosition(view.Nodes, *node);
					}

					frame.SubjectProblem = desc.SubjectState ? desc.SubjectState(*hit.Clip, shot.Subject, node, hit.Source) : std::string();

					if (frame.SubjectProblem.empty() && !node)
					{
						frame.SubjectProblem = "missing";
					}
				}

				frame.WorldReady = !desc.WorldReady || desc.WorldReady(*hit.Clip, frame.Position, hit.Source);
				shot.Frames.push_back(std::move(frame));
			}

			return shots;
		}

		void CheckMotion(const LintShot& shot, CameraShotLint& out, const CameraLintDesc& desc, double fps, bool dipAllowed)
		{
			const auto& f = shot.Frames;
			const std::size_t n = f.size();

			if (n < 2)
			{
				return;
			}

			// Per interval i (frames i, i + 1).
			std::vector<float> travel(n - 1);
			std::vector<float> turn(n - 1);

			for (std::size_t i = 0; i + 1 < n; ++i)
			{
				travel[i] = A::Length(A::Sub(f[i + 1].Position, f[i].Position)) * static_cast<float>(fps);
				turn[i] = AngleBetween(f[i].Rotation, f[i + 1].Rotation) * static_cast<float>(fps);
			}

			const float peakTravel = *std::max_element(travel.begin(), travel.end());
			const float peakTurn = *std::max_element(turn.begin(), turn.end());
			out.PeakSpeed = peakTravel;
			out.PeakTurn = peakTurn * 57.29578f;
			const bool byTravel = peakTravel >= peakTurn * desc.ReferenceDistance;
			out.Carrier = byTravel ? "travel" : "turn";
			const std::vector<float>& speed = byTravel ? travel : turn;
			const float peak = byTravel ? peakTravel : peakTurn;
			const float scale = byTravel ? 1.0f : desc.ReferenceDistance; // To travel units.
			const double from = f.front().Time;
			const double to = f.back().Time;
			const bool recorded = shot.Camera.empty() && !desc.LintRecordedMotion;

			if (recorded)
			{
				return;
			}

			if (peak * scale < Still)
			{
				out.Issues.push_back({ "speed_floor", from, to, 0.0f, "the camera does not move" });
				return;
			}

			// edge_speed: never from rest at the first frame or to rest at the last (into an effect
			// transition the last few frames may dip, so the frame before the dip counts).
			const float edgeMin = desc.EdgeSpeed * peak * (1.0f - 1.0e-3f);

			if (speed.front() < edgeMin)
			{
				out.Issues.push_back({ "edge_speed", f[0].Time, f[1].Time, speed.front() / peak,
					"starts at " + Fixed(speed.front() / peak * 100.0f, 0) + "% of the shot's peak (from rest; want " +
						Fixed(desc.EdgeSpeed * 100.0f, 0) + "%)" });
			}

			const std::size_t dip = dipAllowed ? std::min<std::size_t>(desc.EdgeDipFrames, speed.size() - 1) : 0;
			const float end = speed[speed.size() - 1 - dip];

			if (end < edgeMin)
			{
				out.Issues.push_back({ "edge_speed", f[n - 2].Time, f[n - 1].Time, end / peak,
					"ends at " + Fixed(end / peak * 100.0f, 0) + "% of the shot's peak (to rest; want " +
						Fixed(desc.EdgeSpeed * 100.0f, 0) + "%" +
						(dipAllowed ? " before the transition's dip)" : ", or a whip, zoom blur or flash after it)") });
			}

			// speed_floor away from the edges.
			const std::size_t edge = desc.EdgeFrames;
			std::vector<bool> slow(speed.size(), false);

			for (std::size_t i = edge; i + edge < speed.size(); ++i)
			{
				slow[i] = speed[i] < desc.SpeedFloor * peak;
			}

			for (const auto& [a, b] : Runs(slow))
			{
				const float lowest = *std::min_element(speed.begin() + a, speed.begin() + b + 1) / peak;
				out.Issues.push_back({ "speed_floor", f[a].Time, f[b + 1].Time, lowest,
					"speed down to " + Fixed(lowest * 100.0f, 0) + "% of the shot's peak" });
			}

			// multi_move: acceleration of the (lightly smoothed) speed changing sign more than once.
			const auto half = static_cast<std::size_t>(std::max(1.0, std::round(fps * 0.05)));
			std::vector<float> smooth(speed.size());

			for (std::size_t i = 0; i < speed.size(); ++i)
			{
				const std::size_t a = i >= half ? i - half : 0;
				const std::size_t b = std::min(speed.size() - 1, i + half);
				float sum = 0.0f;

				for (std::size_t j = a; j <= b; ++j)
				{
					sum += speed[j];
				}

				smooth[i] = sum / static_cast<float>(b - a + 1);
			}

			std::vector<float> accel;

			for (std::size_t i = edge; i + 1 + edge < smooth.size(); ++i)
			{
				accel.push_back((smooth[i + 1] - smooth[i]) * static_cast<float>(fps));
			}

			if (!accel.empty())
			{
				float maxAccel = 0.0f;

				for (const float a : accel)
				{
					maxAccel = std::max(maxAccel, std::abs(a));
				}

				const auto duration = static_cast<float>(std::max(to - from, 1.0 / fps));
				const float threshold = std::max(0.1f * maxAccel, 0.25f * peak / duration);
				int sign = 0;
				int changes = 0;
				std::string at;

				for (std::size_t i = 0; i < accel.size(); ++i)
				{
					const int s = accel[i] > threshold ? 1 : accel[i] < -threshold ? -1 : 0;

					if (s != 0 && sign != 0 && s != sign)
					{
						++changes;
						at += (at.empty() ? "" : ", ") + Fixed(f[i + edge].Time);
					}

					sign = s != 0 ? s : sign;
				}

				if (changes > 1)
				{
					out.Issues.push_back({ "multi_move", from, to, static_cast<float>(changes),
						"acceleration changes sign " + std::to_string(changes) + " times (at " + at + "): more than one move" });
				}
			}

			// tracking: the look turning with the subject's angular motion.
			const auto window = static_cast<std::size_t>(std::max(3.0, std::round(desc.TrackingWindow * fps)));

			if (shot.Subject != NoNode && n > window)
			{
				std::vector<float> look(n - 1, 0.0f);
				std::vector<float> subject(n - 1, 0.0f);
				std::vector<bool> valid(n - 1, false);

				for (std::size_t i = 0; i + 1 < n; ++i)
				{
					if (!f[i].HasSubject || !f[i + 1].HasSubject)
					{
						continue;
					}

					const Vec3 d0 = A::Rotate(f[i].Rotation, { 0.0f, 0.0f, -1.0f });
					const Vec3 d1 = A::Rotate(f[i + 1].Rotation, { 0.0f, 0.0f, -1.0f });
					const Vec3 s0 = Normalized(A::Sub(f[i].Subject, f[i].Position));
					const Vec3 s1 = Normalized(A::Sub(f[i + 1].Subject, f[i + 1].Position));
					look[i] = AngleBetween(d0, d1) * static_cast<float>(fps);
					subject[i] = AngleBetween(s0, s1) * static_cast<float>(fps);
					valid[i] = true;
				}

				std::vector<bool> tracking(n - 1, false);
				float strongest = 0.0f;
				constexpr float spread = 0.035f; // About 2 degrees per second.

				for (std::size_t i = 0; i + window <= look.size(); ++i)
				{
					if (!std::all_of(valid.begin() + i, valid.begin() + i + window,
							[](bool v)
							{
								return v;
							}))
					{
						continue;
					}

					const float r = Correlation({ look.data() + i, window }, { subject.data() + i, window }, spread);

					if (r > desc.TrackingCorrelation)
					{
						std::fill(tracking.begin() + i, tracking.begin() + i + window, true);
						strongest = std::max(strongest, r);
					}
				}

				for (const auto& [a, b] : Runs(tracking))
				{
					out.Issues.push_back({ "tracking", f[a].Time, f[b + 1].Time, strongest,
						"the look follows the subject (correlation " + Fixed(strongest) + "): frame an area, not a player" });
				}
			}
		}

		void CheckSubjectAndWorld(const LintShot& shot, CameraShotLint& out, const CameraLintDesc& desc)
		{
			const auto& f = shot.Frames;

			if (shot.Subject != NoNode)
			{
				std::vector<bool> bad(f.size(), false);
				std::string reason;

				for (std::size_t i = 0; i < f.size(); ++i)
				{
					if (!f[i].SubjectProblem.empty())
					{
						bad[i] = true;
						reason = reason.empty() ? f[i].SubjectProblem : reason;
					}
				}

				for (const auto& [a, b] : Runs(bad))
				{
					out.Issues.push_back({ "subject_invalid", f[a].Time, f[b].Time, 0.0f,
						"subject " + std::to_string(shot.Subject) + " " + (f[a].SubjectProblem.empty() ? reason : f[a].SubjectProblem) });
				}

				for (std::size_t i = 0; i + 1 < f.size(); ++i)
				{
					if (!f[i].HasSubject || !f[i + 1].HasSubject)
					{
						continue;
					}

					const float jump = A::Length(A::Sub(f[i + 1].Subject, f[i].Subject));

					if (jump > desc.TeleportDistance)
					{
						out.Issues.push_back({ "subject_invalid", f[i].Time, f[i + 1].Time, jump,
							"subject " + std::to_string(shot.Subject) + " teleports " + Fixed(jump, 1) + " units" });
					}
				}
			}

			std::vector<bool> empty(f.size(), false);

			for (std::size_t i = 0; i < f.size(); ++i)
			{
				empty[i] = !f[i].WorldReady;
			}

			for (const auto& [a, b] : Runs(empty))
			{
				out.Issues.push_back({ "empty_world", f[a].Time, f[b].Time, 0.0f, "the camera is in unloaded or empty world" });
			}
		}

		Vec3 EdgeVelocity(const std::vector<LintFrame>& f, bool atEnd, double fps)
		{
			if (f.size() < 2)
			{
				return {};
			}

			const LintFrame& a = atEnd ? f[f.size() - 2] : f[0];
			const LintFrame& b = atEnd ? f[f.size() - 1] : f[1];
			return A::Scale(A::Sub(b.Position, a.Position), static_cast<float>(fps));
		}

		float EdgeTurn(const std::vector<LintFrame>& f, bool atEnd, double fps)
		{
			if (f.size() < 2)
			{
				return 0.0f;
			}

			const LintFrame& a = atEnd ? f[f.size() - 2] : f[0];
			const LintFrame& b = atEnd ? f[f.size() - 1] : f[1];
			return AngleBetween(a.Rotation, b.Rotation) * static_cast<float>(fps);
		}

		double FpsOf(const EditSequence& sequence, const CameraLintDesc& desc)
		{
			const double fps = desc.Fps > 0.0 ? desc.Fps : sequence.Fps;
			return std::clamp(fps > 0.0 ? fps : 30.0, 1.0, 240.0);
		}

	} // namespace

	std::size_t CameraLintReport::IssueCount() const
	{
		std::size_t count = 0;

		for (const CameraShotLint& shot : Shots)
		{
			count += shot.Issues.size();
		}

		return count;
	}

	CameraLintReport LintCameras(const EditProject& project, const EditSequence& sequence, const CameraLintDesc& desc)
	{
		CameraLintReport report;
		const double fps = FpsOf(sequence, desc);
		const std::vector<LintShot> shots = SampleShots(project, sequence, desc, fps, report.Warnings);

		for (std::size_t s = 0; s < shots.size(); ++s)
		{
			const LintShot& shot = shots[s];
			CameraShotLint out;
			out.Clip = shot.Clip->Id;
			out.Camera = shot.Camera;
			out.Start = shot.Frames.front().Time - 0.5 / fps;
			out.End = shot.Frames.back().Time + 0.5 / fps;
			out.StartVelocity = EdgeVelocity(shot.Frames, false, fps);
			out.EndVelocity = EdgeVelocity(shot.Frames, true, fps);
			bool dipAllowed = false;

			if (s + 1 < shots.size())
			{
				const LintShot& next = shots[s + 1];
				const TransitionKind kind = next.Clip != shot.Clip ? next.Clip->Enter.Kind : TransitionKind::Cut;
				dipAllowed = kind == TransitionKind::WhipPan || kind == TransitionKind::ZoomBlur || kind == TransitionKind::Flash;
			}

			CheckMotion(shot, out, desc, fps, dipAllowed);
			CheckSubjectAndWorld(shot, out, desc);

			// cut_mismatch against the shot before, when it ends where this one starts and no
			// transition covers the cut.
			if (s > 0)
			{
				const LintShot& before = shots[s - 1];
				const bool contiguous = std::abs(shot.Frames.front().Time - before.Frames.back().Time - 1.0 / fps) < 0.25 / fps;
				const bool covered = before.Clip != shot.Clip && shot.Clip->Enter.Kind != TransitionKind::Cut;
				const bool authored = !(before.Camera.empty() && shot.Camera.empty()) || desc.LintRecordedMotion;

				if (contiguous && !covered && authored && before.Frames.size() >= 2 && shot.Frames.size() >= 2)
				{
					const CameraShotLint& previous = report.Shots.back();
					const double cut = out.Start;
					std::string why;
					float value = 0.0f;

					if (previous.Carrier == "turn")
					{
						const float a = EdgeTurn(before.Frames, true, fps) * desc.ReferenceDistance;
						const float b = EdgeTurn(shot.Frames, false, fps) * desc.ReferenceDistance;

						if ((a < Still) != (b < Still) ||
							(a >= Still && b >= Still && std::max(a, b) > desc.MatchSpeedRatio * std::min(a, b)))
						{
							value = std::max(a, b) / std::max(std::min(a, b), 1.0e-4f);
							why = "turn rate " + Fixed(a / desc.ReferenceDistance * 57.29578f, 0) + " -> " +
								Fixed(b / desc.ReferenceDistance * 57.29578f, 0) + " deg/s";
						}
					}
					else
					{
						const float a = A::Length(previous.EndVelocity);
						const float b = A::Length(out.StartVelocity);
						const float angle = a >= Still && b >= Still
							? AngleBetween(Normalized(previous.EndVelocity), Normalized(out.StartVelocity)) * 57.29578f
							: 0.0f;

						if ((a < Still) != (b < Still) ||
							(a >= Still && b >= Still && std::max(a, b) > desc.MatchSpeedRatio * std::min(a, b)))
						{
							value = std::max(a, b) / std::max(std::min(a, b), 1.0e-4f);
							why = "speed " + Fixed(a) + " -> " + Fixed(b) + " units/s";
						}
						else if (angle > desc.MatchAngle)
						{
							value = angle;
							why = "direction turns " + Fixed(angle, 0) + " deg";
						}
					}

					if (!why.empty())
					{
						out.Issues.push_back({ "cut_mismatch", cut, cut, value, why + " at the cut with no transition" });
					}
				}
			}

			report.Shots.push_back(std::move(out));
		}

		return report;
	}

	std::string FormatCameraLint(const CameraLintReport& report)
	{
		std::ostringstream out;
		out << "camera lint: " << report.IssueCount() << " issue(s) in " << report.Shots.size() << " shot(s)\n";

		for (const CameraShotLint& shot : report.Shots)
		{
			if (shot.Issues.empty())
			{
				continue;
			}

			out << "  " << Fixed(shot.Start, 3) << "-" << Fixed(shot.End, 3) << " #" << shot.Clip << " "
				<< (shot.Camera.empty() ? std::string("recorded") : "cam " + shot.Camera) << ":";

			for (const CameraLintIssue& issue : shot.Issues)
			{
				out << " " << issue.Check << " " << Fixed(issue.From) << (issue.To > issue.From ? "-" + Fixed(issue.To) : std::string())
					<< " (" << issue.Detail << ");";
			}

			out << "\n";
		}

		for (const std::string& warning : report.Warnings)
		{
			out << "  warning: " << warning << "\n";
		}

		return out.str();
	}

	void SingleMove(EditProject& project, EditSequence& sequence, ClipId id, const std::string& camera, const std::vector<Vec3>& points,
		const std::vector<Vec3>& lookAt, float minSpeed)
	{
		(void)project;
		EditTrack* track = nullptr;
		EditClip* clip = sequence.FindClip(id, &track);

		if (!clip)
		{
			throw EditError("no clip " + std::to_string(id));
		}

		if (track->Kind != TrackKind::Video || clip->Source.empty() || clip->Source.starts_with("seq:"))
		{
			throw EditError("cameras are on recording clips");
		}

		if (clip->Freeze)
		{
			throw EditError("a frozen clip cannot move its camera");
		}

		if (points.size() < 3 || points.size() > 6)
		{
			throw EditError("a single move takes 3 to 6 points");
		}

		if (!lookAt.empty() && lookAt.size() != 1 && lookAt.size() != points.size())
		{
			throw EditError("lookAt takes no point, one point, or one per path point");
		}

		if (camera.empty())
		{
			throw EditError("give the camera a name");
		}

		const double s0 = clip->SourceAt(clip->Start);
		const double s1 = clip->SourceAt(clip->End());
		// The Bezier progress whose slowest frames (the ends) run at minSpeed of the middle:
		// end slope 3a against middle slope 1.5 (1 - a).
		const float m = std::clamp(minSpeed, 0.05f, 1.0f);
		const float a = m / (2.0f + m);
		const auto profile = [&](Track<float>& progress)
		{
			progress = {};
			const std::size_t i0 = progress.Set(s0, 0.0f, Ease::Bezier);
			progress.Set(s1, 1.0f, Ease::Bezier);
			(void)i0;

			for (TrackKey<float>& key : progress.Keys)
			{
				key.OutHandle = { 1.0f / 3.0f, a };
				key.InHandle = { -1.0f / 3.0f, -a };
			}
		};

		const std::string pathName = camera + "-move";
		CameraPath path;
		path.Kind = PathKind::Centripetal;

		for (const Vec3& p : points)
		{
			path.Points.push_back({ p, {}, {} });
		}

		if (!path.IsFinite())
		{
			throw EditError("path points must be finite");
		}

		clip->Project.Paths[pathName] = std::move(path);
		CameraRig& rig = clip->Project.Cameras[camera];
		rig.Name = camera;
		rig.Position = {};
		rig.Path = pathName;
		profile(rig.Progress);
		rig.OrbitNode = NoNode;
		rig.OrbitCenter = {};

		if (lookAt.size() == 1)
		{
			rig.Aim = CameraAim::Point;
			rig.LookAt = {};
			rig.LookAt.Set(std::min(s0, s1), lookAt.front());
		}
		else if (lookAt.size() == points.size())
		{
			const std::string lookName = camera + "-look";
			CameraPath look;
			look.Kind = PathKind::Centripetal;

			for (const Vec3& p : lookAt)
			{
				look.Points.push_back({ p, {}, {} });
			}

			clip->Project.Paths[lookName] = std::move(look);
			rig.Aim = CameraAim::Path;
			rig.LookPath = lookName;
			profile(rig.LookProgress);
		}

		// The clip shows this camera from its first frame to its last.
		const double low = std::min(s0, s1);
		const double high = std::max(s0, s1);
		std::erase_if(clip->Project.Cuts,
			[&](const CameraCut& cut)
			{
				return cut.Time >= low - 1.0e-6 && cut.Time <= high + 1.0e-6;
			});
		clip->Project.SetCut(low, camera);
	}

	void MatchCut(EditProject& project, EditSequence& sequence, ClipId id, const CameraLintDesc& desc)
	{
		EditClip* clip = sequence.FindClip(id);

		if (!clip)
		{
			throw EditError("no clip " + std::to_string(id));
		}

		if (clip->Speed <= 0.0 || clip->Freeze)
		{
			throw EditError("match_cut needs a clip playing forward");
		}

		const double fps = FpsOf(sequence, desc);
		const double start = clip->Start;

		if (start < 2.0 / fps)
		{
			throw EditError("nothing before the clip to match");
		}

		// The previous camera's last two frames.
		Vec3 before[2];

		for (int i = 0; i < 2; ++i)
		{
			const double t = start - (2 - i - 0.5) / fps;
			const EditHit hit = ResolveVideo(project, sequence, t);
			ReplayPlayer* player = hit.Clip && desc.Player ? desc.Player(*hit.Clip) : nullptr;

			if (!hit.Clip || hit.Clip->Id == id || !player)
			{
				throw EditError("no camera to match before the clip (or no player for it)");
			}

			const ReplayView view = player->Peek(hit.Source);

			if (!view.Camera.Valid)
			{
				throw EditError("the camera before the clip has no pose");
			}

			before[i] = view.Camera.Position;
		}

		const Vec3 velocity = A::Scale(A::Sub(before[1], before[0]), static_cast<float>(fps));
		const float speed = A::Length(velocity);
		const auto active = clip->Project.ActiveCamera(clip->SourceAt(start + 0.5 / fps));

		if (!active || active->empty() || !clip->Project.Cameras.contains(*active))
		{
			throw EditError("the clip shows no camera of its own (camera.single_move first)");
		}

		CameraRig& rig = clip->Project.Cameras[*active];
		const auto path = clip->Project.Paths.find(rig.Path);

		if (rig.Path.empty() || path == clip->Project.Paths.end() || rig.Progress.Keys.size() < 2 || path->second.Points.size() < 2)
		{
			throw EditError("the clip's camera does not follow a path (camera.single_move first)");
		}

		CameraPath& p = path->second;

		// Direction: the path leaves its first point along the incoming velocity.
		if (speed >= Still)
		{
			if (p.Kind != PathKind::Bezier)
			{
				p.AutoTangents();
				p.Kind = PathKind::Bezier;
			}

			const float handle = std::max(A::Length(p.Points[0].OutTangent), 0.1f);
			p.Points[0].OutTangent = A::Scale(Normalized(velocity), handle);
			p.Invalidate();
		}

		// Speed: the first progress segment's start slope.
		TrackKey<float>& first = rig.Progress.Keys[0];
		const TrackKey<float>& second = rig.Progress.Keys[1];
		const double span = second.Time - first.Time;
		const float change = second.Data - first.Data;
		const float length = p.Length();

		if (!(span > 0.0) || std::abs(change) < 1.0e-6f || length < 1.0e-4f)
		{
			throw EditError("the clip's path or progress is degenerate");
		}

		first.Interp = Ease::Bezier;
		const float x = std::clamp(first.OutHandle[0], 0.05f, 1.0f);
		// Units per timeline second at the start = length * change * (y / x) / span * speed.
		const float y = static_cast<float>(speed * x * span / (length * std::abs(change) * clip->Speed));
		first.OutHandle = { x, std::clamp(y, 0.0f, 0.95f) };
	}

} // namespace Swim::Replay

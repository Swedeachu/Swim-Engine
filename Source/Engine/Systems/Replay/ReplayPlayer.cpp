#include "Engine/Systems/Replay/ReplayPlayer.h"

#include "Engine/Logging/Log.h"
#include "Engine/Systems/Replay/ReplayFx.h"
#include "Engine/Systems/Replay/ReplayMotion.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <functional>
#include <limits>
#include <optional>
#include <string_view>
#include <utility>

namespace Swim::Replay
{

	namespace
	{

		auto LowerBound(std::vector<NodeState>& nodes, NodeId id)
		{
			return std::lower_bound(nodes.begin(), nodes.end(), id,
				[](const NodeState& n, NodeId k)
				{
					return n.Id < k;
				});
		}

		const NodeState* FindIn(const std::vector<NodeState>& nodes, NodeId id)
		{
			const auto found = std::lower_bound(nodes.begin(), nodes.end(), id,
				[](const NodeState& n, NodeId k)
				{
					return n.Id < k;
				});
			return found != nodes.end() && found->Id == id ? &*found : nullptr;
		}

		// Translation and rotation only: cameras follow a node without its scale.
		Transform Rigid(const Transform& t)
		{
			Transform out = t;
			out.Scale = { 1.0f, 1.0f, 1.0f };
			return out;
		}

		bool IsFinitePose(const CameraPose& pose)
		{
			const auto finite = [](float v)
			{
				return std::isfinite(v);
			};
			const float q = pose.Rotation[0] * pose.Rotation[0] + pose.Rotation[1] * pose.Rotation[1] +
				pose.Rotation[2] * pose.Rotation[2] + pose.Rotation[3] * pose.Rotation[3];
			return std::all_of(pose.Position.begin(), pose.Position.end(), finite) &&
				std::all_of(pose.Rotation.begin(), pose.Rotation.end(), finite) && q > 0.5f && q < 2.0f && finite(pose.Fov) &&
				finite(pose.FocusDistance) && finite(pose.Aperture);
		}

		using NodeWorld = std::function<std::optional<Transform>(NodeId)>;

		struct RigSample
		{
			CameraPose Pose;
			std::optional<Vec3> Target; // The point the rig looks at, when it aims at one.
			float Roll = 0.0f;
		};

		// The integral of a track from its first key to time (constant before and after the keys;
		// midpoint sums per segment, exact for step keys).
		double TrackIntegral(const Track<float>& track, double time);

		// Handheld sway on a rig's finished (damped) pose; an exact no-op when every amplitude
		// is zero. turnRate (degrees per second) and travelRate (metres per second) are the
		// rig's own motion for SwayReact.
		void ApplySway(const CameraRig& r, double time, float turnRate, float travelRate, CameraPose& pose)
		{
			const auto finite = [](float v)
			{
				return std::isfinite(v) ? v : 0.0f;
			};
			Vec3 rotation = r.SwayRotation.Evaluate(time).value_or(Vec3{ 0.0f, 0.0f, 0.0f });
			float position = std::max(finite(r.SwayPosition.Evaluate(time).value_or(0.0f)), 0.0f);
			const float react = std::max(finite(r.SwayReact.Evaluate(time).value_or(0.0f)), 0.0f);

			for (float& a : rotation)
			{
				a = std::max(finite(a), 0.0f) + react * turnRate / 90.0f;
			}

			position += react * travelRate * 0.01f;

			if (rotation == Vec3{ 0.0f, 0.0f, 0.0f } && position == 0.0f)
			{
				return;
			}

			// Phase is the integral of the frequency, so keying it never jumps the noise.
			const double phase = r.SwayFrequency.Empty() ? 0.5 * time : TrackIntegral(r.SwayFrequency, time);
			const std::uint32_t seed = r.SwaySeed * 6u;
			constexpr float ToRadians = 3.14159265f / 180.0f;
			const Quat pitch = Animation::FromAxisAngle({ 1.0f, 0.0f, 0.0f }, rotation[0] * LayeredNoise(phase, seed + 0u, 3) * ToRadians);
			const Quat yaw = Animation::FromAxisAngle({ 0.0f, 1.0f, 0.0f }, rotation[1] * LayeredNoise(phase, seed + 1u, 3) * ToRadians);
			const Quat roll = Animation::FromAxisAngle({ 0.0f, 0.0f, -1.0f }, rotation[2] * LayeredNoise(phase, seed + 2u, 3) * ToRadians);
			const Vec3 offset{ position * LayeredNoise(phase, seed + 3u, 3), position * LayeredNoise(phase, seed + 4u, 3),
				position * LayeredNoise(phase, seed + 5u, 3) };
			pose.Position = Animation::Add(pose.Position, Animation::Rotate(pose.Rotation, offset));
			pose.Rotation =
				Animation::Normalize(Animation::Multiply(pose.Rotation, Animation::Multiply(yaw, Animation::Multiply(pitch, roll))));
		}

		double TrackIntegral(const Track<float>& track, double time)
		{
			const auto& keys = track.Keys;

			if (keys.empty() || !std::isfinite(time))
			{
				return 0.0;
			}

			if (time <= keys.front().Time)
			{
				return double(keys.front().Data) * (time - keys.front().Time);
			}

			constexpr int Steps = 32;
			double sum = 0.0;

			for (std::size_t i = 0; i + 1 < keys.size() && keys[i].Time < time; ++i)
			{
				const double a = keys[i].Time;
				const double b = std::min(keys[i + 1].Time, time);
				const double h = (b - a) / Steps;

				for (int k = 0; k < Steps; ++k)
				{
					sum += double(track.Evaluate(a + (k + 0.5) * h).value_or(0.0f)) * h;
				}
			}

			if (time > keys.back().Time)
			{
				sum += double(keys.back().Data) * (time - keys.back().Time);
			}

			return sum;
		}

		// A critically damped spring toward goal over dt with the half-life (0: at the goal).
		void Spring(Vec3& x, Vec3& v, const Vec3& goal, float halfLife, double dt)
		{
			if (!(halfLife > 0.0f))
			{
				x = goal;
				v = { 0.0f, 0.0f, 0.0f };
				return;
			}

			const double y = 2.0 * 0.69314718056 / halfLife;
			const double e = std::exp(-y * dt);

			for (int i = 0; i < 3; ++i)
			{
				const double j0 = double(x[i]) - goal[i];
				const double j1 = double(v[i]) + j0 * y;
				x[i] = float(e * (j0 + j1 * dt) + goal[i]);
				v[i] = float(e * (double(v[i]) - j1 * y * dt));
			}
		}

		std::optional<Transform> WorldIn(const std::vector<NodeState>& nodes, NodeId id)
		{
			const NodeState* node = FindIn(nodes, id);

			if (!node)
			{
				return std::nullopt;
			}

			Transform world = node->Pose;
			NodeId parent = node->Parent;

			for (int depth = 0; parent != NoNode && depth < 64; ++depth)
			{
				const NodeState* p = FindIn(nodes, parent);

				if (!p)
				{
					break;
				}

				world = Compose(p->Pose, world);
				parent = p->Parent;
			}

			return world;
		}

		// A camera rig (or a shot's path) at a timeline time, with node poses from world.
		RigSample EvaluateRig(const ReplayProject& project, const CameraRig& r, const Shot* shot, const CameraPath* shotPath, double time,
			float recordedFov, const NodeWorld& world)
		{
			RigSample out;
			CameraPose& pose = out.Pose;
			const float roll = r.Roll.Evaluate(time).value_or(0.0f);
			Transform frame;

			if (const auto relative = r.RelativeTo != NoNode ? world(r.RelativeTo) : std::nullopt)
			{
				frame = Rigid(*relative);

				if (!r.FollowRotation)
				{
					frame.Rotation = Animation::IdentityQuat;
				}
			}

			const auto pathOf = [&](const std::string& name) -> const CameraPath*
			{
				const auto found = name.empty() ? project.Paths.end() : project.Paths.find(name);
				return found == project.Paths.end() || found->second.Points.empty() ? nullptr : &found->second;
			};

			Vec3 local = r.Position.Evaluate(time).value_or(Vec3{ 0.0f, 0.0f, 0.0f });
			Vec3 travel{ 0.0f, 0.0f, -1.0f };

			if (shotPath)
			{
				const float progress = shot->ProgressAt(time);
				local = shotPath->Sample(progress);
				travel = shotPath->Direction(progress);

				if (shot->ProgressTo < shot->ProgressFrom)
				{
					travel = Animation::Scale(travel, -1.0f);
				}
			}
			else if (const CameraPath* path = pathOf(r.Path))
			{
				const float progress = r.Progress.Evaluate(time).value_or(0.0f);
				local = path->Sample(progress);
				travel = path->Direction(progress);
			}

			pose.Position = Compose(frame, Transform{ local }).Position;
			std::optional<Vec3> orbitTarget;

			if (r.IsOrbit())
			{
				Vec3 center = r.OrbitCenter.Evaluate(time).value_or(Vec3{ 0.0f, 0.0f, 0.0f });

				if (const auto node = r.OrbitNode != NoNode ? world(r.OrbitNode) : std::nullopt)
				{
					center = Animation::Add(node->Position, center);
				}

				const double angle =
					(r.OrbitAngle.Evaluate(time).value_or(0.0f) + TrackIntegral(r.OrbitSpeed, time)) * 3.14159265358979 / 180.0;
				const float radius = r.OrbitRadius.Evaluate(time).value_or(4.0f);
				const float height = r.OrbitHeight.Evaluate(time).value_or(1.5f);
				pose.Position = Animation::Add(center, Vec3{ float(std::sin(angle)) * radius, height, float(std::cos(angle)) * radius });
				travel = Animation::Sub(center, pose.Position);
				orbitTarget = Animation::Add(center, r.LookAtOffset);
			}

			CameraAim aim = r.Aim;

			if (aim == CameraAim::Auto)
			{
				if (r.LookAtNode != NoNode)
				{
					aim = CameraAim::Node;
				}
				else if (!r.LookAt.Empty())
				{
					aim = CameraAim::Point;
				}
				else if (!r.LookPath.empty())
				{
					aim = CameraAim::Path;
				}
				else if (!r.LookDirection.Empty())
				{
					aim = CameraAim::Direction;
				}
				else
				{
					aim = !r.Rotation.Empty() || !shotPath ? CameraAim::Rotation : CameraAim::Direction;
				}
			}

			std::optional<Vec3> target;
			const bool lookAtOrbit = orbitTarget && r.Aim == CameraAim::Auto && aim != CameraAim::Node && aim != CameraAim::Point &&
				aim != CameraAim::Path && r.LookDirection.Empty();

			switch (lookAtOrbit ? CameraAim::Auto : aim)
			{
			case CameraAim::Auto:
				target = orbitTarget;
				break;
			case CameraAim::Node:
				if (const auto node = r.LookAtNode != NoNode ? world(r.LookAtNode) : std::nullopt)
				{
					target = Animation::Add(node->Position, r.LookAtOffset);
				}

				break;
			case CameraAim::Point:
				if (auto point = r.LookAt.Evaluate(time))
				{
					target = Compose(frame, Transform{ *point }).Position;
				}

				break;
			case CameraAim::Path:
				if (const CameraPath* look = pathOf(r.LookPath))
				{
					target = Compose(frame, Transform{ look->Sample(r.LookProgress.Evaluate(time).value_or(0.0f)) }).Position;
				}

				break;
			case CameraAim::Direction:
			{
				// A keyed direction, or along the path of travel without one.
				const Vec3 direction = r.LookDirection.Evaluate(time).value_or(travel);
				target = Animation::Add(pose.Position, Animation::Rotate(frame.Rotation, direction));
				break;
			}
			default:
				break;
			}

			if (target)
			{
				pose.Rotation = LookRotation(pose.Position, *target, roll);
				out.Target = target;
			}
			else
			{
				const Quat rotation = r.Rotation.Evaluate(time).value_or(Animation::IdentityQuat);
				pose.Rotation = Animation::Normalize(Animation::Multiply(frame.Rotation, rotation));

				if (roll != 0.0f)
				{
					pose.Rotation = Animation::Normalize(
						Animation::Multiply(pose.Rotation, Animation::FromAxisAngle({ 0.0f, 0.0f, -1.0f }, roll * 3.14159265f / 180.0f)));
				}
			}

			pose.Fov = r.Fov.Evaluate(time).value_or(recordedFov);
			pose.Aperture = r.Aperture.Evaluate(time).value_or(0.0f);

			if (const auto focus = r.FocusNode != NoNode ? world(r.FocusNode) : std::nullopt)
			{
				pose.FocusDistance = Animation::Length(Animation::Sub(focus->Position, pose.Position));
			}
			else
			{
				pose.FocusDistance = r.FocusDistance.Evaluate(time).value_or(0.0f);
			}

			out.Roll = roll;
			return out;
		}

		// Where a sample looks: its target, or ahead along its view direction.
		Vec3 AimPoint(const RigSample& s)
		{
			return s.Target.value_or(Animation::Add(s.Pose.Position, Animation::Rotate(s.Pose.Rotation, Vec3{ 0.0f, 0.0f, -10.0f })));
		}

		// The override rig's name (CameraPose::Camera while a camera override shows).
		constexpr std::string_view OverrideRig = "layer";

		// Moves every key of a rig to scale * time + offset (scale above 0 keeps their order).
		// Rates per second (orbit speed) scale with it so the motion matches the keys.
		void RetimeRig(CameraRig& rig, double scale, double offset)
		{
			const auto retime = [&](auto& track)
			{
				for (auto& k : track.Keys)
				{
					k.Time = scale * k.Time + offset;
					k.Anchor.reset();
				}
			};
			retime(rig.Position);
			retime(rig.Rotation);
			retime(rig.Progress);
			retime(rig.LookAt);
			retime(rig.LookDirection);
			retime(rig.LookProgress);
			retime(rig.Fov);
			retime(rig.Roll);
			retime(rig.FocusDistance);
			retime(rig.Aperture);
			retime(rig.OrbitCenter);
			retime(rig.OrbitRadius);
			retime(rig.OrbitHeight);
			retime(rig.OrbitAngle);
			retime(rig.OrbitSpeed);
			retime(rig.SwayRotation);
			retime(rig.SwayPosition);
			retime(rig.SwayFrequency);
			retime(rig.SwayReact);

			for (auto& k : rig.OrbitSpeed.Keys)
			{
				k.Data = static_cast<float>(k.Data / scale);
			}
		}

	} // namespace

	bool ReplayPlayer::Open(const std::filesystem::path& path, std::string* error)
	{
		Close();

		if (!reader.Open(path, error))
		{
			return false;
		}

		names = reader.GetNames();
		project = {};
		project.Recording = path.filename().string();
		Refresh();
		return true;
	}

	void ReplayPlayer::Close()
	{
		reader.Close();
		names = {};
		projectAssets.clear();
		projectAssetIds.clear();
		storedRecords.clear();
		time = 0.0;
		playing = false;
		frameA = SIZE_MAX;
		haveB = false;
		stateA.clear();
		stateB.clear();
		eventsB.clear();
		around = {};
		pendingEvents.clear();
		view = {};
		presented.clear();
		presentedEnvironment.clear();
		rigHistory = {};
		cameraOverride.reset();
	}

	void ReplayPlayer::SetSpeed(double newSpeed)
	{
		speed = std::clamp(newSpeed, -64.0, 64.0);
	}

	double ReplayPlayer::RecordingTimeAt(double timelineTime) const
	{
		return reader.GetStartTime() + project.ToRecordingTime(timelineTime);
	}

	double ReplayPlayer::TimelineTimeAt(double recordingTime) const
	{
		// The remap is monotonic in practice; bisect over the timeline.
		double low = 0.0;
		double high = std::max(GetLength(), 1.0e-6);

		for (int i = 0; i < 60; ++i)
		{
			const double mid = 0.5 * (low + high);
			(RecordingTimeAt(mid) < recordingTime ? low : high) = mid;
		}

		return high;
	}

	double ReplayPlayer::GetLength() const
	{
		if (project.Length)
		{
			return std::max(0.0, *project.Length);
		}

		const double duration = reader.GetDuration();

		if (project.TimeRemap.empty())
		{
			return duration;
		}

		const auto& [timeline, recording] = project.TimeRemap.back();
		return std::max(0.0, timeline + (duration - recording));
	}

	void ReplayPlayer::Seek(double newTime)
	{
		++discontinuities;
		time = std::clamp(newTime, 0.0, GetLength());
		pendingEvents.clear();
		Evaluate(RecordingTimeAt(time), false);
	}

	void ReplayPlayer::Step(int frames)
	{
		playing = false;

		if (reader.GetFrameCount() == 0)
		{
			return;
		}

		const auto current = static_cast<std::int64_t>(reader.FindFrame(RecordingTimeAt(time)));
		const auto target = std::clamp<std::int64_t>(current + frames, 0, static_cast<std::int64_t>(reader.GetFrameCount()) - 1);
		Seek(TimelineTimeAt(reader.GetFrameTime(static_cast<std::size_t>(target))));
	}

	const ReplayView& ReplayPlayer::Update(double dt)
	{
		bool forward = false;

		if (playing && dt > 0.0)
		{
			const double length = GetLength();
			const double before = time;
			time += dt * speed;
			forward = speed > 0.0;

			// Jump keys teleport forward playback (no events fire across the jump).
			if (const JumpKey* jump = forward ? project.JumpBetween(before, time) : nullptr)
			{
				time = jump->To + (time - jump->From);
				forward = false;
				++discontinuities;
				pendingEvents.clear();
			}

			if (time >= length || time <= 0.0)
			{
				time = std::clamp(time, 0.0, length);
				playing = false;
			}
		}

		Evaluate(RecordingTimeAt(time), forward);
		return view;
	}

	const ReplayView& ReplayPlayer::Refresh()
	{
		rigHistory = {}; // The project may have changed.
		Evaluate(RecordingTimeAt(time), false);
		return view;
	}

	ReplayView ReplayPlayer::Peek(double timelineTime)
	{
		// Everything Evaluate touches is put back, so playback and its events carry on.
		const double savedTime = time;
		ReplayView savedView = view;
		std::vector<ReplayEvent> savedPending = pendingEvents;
		const std::size_t savedFrame = frameA;
		std::vector<NodeState> savedA = stateA;
		std::vector<NodeState> savedB = stateB;
		std::vector<ReplayEvent> savedEventsB = eventsB;
		const bool savedHaveB = haveB;
		Around savedAround = around;

		time = std::isfinite(timelineTime) ? std::clamp(timelineTime, 0.0, GetLength()) : savedTime;
		pendingEvents.clear();
		Evaluate(RecordingTimeAt(time), false);
		ReplayView result = std::move(view);
		result.Events.clear();

		time = savedTime;
		view = std::move(savedView);
		pendingEvents = std::move(savedPending);
		frameA = savedFrame;
		stateA = std::move(savedA);
		stateB = std::move(savedB);
		eventsB = std::move(savedEventsB);
		haveB = savedHaveB;
		around = std::move(savedAround);
		return result;
	}

	void ReplayPlayer::LoadFrames(std::size_t frame, bool collectEvents)
	{
		if (frameA == frame)
		{
			return;
		}

		if (frameA != SIZE_MAX && frame > frameA && frame - frameA <= 512)
		{
			// Roll forward frame by frame, collecting the events crossed.
			for (std::size_t g = frameA + 1; g <= frame; ++g)
			{
				if (!haveB)
				{
					stateB = stateA;
					eventsB.clear();
					reader.ApplyFrame(g, stateB, &eventsB);
				}

				around.Prev.swap(stateA);
				stateA.swap(stateB);
				around.HavePrev = true;
				haveB = false;

				if (collectEvents)
				{
					pendingEvents.insert(pendingEvents.end(), eventsB.begin(), eventsB.end());
				}

				// The frame after the old B is decoded already: it becomes the next B.
				if (around.HaveNext)
				{
					stateB.swap(around.Next);
					eventsB.swap(around.NextEvents);
					haveB = true;
					around.HaveNext = false;
				}
			}
		}
		else
		{
			// A seek: the frame before is read first and the frame applied over it.
			around.HavePrev = frame > 0 && reader.ReadState(frame - 1, around.Prev);
			stateA.clear();

			if (around.HavePrev)
			{
				stateA = around.Prev;
				reader.ApplyFrame(frame, stateA);
			}
			else
			{
				reader.ReadState(frame, stateA);
			}

			haveB = false;
			around.HaveNext = false;
		}

		frameA = frame;

		if (!haveB && frame + 1 < reader.GetFrameCount())
		{
			stateB = stateA;
			eventsB.clear();
			haveB = reader.ApplyFrame(frame + 1, stateB, &eventsB);
		}

		if (!around.HaveNext && haveB && frame + 2 < reader.GetFrameCount())
		{
			around.Next = stateB;
			around.NextEvents.clear();
			around.HaveNext = reader.ApplyFrame(frame + 2, around.Next, &around.NextEvents);
		}
	}

	void ReplayPlayer::Evaluate(double recordingTime, bool collectEvents)
	{
		view.Time = time;
		view.RecordingTime = recordingTime;
		view.Nodes.clear();
		view.Environment.clear();

		if (reader.GetFrameCount() > 0)
		{
			const std::size_t frame = reader.FindFrame(recordingTime);
			LoadFrames(frame, collectEvents);
			float alpha = 0.0f;

			if (haveB)
			{
				const double a = reader.GetFrameTime(frame);
				const double b = reader.GetFrameTime(frame + 1);
				alpha = b > a ? static_cast<float>(std::clamp((recordingTime - a) / (b - a), 0.0, 1.0)) : 0.0f;
			}

			view.Nodes.reserve(stateA.size());
			// Knot times around the segment (NaN: no frame there).
			const double nan = std::numeric_limits<double>::quiet_NaN();
			const double before = around.HavePrev && frame > 0 ? reader.GetFrameTime(frame - 1) : nan;
			const double from = reader.GetFrameTime(frame);
			const double to = haveB ? reader.GetFrameTime(frame + 1) : nan;
			const double after = around.HaveNext ? reader.GetFrameTime(frame + 2) : nan;

			for (const auto& node : stateA)
			{
				NodeState out = node;
				const NodeState* next = haveB && alpha > 0.0f ? FindIn(std::as_const(stateB), node.Id) : nullptr;

				if (next && next->Kind == node.Kind && next->Parent == node.Parent)
				{
					out.Pose = Blend(node.Pose, next->Pose, alpha);
					const auto same = [&](const NodeState* other)
					{
						return other && other->Kind == node.Kind && other->Parent == node.Parent ? other : nullptr;
					};
					const NodeState* p = around.HavePrev ? same(FindIn(std::as_const(around.Prev), node.Id)) : nullptr;
					const NodeState* n = around.HaveNext ? same(FindIn(std::as_const(around.Next), node.Id)) : nullptr;
					out.Pose.Position = SmoothPosition(p ? &p->Pose.Position : nullptr, node.Pose.Position, next->Pose.Position,
						n ? &n->Pose.Position : nullptr, { before, from, to, after }, alpha);

					for (auto& prop : out.Props)
					{
						if (const Value* to = next->Find(prop.Key))
						{
							prop.Data = Blend(prop.Data, *to, alpha);
						}
					}
				}

				view.Nodes.push_back(std::move(out));
			}
		}

		view.Events.swap(pendingEvents);
		pendingEvents.clear();
		ApplyEdits();
		EvaluateCamera();

		for (const auto& [name, track] : project.Environment)
		{
			if (auto value = track.Evaluate(time))
			{
				view.Environment[name] = std::move(*value);
			}
		}
	}

	void ReplayPlayer::ApplyEdits()
	{
		for (const auto& [id, edit] : project.Nodes)
		{
			auto at = LowerBound(view.Nodes, id);

			if (edit.IsAdded())
			{
				if (at == view.Nodes.end() || at->Id != id)
				{
					NodeState node;
					node.Id = id;
					at = view.Nodes.insert(at, std::move(node));
				}

				at->Kind = names.Intern(edit.Kind);
				at->Parent = edit.AttachTo;
				at->Assets.clear();

				for (const auto& ref : edit.Assets)
				{
					at->Assets.push_back(ProjectAsset(ref));
				}
			}
			else if (at == view.Nodes.end() || at->Id != id)
			{
				continue; // Not alive at this time.
			}

			NodeState& node = *at;

			// Visibility keys apply from their time on (hiding at t does not hide before it).
			if (auto visible = edit.Visible.Evaluate(time); visible && time >= edit.Visible.Keys.front().Time - 1.0e-9)
			{
				node.Visible = *visible;
			}

			const auto position = edit.Position.Evaluate(time);
			const auto rotation = edit.Rotation.Evaluate(time);
			const auto scale = edit.Scale.Evaluate(time);

			if (edit.Mode == TransformEdit::Override || edit.IsAdded())
			{
				node.Pose.Position = position.value_or(node.Pose.Position);
				node.Pose.Rotation = rotation.value_or(node.Pose.Rotation);
				node.Pose.Scale = scale.value_or(node.Pose.Scale);
			}
			else
			{
				if (position)
				{
					node.Pose.Position = Animation::Add(node.Pose.Position, *position);
				}

				if (rotation)
				{
					node.Pose.Rotation = Animation::Normalize(Animation::Multiply(*rotation, node.Pose.Rotation));
				}

				if (scale)
				{
					node.Pose.Scale = Animation::Mul(node.Pose.Scale, *scale);
				}
			}

			for (const auto& [slot, ref] : edit.AssetSwaps)
			{
				if (slot >= node.Assets.size())
				{
					node.Assets.resize(slot + 1, NoAsset);
				}

				node.Assets[slot] = ProjectAsset(ref);
			}

			for (const auto& [name, track] : edit.Props)
			{
				if (auto value = track.Evaluate(time))
				{
					node.Set(names.Intern(name), std::move(*value));
				}
			}
		}
	}

	void ReplayPlayer::EvaluateCamera()
	{
		CameraPose pose;
		// A camera override replaces the project's cameras, cuts and shots.
		const ReplayProject& rigs = cameraOverride ? *cameraOverride : project;
		const auto active = cameraOverride ? std::optional<std::string>(std::string(OverrideRig)) : project.ActiveCamera(time);
		const auto rig = active && !active->empty() ? rigs.Cameras.find(*active) : rigs.Cameras.end();

		// The recorded camera: the first "camera" node marked active (or the first one).
		const NodeState* recorded = nullptr;

		if (const auto cameraKind = names.Find(Names::Camera))
		{
			const auto activeKey = names.Find("active");

			for (const auto& node : view.Nodes)
			{
				if (node.Kind != *cameraKind)
				{
					continue;
				}

				const Value* flag = activeKey ? node.Find(*activeKey) : nullptr;

				if (!recorded || (flag && std::holds_alternative<bool>(*flag) && std::get<bool>(*flag)))
				{
					recorded = &node;
				}
			}
		}

		float recordedFov = 60.0f;

		if (recorded)
		{
			if (const auto fovKey = names.Find("fov"))
			{
				if (const Value* fov = recorded->Find(*fovKey); fov && std::holds_alternative<float>(*fov))
				{
					recordedFov = std::get<float>(*fov);
				}
			}
		}

		const Shot* shot = cameraOverride ? nullptr : project.ActiveShot(time);
		const CameraPath* shotPath = nullptr;

		if (shot && !shot->Path.empty())
		{
			const auto found = project.Paths.find(shot->Path);
			shotPath = found == project.Paths.end() || found->second.Points.empty() ? nullptr : &found->second;
		}

		if (rig != rigs.Cameras.end() || shotPath)
		{
			static const CameraRig none;
			const CameraRig& r = rig != rigs.Cameras.end() ? rig->second : none;
			const NodeWorld current = [this](NodeId id) -> std::optional<Transform>
			{
				return FindNode(id) ? std::optional<Transform>(WorldPose(id)) : std::nullopt;
			};
			RigSample sample = EvaluateRig(rigs, r, shot, shotPath, time, recordedFov, current);
			pose = sample.Pose;

			if (rig != rigs.Cameras.end() && r.IsSmoothed())
			{
				Vec3 position = pose.Position;
				Vec3 aim = AimPoint(sample);
				SmoothRig(rigs, r, shot, shotPath, recordedFov, position, aim);
				pose.Position = position;

				if (r.RotationHalfLife > 0.0f || sample.Target)
				{
					pose.Rotation = LookRotation(position, aim, sample.Roll);
				}
			}

			// Handheld sway after the damping (it never feeds the springs).
			if (rig != rigs.Cameras.end() && r.HasSway())
			{
				float turnRate = 0.0f;
				float travelRate = 0.0f;

				if (!r.SwayReact.Empty())
				{
					// The rig's own motion over the last 1/30 s, from the recording (no springs).
					constexpr double Step = 1.0 / 30.0;
					std::vector<NodeState> state;
					std::vector<NodeState> next;
					float alpha = 0.0f;
					bool haveNext = false;

					if (reader.GetFrameCount() > 0)
					{
						const double recordingTime = RecordingTimeAt(time - Step);
						const std::size_t frame = reader.FindFrame(recordingTime);

						if (reader.ReadState(frame, state) && frame + 1 < reader.GetFrameCount())
						{
							next = state;
							haveNext = reader.ApplyFrame(frame + 1, next);
							const double a = reader.GetFrameTime(frame);
							const double b = reader.GetFrameTime(frame + 1);
							alpha = haveNext && b > a ? static_cast<float>(std::clamp((recordingTime - a) / (b - a), 0.0, 1.0)) : 0.0f;
						}
					}

					// Blended between the frames around that time, like the view.
					const NodeWorld earlier = [&](NodeId id)
					{
						const auto a = WorldIn(state, id);
						const auto b = a && haveNext && alpha > 0.0f ? WorldIn(next, id) : std::nullopt;
						return b ? std::optional<Transform>(Blend(*a, *b, alpha)) : a;
					};
					const CameraPose before = EvaluateRig(rigs, r, shot, shotPath, time - Step, recordedFov, earlier).Pose;
					const float dot = std::min(1.0f, std::abs(Animation::Dot(before.Rotation, sample.Pose.Rotation)));
					turnRate = static_cast<float>(2.0 * std::acos(dot) * 180.0 / 3.14159265358979 / Step);
					travelRate = static_cast<float>(Animation::Length(Animation::Sub(sample.Pose.Position, before.Position)) / Step);
				}

				ApplySway(r, time, turnRate, travelRate, pose);
			}

			pose.Camera = r.Name;
			pose.Shot = shot ? shot->Name : std::string();
			pose.Valid = true;
		}

		// A broken edit (NaN key, degenerate path) never reaches the renderer: fall back to
		// the recorded camera, or the last good pose.
		if (pose.Valid && !IsFinitePose(pose))
		{
			if (recorded)
			{
				const Transform world = WorldPose(recorded->Id);
				pose.Position = world.Position;
				pose.Rotation = world.Rotation;
				pose.Fov = recordedFov;
			}
			else
			{
				pose.Position = view.Camera.Position;
				pose.Rotation = view.Camera.Rotation;
				pose.Fov = view.Camera.Fov;
			}

			pose.Aperture = 0.0f;
			pose.FocusDistance = 0.0f;
			pose.Valid = IsFinitePose(pose);
		}

		if (pose.Valid)
		{
			pose.Fov = std::clamp(pose.Fov, 1.0f, 170.0f);
			pose.Aperture = std::max(pose.Aperture, 0.0f);
			pose.FocusDistance = std::max(pose.FocusDistance, 0.0f);
		}
		else if (recorded)
		{
			const Transform world = WorldPose(recorded->Id);
			pose.Position = world.Position;
			pose.Rotation = world.Rotation;
			pose.Fov = recordedFov;
			pose.Valid = true;
		}

		view.Camera = pose;
	}

	void ReplayPlayer::SmoothRig(const ReplayProject& rigs, const CameraRig& r, const Shot* shot, const CameraPath* shotPath, float recordedFov,
		Vec3& position, Vec3& aim)
	{
		constexpr double Step = 1.0 / 60.0;
		// After six half-lives what came before is under 1% of the result.
		const double window = std::min(6.0 * double(std::max(r.PositionHalfLife, r.RotationHalfLife)), 3.0);
		const auto first = static_cast<std::int64_t>(std::floor(std::max(time - window, 0.0) / Step));
		const auto last = static_cast<std::int64_t>(std::floor(time / Step));
		RigHistory& h = rigHistory;

		if (h.Rig != r.Name)
		{
			h.Samples.clear();
			h.Rig = r.Name;
		}

		h.Samples.erase(h.Samples.begin(), h.Samples.lower_bound(first - 600));
		h.Samples.erase(h.Samples.upper_bound(last + 600), h.Samples.end());
		float alpha = 0.0f;
		const NodeWorld recorded = [&](NodeId id)
		{
			// Blended between the frames around the time, like the view.
			const auto a = WorldIn(h.State, id);
			const auto b = a && h.HaveNext && alpha > 0.0f ? WorldIn(h.Next, id) : std::nullopt;
			return b ? std::optional<Transform>(Blend(*a, *b, alpha)) : a;
		};
		const auto at = [&](std::int64_t k) -> const std::pair<Vec3, Vec3>&
		{
			if (const auto found = h.Samples.find(k); found != h.Samples.end())
			{
				return found->second;
			}

			const double t = double(k) * Step;

			if (reader.GetFrameCount() > 0)
			{
				const double recordingTime = RecordingTimeAt(t);
				const std::size_t frame = reader.FindFrame(recordingTime);

				if (frame != h.Frame)
				{
					if (h.HaveNext && frame == h.Frame + 1)
					{
						h.State.swap(h.Next); // Playing forward: the next frame is decoded already.
						h.Frame = frame;
					}
					else
					{
						h.Frame = reader.ReadState(frame, h.State) ? frame : SIZE_MAX;
					}

					h.HaveNext = false;

					if (h.Frame != SIZE_MAX && frame + 1 < reader.GetFrameCount())
					{
						h.Next = h.State;
						h.HaveNext = reader.ApplyFrame(frame + 1, h.Next);
					}
				}

				alpha = 0.0f;

				if (h.HaveNext)
				{
					const double a = reader.GetFrameTime(frame);
					const double b = reader.GetFrameTime(frame + 1);
					alpha = b > a ? static_cast<float>(std::clamp((recordingTime - a) / (b - a), 0.0, 1.0)) : 0.0f;
				}
			}

			const bool inShot = shot && t >= shot->Start && t < shot->End;
			const RigSample s = EvaluateRig(rigs, r, inShot ? shot : nullptr, inShot ? shotPath : nullptr, t, recordedFov, recorded);
			return h.Samples.emplace(k, std::pair{ s.Pose.Position, AimPoint(s) }).first->second;
		};

		const auto& start = at(first);
		Vec3 p = start.first;
		Vec3 a = start.second;
		Vec3 pv{ 0.0f, 0.0f, 0.0f };
		Vec3 av{ 0.0f, 0.0f, 0.0f };

		for (std::int64_t k = first + 1; k <= last; ++k)
		{
			const auto& goal = at(k);
			Spring(p, pv, goal.first, r.PositionHalfLife, Step);
			Spring(a, av, goal.second, r.RotationHalfLife, Step);
		}

		const double rest = time - double(last) * Step;

		if (rest > 0.0 || last < first + 1)
		{
			Spring(p, pv, position, r.PositionHalfLife, std::max(rest, 0.0));
			Spring(a, av, aim, r.RotationHalfLife, std::max(rest, 0.0));
		}

		position = p;
		aim = a;
	}

	std::vector<RecordedMarker> ReplayPlayer::GetMarkers() const
	{
		std::vector<RecordedMarker> markers = reader.GetMarkers();

		for (RecordedMarker& m : markers)
		{
			m.Time -= reader.GetStartTime();
		}

		return markers;
	}

	void ReplayPlayer::Present(IReplayPresenter& presenter)
	{
		// Debug level 2: where a slow present goes (the diff itself, or the presenter's calls).
		using Clock = std::chrono::steady_clock;
		const bool timed = Engine::Logging::GetDebugLevel() >= 2;
		const auto start = timed ? Clock::now() : Clock::time_point{};
		double inAdd = 0.0;
		double inUpdate = 0.0;
		double inRemove = 0.0;
		std::size_t adds = 0;
		std::size_t updates = 0;
		std::size_t removes = 0;
		const auto since = [](Clock::time_point from)
		{
			return std::chrono::duration<double, std::milli>(Clock::now() - from).count();
		};

		for (const auto& node : view.Nodes)
		{
			const auto found = presented.find(node.Id);

			if (found == presented.end())
			{
				const auto call = timed ? Clock::now() : Clock::time_point{};
				presenter.OnAdd(node);
				inAdd += timed ? since(call) : 0.0;
				++adds;
				presented.emplace(node.Id, node);
			}
			else if (!(found->second == node))
			{
				const auto call = timed ? Clock::now() : Clock::time_point{};
				presenter.OnUpdate(node, found->second);
				inUpdate += timed ? since(call) : 0.0;
				++updates;
				found->second = node;
			}
		}

		for (auto it = presented.begin(); it != presented.end();)
		{
			if (!FindIn(std::as_const(view.Nodes), it->first))
			{
				const auto call = timed ? Clock::now() : Clock::time_point{};
				presenter.OnRemove(it->second);
				inRemove += timed ? since(call) : 0.0;
				++removes;
				it = presented.erase(it);
			}
			else
			{
				++it;
			}
		}

		if (timed)
		{
			if (const double total = since(start); total > 4.0)
			{
				char text[256];
				std::snprintf(text, sizeof(text),
					"[ReplayPlayer] present %.1f ms over %zu nodes: adds %.1f ms (%zu), updates %.1f ms (%zu), removes %.1f ms (%zu), "
					"diff %.1f ms",
					total, view.Nodes.size(), inAdd, adds, inUpdate, updates, inRemove, removes, total - inAdd - inUpdate - inRemove);
				Engine::Logging::Write(Engine::Logging::Level::Debug, text);
			}
		}

		for (const auto& event : view.Events)
		{
			presenter.OnEvent(event);
		}

		view.Events.clear();

		if (view.Camera.Valid)
		{
			presenter.OnCamera(view.Camera);
		}

		if (view.Environment != presentedEnvironment)
		{
			presenter.OnEnvironment(view.Environment);
			presentedEnvironment = view.Environment;
		}
	}

	const AssetRecord* ReplayPlayer::GetAsset(AssetId id) const
	{
		const std::size_t recorded = reader.GetAssetCount();
		const std::size_t index = static_cast<std::size_t>(id) - recorded;
		const AssetRecord* record = id < recorded								  ? reader.GetAsset(id)
			: id != NoAsset && index < projectAssets.size() ? &projectAssets[index]
															: nullptr;

		if (!record || record->HasData || !assetStore)
		{
			return record;
		}

		if (const auto found = storedRecords.find(id); found != storedRecords.end())
		{
			return &found->second;
		}

		const ReplayAssetStore::Entry* entry = assetStore->Resolve(*record);

		if (!entry)
		{
			return record;
		}

		AssetRecord stored = *record;
		stored.Hash = entry->Hash;
		stored.HasData = true;
		return &storedRecords.emplace(id, std::move(stored)).first->second;
	}

	std::vector<std::uint8_t> ReplayPlayer::LoadAssetData(AssetId id)
	{
		if (assetStore)
		{
			if (const AssetRecord* record = GetAsset(id))
			{
				if (const ReplayAssetStore::Entry* entry = assetStore->Resolve(*record))
				{
					if (auto bytes = assetStore->Load(entry->Hash))
					{
						return std::move(*bytes);
					}
				}
			}
		}

		return id < reader.GetAssetCount() ? reader.LoadAssetData(id) : std::vector<std::uint8_t>{};
	}

	void ReplayPlayer::SetAssetStore(std::shared_ptr<const ReplayAssetStore> store)
	{
		assetStore = std::move(store);
		storedRecords.clear();
	}

	std::optional<std::filesystem::path> ReplayPlayer::GetAssetFile(AssetId id) const
	{
		const AssetRecord* record = assetStore ? GetAsset(id) : nullptr;
		const ReplayAssetStore::Entry* entry = record ? assetStore->Resolve(*record) : nullptr;
		return entry ? std::optional(assetStore->PathOf(*entry)) : std::nullopt;
	}

	std::optional<AssetBytesAt> ReplayPlayer::FindAssetData(AssetId id) const
	{
		if (auto file = GetAssetFile(id))
		{
			return AssetBytesAt{ std::move(*file), 0, 0 };
		}

		return id < reader.GetAssetCount() ? reader.FindAssetData(id) : std::nullopt;
	}

	std::vector<AssetRecord> ReplayPlayer::GetKeyOnlyAssets() const
	{
		std::vector<AssetRecord> keyOnly;
		const auto count = static_cast<AssetId>(reader.GetAssetCount() + projectAssets.size());

		for (AssetId id = 0; id < count; ++id)
		{
			if (const AssetRecord* record = GetAsset(id); record && !record->HasData && !record->Key.empty())
			{
				keyOnly.push_back(*record);
			}
		}

		return keyOnly;
	}

	AssetId ReplayPlayer::ProjectAsset(const AssetRef& ref)
	{
		const auto found = projectAssetIds.find(ref);

		if (found != projectAssetIds.end())
		{
			return found->second;
		}

		AssetRecord record;
		record.Kind = ref.Kind;
		record.Key = ref.Key;
		const auto id = static_cast<AssetId>(reader.GetAssetCount() + projectAssets.size());
		projectAssets.push_back(std::move(record));
		projectAssetIds.emplace(ref, id);
		return id;
	}

	const NodeState* ReplayPlayer::FindNode(NodeId id) const
	{
		return FindIn(view.Nodes, id);
	}

	Transform ReplayPlayer::WorldPose(NodeId id) const
	{
		const NodeState* node = FindNode(id);

		if (!node)
		{
			return {};
		}

		Transform world = node->Pose;
		NodeId parent = node->Parent;

		for (int depth = 0; parent != NoNode && depth < 64; ++depth)
		{
			const NodeState* p = FindNode(parent);

			if (!p)
			{
				break;
			}

			world = Compose(p->Pose, world);
			parent = p->Parent;
		}

		return world;
	}

	void ReplayPlayer::SetCameraOverride(const CameraLayer* layer, double scale, double offset)
	{
		rigHistory.Samples.clear();
		rigHistory.Rig.clear();

		if (!layer)
		{
			cameraOverride.reset();
		}
		else
		{
			if (!std::isfinite(scale) || scale <= 0.0)
			{
				scale = 1.0;
			}

			if (!std::isfinite(offset))
			{
				offset = 0.0;
			}

			ReplayProject rigs;
			CameraRig rig = layer->Rig;
			rig.Name = std::string(OverrideRig);
			RetimeRig(rig, scale, offset);
			rigs.Cameras[rig.Name] = std::move(rig);
			rigs.Paths = layer->Paths;
			cameraOverride = std::move(rigs);
		}

		if (IsOpen())
		{
			EvaluateCamera();
		}
	}

	std::optional<Transform> ReplayPlayer::SampleNode(NodeId id, double timelineTime)
	{
		if (reader.GetFrameCount() == 0)
		{
			return std::nullopt;
		}

		std::vector<NodeState> state;

		if (!reader.ReadState(reader.FindFrame(RecordingTimeAt(timelineTime)), state))
		{
			return std::nullopt;
		}

		const NodeState* node = FindIn(state, id);

		if (!node)
		{
			return std::nullopt;
		}

		Transform world = node->Pose;
		NodeId parent = node->Parent;

		for (int depth = 0; parent != NoNode && depth < 64; ++depth)
		{
			const NodeState* p = FindIn(state, parent);

			if (!p)
			{
				break;
			}

			world = Compose(p->Pose, world);
			parent = p->Parent;
		}

		return world;
	}

} // namespace Swim::Replay

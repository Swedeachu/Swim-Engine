#include "Engine/Systems/Replay/ReplayToolsInternal.h"

#include <algorithm>
#include <cmath>

// Camera rig tools: orbit, follow with spring smoothing, damping, and spline moves.
namespace Swim::Replay::Internal
{

	namespace
	{

		std::string RequireCamera(const Json& args)
		{
			const std::string name = args["camera"].AsString();

			if (name.empty())
			{
				throw ToolError("camera name is empty");
			}

			return name;
		}

		float HalfLife(const Json& args, const char* field, float fallback)
		{
			const float value = args[field].AsFloat(fallback);

			if (!std::isfinite(value) || value < 0.0f || value > 10.0f)
			{
				throw ToolError(std::string(field) + " must be 0..10 seconds");
			}

			return value;
		}

		float FiniteFloat(const Json& args, const char* field)
		{
			const float value = args[field].AsFloat(std::nanf(""));

			if (!std::isfinite(value))
			{
				throw ToolError(std::string(field) + " must be a finite number");
			}

			return value;
		}

		Json RigJson(const CameraRig& rig)
		{
			Json r = Json::MakeObject();
			r["camera"] = rig.Name;
			r["orbit"] = rig.IsOrbit();
			r["positionHalfLife"] = rig.PositionHalfLife;
			r["rotationHalfLife"] = rig.RotationHalfLife;

			if (rig.RelativeTo != NoNode)
			{
				r["relativeTo"] = FormatNodeId(rig.RelativeTo);
			}

			if (rig.HasSway() || !rig.SwayFrequency.Empty())
			{
				Json sway = Json::MakeObject();
				sway["rotation"] = ToJson(rig.SwayRotation);
				sway["position"] = ToJson(rig.SwayPosition);
				sway["frequency"] = ToJson(rig.SwayFrequency);
				sway["react"] = ToJson(rig.SwayReact);
				sway["seed"] = static_cast<std::uint64_t>(rig.SwaySeed);
				r["sway"] = std::move(sway);
			}

			return r;
		}

		Json WithRig(ReplayPlayer& player, const std::string& name)
		{
			Json r = Ok(player);
			const auto& cameras = player.GetProject().Cameras;

			if (const auto found = cameras.find(name); found != cameras.end())
			{
				r["rig"] = RigJson(found->second);
			}

			return r;
		}

		void AddOrbitTool(const std::shared_ptr<Context>& c, const AddTool& add, const EditProject& edit)
		{
			add("camera.orbit",
				"Makes a director camera circle a node or point: radius, height above the centre and angle (degrees, 0 = the +Z side) "
				"keyed at time, plus speed (degrees per second, keyed, integrated over time) for a continuous turn. center is an "
				"offset from node, or a world point without one. The camera looks at the centre plus offset unless aimed otherwise. "
				"clear: true stops orbiting.",
				Schema::Object(
					{ { "camera", Schema::String("Camera name (created on first use).") }, { "node", NodeSchema("Node to circle.") },
						{ "center", Schema::Vector(3, "Centre (keyed at time).") }, { "time", TimeSchema() },
						{ "radius", Schema::Number("Distance from the centre (default 4).") },
						{ "height", Schema::Number("Height above the centre (default 1.5).") },
						{ "angle", Schema::Number("Degrees around the centre.") }, { "speed", Schema::Number("Degrees per second.") },
						{ "offset", Schema::Vector(3, "Look-at offset from the centre.") }, { "ease", EaseOrSmoothSchema() },
						{ "clear", Schema::Boolean("Stop orbiting (the keys are removed).") } },
					{ "camera" }),
				[c, edit](const Json& args)
				{
					const std::string name = RequireCamera(args);
					const double t = ReadTime(args, *c->Player);
					const EaseSpec ease = ReadEaseOr(args, Ease::Smooth);
					const NodeId node = OptionalNode(args, "node");
					const auto center = ReadVec3(args, "center");
					const auto offset = ReadVec3(args, "offset");
					const auto& cameras = c->Player->GetProject().Cameras;
					const auto existing = cameras.find(name);
					const bool orbiting = existing != cameras.end() && existing->second.IsOrbit();

					if (!args["clear"].AsBool(false) && !orbiting && node == NoNode && !center)
					{
						throw ToolError("give node or center to orbit");
					}

					std::vector<std::pair<Track<float> CameraRig::*, float>> values;

					for (const auto& [field, track] :
						{ std::pair{ "radius", &CameraRig::OrbitRadius }, std::pair{ "height", &CameraRig::OrbitHeight },
							std::pair{ "angle", &CameraRig::OrbitAngle }, std::pair{ "speed", &CameraRig::OrbitSpeed } })
					{
						if (args.Contains(field))
						{
							values.emplace_back(track, FiniteFloat(args, field));
						}
					}

					edit(
						[&](ReplayProject& project)
						{
							CameraRig& rig = project.EditCamera(name);

							if (args["clear"].AsBool(false))
							{
								rig.OrbitNode = NoNode;
								rig.OrbitCenter = {};
								rig.OrbitRadius = {};
								rig.OrbitHeight = {};
								rig.OrbitAngle = {};
								rig.OrbitSpeed = {};
								return;
							}

							if (args.Contains("node"))
							{
								rig.OrbitNode = node;
							}

							if (center)
							{
								rig.OrbitCenter.Set(t, *center, ease);
							}

							if (offset)
							{
								rig.LookAtOffset = *offset;
							}

							for (const auto& [track, value] : values)
							{
								(rig.*track).Set(t, value, ease);
							}
						});
					return WithRig(*c->Player, name);
				});
		}

		void AddFollowTool(const std::shared_ptr<Context>& c, const AddTool& add, const EditProject& edit)
		{
			add("camera.follow",
				"Attaches a director camera to a node: offset (keyed at time) in the node's frame (followRotation false: world axes), "
				"looking at lookAt (default the node) plus lookOffset, smoothed by critically damped springs with positionHalfLife "
				"and rotationHalfLife seconds (0 = rigid). roll and fov stay on camera.key. clear: true detaches.",
				Schema::Object(
					{ { "camera", Schema::String("Camera name (created on first use).") }, { "node", NodeSchema("Node to follow.") },
						{ "offset", Schema::Vector(3, "Offset from the node.") }, { "time", TimeSchema() },
						{ "followRotation", Schema::Boolean("The node's rotation turns the offset (default true).") },
						{ "lookAt", NodeSchema("Node to look at (default the followed node).") },
						{ "lookOffset", Schema::Vector(3, "Offset from the look-at node.") },
						{ "positionHalfLife", Schema::Number("Position smoothing in seconds (default 0.25).") },
						{ "rotationHalfLife", Schema::Number("Aim smoothing in seconds (default 0.15).") },
						{ "ease", EaseOrSmoothSchema() }, { "clear", Schema::Boolean("Detach from the node.") } },
					{ "camera" }),
				[c, edit](const Json& args)
				{
					const std::string name = RequireCamera(args);
					const bool clear = args["clear"].AsBool(false);
					const NodeId node = clear ? NoNode : RequireNode(args);
					const NodeId lookAt = args.Contains("lookAt") ? OptionalNode(args, "lookAt") : node;
					const double t = ReadTime(args, *c->Player);
					const EaseSpec ease = ReadEaseOr(args, Ease::Smooth);
					const auto offset = ReadVec3(args, "offset");
					const auto lookOffset = ReadVec3(args, "lookOffset");
					const float positionHalfLife = HalfLife(args, "positionHalfLife", 0.25f);
					const float rotationHalfLife = HalfLife(args, "rotationHalfLife", 0.15f);
					edit(
						[&](ReplayProject& project)
						{
							CameraRig& rig = project.EditCamera(name);

							if (clear)
							{
								rig.RelativeTo = NoNode;
								rig.PositionHalfLife = 0.0f;
								rig.RotationHalfLife = 0.0f;
								return;
							}

							rig.RelativeTo = node;
							rig.FollowRotation = args["followRotation"].AsBool(rig.FollowRotation);
							rig.Path.clear();

							if (offset || rig.Position.Empty())
							{
								rig.Position.Set(t, offset.value_or(Vec3{ 0.0f, 1.5f, 4.0f }), ease);
							}

							if (lookAt != NoNode)
							{
								rig.Aim = CameraAim::Node;
								rig.LookAtNode = lookAt;
							}

							if (lookOffset)
							{
								rig.LookAtOffset = *lookOffset;
							}

							rig.PositionHalfLife = positionHalfLife;
							rig.RotationHalfLife = rotationHalfLife;
						});
					return WithRig(*c->Player, name);
				});
		}

		void AddDampingTool(const std::shared_ptr<Context>& c, const AddTool& add, const EditProject& edit)
		{
			add("camera.damping",
				"Smooths any director camera (keys, paths, orbits, follows) with critically damped springs: positionHalfLife for its "
				"position, rotationHalfLife for the point it looks at (look-at damping). Seconds; 0 turns it off. Deterministic: "
				"playing, seeking and scrubbing give the same picture.",
				Schema::Object({ { "camera", Schema::String("Camera name.") }, { "positionHalfLife", Schema::Number("Seconds (0..10).") },
								   { "rotationHalfLife", Schema::Number("Seconds (0..10).") } },
					{ "camera" }),
				[c, edit](const Json& args)
				{
					const std::string name = RequireCamera(args);

					if (!c->Player->GetProject().Cameras.contains(name))
					{
						throw ToolError("no camera named '" + name + "'");
					}

					edit(
						[&](ReplayProject& project)
						{
							CameraRig& rig = project.EditCamera(name);
							rig.PositionHalfLife = HalfLife(args, "positionHalfLife", rig.PositionHalfLife);
							rig.RotationHalfLife = HalfLife(args, "rotationHalfLife", rig.RotationHalfLife);
						});
					return WithRig(*c->Player, name);
				});
		}

		void AddSplineTool(const std::shared_ptr<Context>& c, const AddTool& add, const EditProject& edit)
		{
			add("camera.spline",
				"Moves a director camera through positions at times on a smooth spline (centripetal Catmull-Rom by default, or "
				"bezier with automatic handles): keys [{ t, position, ease }], each ease shaping the move to the next key. Builds "
				"the path (named path, default '<camera>.spline') and progress keys that reach each position at its time; aim with "
				"camera.aim or camera.key as usual.",
				Schema::Object(
					{ { "camera", Schema::String("Camera name (created on first use).") },
						{ "path", Schema::String("Path name to create or replace.") },
						{ "kind", Schema::Enum({ "centripetal", "catmull_rom", "bezier", "linear" }, "Spline kind.") },
						{ "keys",
							Schema::ArrayOf(Schema::Object({ { "t", Schema::Number("Timeline seconds.") },
												{ "position", Schema::Vector(3, "Camera position.") }, { "ease", EaseSchema() } }),
								"At least two keys.") },
						{ "relativeTo", NodeSchema("Positions are in this node's frame.") } },
					{ "camera", "keys" }),
				[c, edit](const Json& args)
				{
					const std::string name = RequireCamera(args);
					const std::string pathName = args["path"].AsString(name + ".spline");
					PathKind kind = PathKind::Centripetal;

					if (args.Contains("kind") && !ParsePathKind(args["kind"].AsString(), kind))
					{
						throw ToolError("unknown spline kind");
					}

					struct Key
					{
						double Time;
						Vec3 Position;
						EaseSpec Interp;
					};

					std::vector<Key> keys;

					for (const Json& k : args["keys"].GetArray())
					{
						const double t = k["t"].AsNumber(std::nan(""));
						const auto position = ReadVec3(k, "position");

						if (!std::isfinite(t) || !position)
						{
							throw ToolError("each key needs a finite t and a position");
						}

						keys.push_back({ t, *position, k.Contains("ease") ? ReadEase(k) : EaseSpec(Ease::Smooth) });
					}

					std::stable_sort(keys.begin(), keys.end(),
						[](const Key& a, const Key& b)
						{
							return a.Time < b.Time;
						});

					if (keys.size() < 2)
					{
						throw ToolError("a spline needs at least two keys");
					}

					CameraPath path;
					path.Kind = kind;

					for (const Key& k : keys)
					{
						path.Points.push_back({ k.Position });
					}

					if (kind == PathKind::Bezier)
					{
						path.AutoTangents();
					}

					// Each key's arc-length fraction, from a dense polyline (exact at the points).
					constexpr std::uint32_t Samples = 64;
					const std::vector<Vec3> line = path.Polyline(Samples);
					std::vector<double> along(line.size(), 0.0);

					for (std::size_t i = 1; i < line.size(); ++i)
					{
						const Vec3 d = Animation::Sub(line[i], line[i - 1]);
						along[i] = along[i - 1] + std::sqrt(double(d[0]) * d[0] + double(d[1]) * d[1] + double(d[2]) * d[2]);
					}

					const double total = along.empty() ? 0.0 : along.back();

					if (!(total > 1.0e-6))
					{
						throw ToolError("the positions are all the same point");
					}

					const NodeId relativeTo = OptionalNode(args, "relativeTo");
					edit(
						[&](ReplayProject& project)
						{
							project.EditPath(pathName) = path;
							CameraRig& rig = project.EditCamera(name);
							rig.Path = pathName;
							rig.Progress = {};
							rig.OrbitNode = NoNode;
							rig.OrbitCenter = {};

							if (args.Contains("relativeTo"))
							{
								rig.RelativeTo = relativeTo;
							}

							for (std::size_t i = 0; i < keys.size(); ++i)
							{
								const std::size_t sample = std::min<std::size_t>(i * Samples, along.size() - 1);
								rig.Progress.Set(keys[i].Time, float(along[sample] / total), keys[i].Interp);
							}
						});
					Json r = WithRig(*c->Player, name);
					r["path"] = pathName;
					r["length"] = path.Length();
					return r;
				});
		}

	} // namespace

	namespace
	{

		void AddSwayTool(const std::shared_ptr<Context>& c, const AddTool& add, const EditProject& edit)
		{
			add("camera.sway",
				"Handheld sway on a director camera (replay cameras only; off until an amplitude is set): smooth seeded noise "
				"added after the damping. rotation [pitch, yaw, roll] degrees, position metres, frequency Hz (base of three octaves, "
				"default 0.5), react (extra sway with the rig's own turning and travel; 1 adds a degree per 90 degrees/s and a "
				"centimetre per m/s). With time each given value is keyed there (with ease); without, each given value replaces its "
				"track. clear removes all sway.",
				Schema::Object(
					{ { "camera", Schema::String("Camera name.") }, { "rotation", Schema::Vector(3, "Degrees pitch, yaw, roll.") },
						{ "amplitude", Schema::Number("Shorthand: the same rotation amplitude on all three axes (degrees).") },
						{ "position", Schema::Number("Metres.") }, { "frequency", Schema::Number("Hz (0.05..5).") },
						{ "react", Schema::Number("0..10.") }, { "seed", Schema::Integer("Noise seed.") },
						{ "time", Schema::Number("Timeline seconds to key at (omit to set).") }, { "ease", EaseSchema() },
						{ "clear", Schema::Boolean("Remove all sway.") } },
					{ "camera" }),
				[c, edit](const Json& args)
				{
					const std::string name = RequireCamera(args);

					if (!c->Player->GetProject().Cameras.contains(name))
					{
						throw ToolError("no camera named '" + name + "'");
					}

					const auto ranged = [&](const char* field, float lo, float hi)
					{
						const float v = FiniteFloat(args, field);

						if (v < lo || v > hi)
						{
							throw ToolError(std::string(field) + " must be " + std::to_string(lo) + ".." + std::to_string(hi));
						}

						return v;
					};
					std::optional<Vec3> rotation;

					if (args.Contains("rotation"))
					{
						rotation = ReadVec3(args, "rotation");

						if (!rotation || !std::isfinite((*rotation)[0] + (*rotation)[1] + (*rotation)[2]) ||
							std::min({ (*rotation)[0], (*rotation)[1], (*rotation)[2] }) < 0.0f ||
							std::max({ (*rotation)[0], (*rotation)[1], (*rotation)[2] }) > 45.0f)
						{
							throw ToolError("rotation is [pitch, yaw, roll], each 0..45 degrees");
						}
					}
					else if (args.Contains("amplitude"))
					{
						const float a = ranged("amplitude", 0.0f, 45.0f);
						rotation = Vec3{ a, a, a };
					}

					const std::optional<float> position =
						args.Contains("position") ? std::optional(ranged("position", 0.0f, 2.0f)) : std::nullopt;
					const std::optional<float> frequency =
						args.Contains("frequency") ? std::optional(ranged("frequency", 0.05f, 5.0f)) : std::nullopt;
					const std::optional<float> react = args.Contains("react") ? std::optional(ranged("react", 0.0f, 10.0f)) : std::nullopt;
					const bool keyed = args.Contains("time");
					const double time = keyed ? ReadTime(args, *c->Player) : 0.0;
					const EaseSpec ease = ReadEaseOr(args, Ease::Smooth);
					edit(
						[&](ReplayProject& project)
						{
							CameraRig& rig = project.EditCamera(name);

							if (args["clear"].AsBool(false))
							{
								rig.SwayRotation = {};
								rig.SwayPosition = {};
								rig.SwayFrequency = {};
								rig.SwayReact = {};
							}

							const auto put = [&](auto& track, const auto& value)
							{
								if (!keyed)
								{
									track.Keys.clear();
								}

								track.Set(time, value, ease);
							};

							if (rotation)
							{
								put(rig.SwayRotation, *rotation);
							}

							if (position)
							{
								put(rig.SwayPosition, *position);
							}

							if (frequency)
							{
								put(rig.SwayFrequency, *frequency);
							}

							if (react)
							{
								put(rig.SwayReact, *react);
							}

							if (args.Contains("seed"))
							{
								rig.SwaySeed = static_cast<std::uint32_t>(args["seed"].AsInt(1) & 0xFFFFFFFF);
							}
						});
					return WithRig(*c->Player, name);
				});
		}

	} // namespace

	void RegisterRigTools(const std::shared_ptr<Context>& c, const AddTool& add, const EditProject& edit)
	{
		AddSwayTool(c, add, edit);
		AddOrbitTool(c, add, edit);
		AddFollowTool(c, add, edit);
		AddDampingTool(c, add, edit);
		AddSplineTool(c, add, edit);
	}

} // namespace Swim::Replay::Internal

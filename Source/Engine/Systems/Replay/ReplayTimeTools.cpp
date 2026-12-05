#include "Engine/Systems/Replay/ReplayToolsInternal.h"

#include "Engine/Systems/Replay/ReplayAudio.h"
#include "Engine/Systems/Replay/ReplayEditing.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <span>

namespace Swim::Replay::Internal
{

	namespace
	{

		void AddJumpAddTool(const std::shared_ptr<Context>& c, const AddTool& add, const EditProject& edit)
		{
			add("jump.add",
				"Adds a jump key: forward playback reaching 'from' teleports to 'to' (cut out a stretch, or repeat one). from and to are "
				"seconds or marker names.",
				Schema::Object(
					{ { "name", Schema::String("Jump name (default: numbered).") }, { "from", Schema::String("Seconds or a marker name.") },
						{ "to", Schema::String("Seconds or a marker name.") } },
					{ "from", "to" }),
				[c, edit](const Json& args)
				{
					const auto& project = c->Player->GetProject();
					JumpKey jump;
					jump.From = ReadTimeOrMarker(args, "from", project);
					jump.To = ReadTimeOrMarker(args, "to", project);
					jump.Name = args["name"].AsString("jump " + std::to_string(project.Jumps.size() + 1));

					if (std::abs(jump.From - jump.To) < 1.0e-4)
					{
						throw ToolError("from and to are the same time");
					}

					edit(
						[&](ReplayProject& p)
						{
							p.AddJump(jump);
						});
					Json r = Ok(*c->Player);
					r["name"] = jump.Name;
					r["from"] = jump.From;
					r["to"] = jump.To;
					return r;
				});
		}

		void AddJumpRemoveTool(const std::shared_ptr<Context>& c, const AddTool& add, const EditProject& edit)
		{
			add("jump.remove", "Deletes a jump key by name.", Schema::Object({ { "name", Schema::String("Jump name.") } }, { "name" }),
				[c, edit](const Json& args)
				{
					bool removed = false;
					edit(
						[&](ReplayProject& project)
						{
							removed = project.RemoveJump(args["name"].AsString());
						});
					Json r = Ok(*c->Player);
					r["removed"] = removed;
					return r;
				});
		}

		void AddJumpListTool(const std::shared_ptr<Context>& c, const AddTool& add)
		{
			add("jump.list", "Jump keys in time order.", Schema::Object(),
				[c](const Json&)
				{
					Json list = Json::MakeArray();

					for (const auto& jump : c->Player->GetProject().Jumps)
					{
						Json j = Json::MakeObject();
						j["name"] = jump.Name;
						j["from"] = jump.From;
						j["to"] = jump.To;
						list.Push(std::move(j));
					}

					Json r = Json::MakeObject();
					r["jumps"] = std::move(list);
					return r;
				});
		}

		void AddTimeScaleTool(const std::shared_ptr<Context>& c, const AddTool& add, const EditProject& edit)
		{
			add("time.scale",
				"Keys world speed over the timeline (1 = real time, 0.25 = slow motion; eased keys ramp) and rebakes the time remap from "
				"it. keys: [[time, scale], ...] replace the track; or one scale at time. clear: true restores real time.",
				Schema::Object({ { "keys", Schema::ArrayOf(Schema::Vector(2, "[timeline seconds, scale]"), "Replace the track.") },
					{ "time", TimeSchema() }, { "scale", Schema::Number("One key at time.") }, { "ease", EaseOrSmoothSchema() },
					{ "clear", Schema::Boolean("Remove every key.") } }),
				[c, edit](const Json& args)
				{
					const EaseSpec ease = ReadEaseOr(args, Ease::Smooth);
					const double t = ReadTime(args, *c->Player);
					const double recording = c->Player->GetReader().GetDuration();
					edit(
						[&](ReplayProject& project)
						{
							if (args["clear"].AsBool(false) || args.Contains("keys"))
							{
								project.TimeScale = {};
							}

							for (const auto& k : args["keys"].GetArray())
							{
								project.TimeScale.Set(k[0].AsNumber(), std::max(k[1].AsFloat(1.0f), 0.0f), ease);
							}

							if (args.Contains("scale"))
							{
								project.TimeScale.Set(t, std::max(args["scale"].AsFloat(1.0f), 0.0f), ease);
							}

							project.BakeTimeScale(recording);
						});
					Json r = Ok(*c->Player);
					r["length"] = c->Player->GetLength();
					r["anchors"] = static_cast<std::uint64_t>(c->Player->GetProject().TimeRemap.size());
					return r;
				});
		}

		void AddAnchorTools(const std::shared_ptr<Context>& c, const AddTool& add, const EditProject& edit)
		{
			add("key.anchor",
				"Marks the key nearest time on a track as a beat anchor: the content keyed there should play at the anchor time "
				"(seconds or a marker name, usually a beat). time.retime_to_anchors then fits the time scale. Omit anchor (or "
				"clear: true) to remove it. Tracks: node:<id>/visible|position|rotation|scale|prop:<name>, camera:<name>/<track>, "
				"env:<name>.",
				Schema::Object({ { "track", Schema::String("Track name.") }, { "time", TimeSchema() },
								   { "anchor", Schema::String("Target timeline time: seconds or a marker name.") },
								   { "clear", Schema::Boolean("Remove the anchor.") },
								   { "tolerance", Schema::Number("Seconds to the key (default 0.05).") } },
					{ "track" }),
				[c, edit](const Json& args)
				{
					const double t = ReadTime(args, *c->Player);
					std::optional<double> anchor;

					if (!args["clear"].AsBool(false) && args.Contains("anchor"))
					{
						const Json& value = args["anchor"];
						anchor = value.IsNumber() ? value.AsNumber() : ReadTimeOrMarker(args, "anchor", c->Player->GetProject());
					}

					bool set = false;
					edit(
						[&](ReplayProject& project)
						{
							set = SetKeyAnchor(project, args["track"].AsString(), t, anchor, args["tolerance"].AsNumber(0.05));
						});

					if (!set)
					{
						throw ToolError("no key on " + args["track"].AsString() + " near that time");
					}

					Json r = Ok(*c->Player);
					r["anchored"] = anchor.has_value();
					return r;
				});
			add("key.anchors", "Every anchored key: its track, current time and anchor.", Schema::Object(),
				[c](const Json&)
				{
					Json list = Json::MakeArray();

					for (const KeyAnchor& a : CollectKeyAnchors(c->Player->GetProject()))
					{
						Json item = Json::MakeObject();
						item["track"] = a.Track;
						item["time"] = a.Time;
						item["anchor"] = a.Anchor;
						list.Push(std::move(item));
					}

					Json r = Json::MakeObject();
					r["anchors"] = std::move(list);
					return r;
				});
			add("time.retime_to_anchors",
				"Fits a smooth time-scale ramp so every anchored key's content plays exactly on its anchor, then moves the keys: "
				"anchored keys to their anchors and node edit keys with their content. Cameras, environment, shots and cuts keep "
				"their times. Returns the anchors kept, the speeds and the largest miss.",
				Schema::Object({ { "from", Schema::Number("Range start (default 0).") },
					{ "to", Schema::Number("Range end (default one second past the last anchor).") },
					{ "style", Schema::Enum({ "smooth", "constant" }, "Speed curve (default smooth).") },
					{ "minScale", Schema::Number("Slowest speed (default 0.05).") },
					{ "maxScale", Schema::Number("Fastest speed (default 8).") },
					{ "moveMarkers", Schema::String("Marker kind that moves with its content (default none).") } }),
				[c, edit](const Json& args)
				{
					AnchorRetimeDesc d;
					d.From = args["from"].AsNumber(0.0);
					d.To = args["to"].AsNumber(-1.0);
					d.Smooth = args["style"].AsString("smooth") != "constant";
					d.MinScale = args["minScale"].AsFloat(d.MinScale);
					d.MaxScale = args["maxScale"].AsFloat(d.MaxScale);
					d.RetimeMarkerKind = args["moveMarkers"].AsString("");
					const double recording = c->Player->GetReader().GetDuration();

					// Fitted on a copy first, so a range that cannot fit leaves no undo step.
					ReplayProject trial = c->Player->GetProject();
					AnchorRetimeResult result;

					try
					{
						result = RetimeToAnchors(trial, d, recording);
					}
					catch (const std::invalid_argument& e)
					{
						throw ToolError(e.what());
					}

					edit(
						[&](ReplayProject& project)
						{
							project.TimeScale = std::move(trial.TimeScale);
							project.TimeRemap = std::move(trial.TimeRemap);
							project.Markers = std::move(trial.Markers);
							project.Nodes = std::move(trial.Nodes);
							project.Cameras = std::move(trial.Cameras);
							project.Environment = std::move(trial.Environment);
						});
					Json anchors = Json::MakeArray();

					for (const auto& [t, r] : result.Sync.Anchors)
					{
						Json a = Json::MakeArray();
						a.Push(t);
						a.Push(r);
						anchors.Push(std::move(a));
					}

					Json r = Ok(*c->Player);
					r["anchors"] = std::move(anchors);
					r["anchored"] = static_cast<std::uint64_t>(result.Anchored);
					r["movedKeys"] = static_cast<std::uint64_t>(result.MovedKeys);
					r["dropped"] = static_cast<std::uint64_t>(result.Sync.Dropped);
					r["minSpeed"] = result.Sync.MinSpeed;
					r["maxSpeed"] = result.Sync.MaxSpeed;
					r["maxError"] = result.Sync.MaxError;
					return r;
				});
		}

	} // namespace

	void RegisterTimeTools(const std::shared_ptr<Context>& c, const AddTool& add, const EditProject& edit)
	{
		// ---- Timeline ------------------------------------------------------------------

		AddJumpAddTool(c, add, edit);
		AddJumpRemoveTool(c, add, edit);
		AddJumpListTool(c, add);
		AddTimeScaleTool(c, add, edit);
		AddAnchorTools(c, add, edit);
	}

} // namespace Swim::Replay::Internal

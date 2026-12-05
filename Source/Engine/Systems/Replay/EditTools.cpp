#include "Engine/Systems/Replay/EditTools.h"

#include "Engine/Systems/Replay/EditAudioEffects.h"
#include "Engine/Systems/Replay/EditBulletTime.h"
#include "Engine/Systems/Replay/EditCameraPaths.h"
#include "Engine/Systems/Replay/EditExport.h"
#include "Engine/Systems/Replay/EditMarkers.h"

#include "Engine/Systems/Replay/EditOps.h"
#include "Engine/Systems/Replay/EditPlayer.h"
#include "Engine/Systems/Replay/EditTransitions.h"
#include "Engine/Systems/Replay/EditValidation.h"
#include "Engine/Systems/Replay/ReplayToolsInternal.h"
#include "Engine/Systems/Replay/Runtime/TimelineAudio.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <limits>
#include <sstream>

// The edit-project tools: thin wrappers over EditOps, EditAudio and
// EditPlayer, each change one undo step of the project.
namespace Swim::Replay
{

	using Tooling::Json;
	using Tooling::ToolError;
	namespace Schema = Tooling::Schema;

	namespace
	{

		struct EditToolContext
		{
			EditToolsDesc Desc;
			std::vector<ClipboardClip> Clipboard;
			EditValidator Validator;
			std::map<std::string, std::string> LastSummary; // Per sequence.
		};

		using Context = std::shared_ptr<EditToolContext>;

		EditProject& ProjectOf(const Context& c)
		{
			if (!c->Desc.Project)
			{
				throw ToolError("no edit project");
			}

			return *c->Desc.Project;
		}

		EditSequence& SequenceOf(const Context& c, const Json& args)
		{
			EditProject& project = ProjectOf(c);

			if (args.Contains("sequence"))
			{
				EditSequence* sequence = project.FindSequence(args["sequence"].AsString());

				if (!sequence)
				{
					throw ToolError("no sequence '" + args["sequence"].AsString() + "'");
				}

				return *sequence;
			}

			return project.GetMain();
		}

		std::filesystem::path ResolvePath(const Context& c, const std::string& path)
		{
			const std::filesystem::path p(path);
			return p.is_relative() && !c->Desc.Root.empty() ? c->Desc.Root / p : p;
		}

		// The lint settings with players: the host's, else the edit player's (given the clip's
		// current project, so a change made since its last update counts).
		CameraLintDesc LintDesc(const Context& c)
		{
			CameraLintDesc desc = c->Desc.Lint;

			if (!desc.Player && c->Desc.Player)
			{
				EditPlayer* player = c->Desc.Player;
				desc.Player = [player](const EditClip& clip) -> ReplayPlayer*
				{
					ReplayPlayer* p = player->GetPlayer(clip.Id);

					if (p)
					{
						p->GetProject() = clip.Project;
					}

					return p;
				};
			}

			if (!desc.Player)
			{
				throw ToolError("no players to evaluate cameras with (give an edit player)");
			}

			return desc;
		}

		// The validation settings: the lint's, with the edit player's players when the host gave
		// none (no players: the camera checks are skipped).
		EditValidateDesc ValidateDesc(const Context& c)
		{
			EditValidateDesc desc;

			try
			{
				desc.Lint = LintDesc(c);
			}
			catch (const ToolError&)
			{
				desc.Lint = c->Desc.Lint;
			}

			return desc;
		}

		// cameras false: the structural checks only, opening no player (the automatic check
		// after every change, which must not stall loading clips).
		EditValidation Validate(const Context& c, const EditSequence& sequence, bool cameras = true)
		{
			return c->Validator.Validate(ProjectOf(c), sequence, cameras ? ValidateDesc(c) : EditValidateDesc{});
		}

		Json ValidationJson(const EditValidation& v)
		{
			Json issues = Json::MakeArray();

			for (const EditIssue& issue : v.Issues)
			{
				Json j = Json::MakeObject();
				j["check"] = issue.Check;
				j["severity"] = ToString(issue.Severity);

				if (issue.Clip != NoClip)
				{
					j["clip"] = static_cast<std::uint64_t>(issue.Clip);
				}

				j["firstFrame"] = static_cast<std::int64_t>(issue.FirstFrame);
				j["lastFrame"] = static_cast<std::int64_t>(issue.LastFrame);
				j["from"] = issue.From;
				j["to"] = issue.To;
				j["text"] = issue.Text;
				j["line"] = issue.Format();
				issues.Push(std::move(j));
			}

			Json r = Json::MakeObject();
			r["summary"] = v.Summary();
			r["errors"] = static_cast<std::uint64_t>(v.Errors());
			r["fps"] = v.Fps;
			r["issues"] = std::move(issues);
			return r;
		}

		Json LintJson(const CameraLintReport& report)
		{
			Json shots = Json::MakeArray();

			for (const CameraShotLint& shot : report.Shots)
			{
				Json j = Json::MakeObject();
				j["clip"] = static_cast<std::uint64_t>(shot.Clip);
				j["camera"] = shot.Camera;
				j["start"] = shot.Start;
				j["end"] = shot.End;
				j["peakSpeed"] = shot.PeakSpeed;
				j["peakTurn"] = shot.PeakTurn;
				j["carrier"] = shot.Carrier;
				Json issues = Json::MakeArray();

				for (const CameraLintIssue& issue : shot.Issues)
				{
					Json i = Json::MakeObject();
					i["check"] = issue.Check;
					i["from"] = issue.From;
					i["to"] = issue.To;
					i["value"] = issue.Value;
					i["detail"] = issue.Detail;
					issues.Push(std::move(i));
				}

				j["issues"] = std::move(issues);
				shots.Push(std::move(j));
			}

			Json warnings = Json::MakeArray();

			for (const std::string& w : report.Warnings)
			{
				warnings.Push(w);
			}

			Json r = Json::MakeObject();
			r["issues"] = static_cast<std::uint64_t>(report.IssueCount());
			r["shots"] = std::move(shots);
			r["warnings"] = std::move(warnings);
			return r;
		}

		std::vector<Vec3> ReadPoints(const Json& args, const char* field)
		{
			std::vector<Vec3> points;

			for (const Json& p : args[field].GetArray())
			{
				if (p.Size() != 3)
				{
					throw ToolError(std::string(field) + ": points are [x, y, z]");
				}

				points.push_back({ p[std::size_t{ 0 }].AsFloat(), p[std::size_t{ 1 }].AsFloat(), p[std::size_t{ 2 }].AsFloat() });
			}

			return points;
		}

		// One undo step; EditError (and bad arguments) become tool errors with nothing changed.
		void Edit(const Context& c, const std::function<void(EditProject&)>& change)
		{
			try
			{
				ApplyEdit(ProjectOf(c), change);
			}
			catch (const EditError& e)
			{
				throw ToolError(e.what());
			}
			catch (const std::invalid_argument& e)
			{
				throw ToolError(e.what());
			}
		}

		double Number(const Json& args, const char* field)
		{
			if (!args.Contains(field) || !args[field].IsNumber() || !std::isfinite(args[field].AsNumber()))
			{
				throw ToolError(std::string("give ") + field + " (a number)");
			}

			return args[field].AsNumber();
		}

		std::string Text(const Json& args, const char* field)
		{
			if (!args[field].IsString() || args[field].AsString().empty())
			{
				throw ToolError(std::string("give ") + field);
			}

			return args[field].AsString();
		}

		// A clip by "clip" (its id) or by "track" and "time".
		ClipId ClipOf(const EditSequence& sequence, const Json& args, const char* field = "clip")
		{
			if (args.Contains(field))
			{
				const auto id = static_cast<ClipId>(std::max<std::int64_t>(args[field].AsInt(0), 0));

				if (!sequence.FindClip(id))
				{
					throw ToolError("no clip " + std::to_string(id) + " in sequence " + sequence.Id);
				}

				return id;
			}

			if (args.Contains("track") && args.Contains("time"))
			{
				const EditTrack* track = sequence.FindTrack(args["track"].AsString());

				if (!track)
				{
					throw ToolError("no track " + args["track"].AsString());
				}

				const EditClip* clip = track->At(args["time"].AsNumber());

				if (!clip)
				{
					throw ToolError("no clip on " + track->Id + " at " + std::to_string(args["time"].AsNumber()));
				}

				return clip->Id;
			}

			throw ToolError(std::string("give ") + field + " (an id) or track and time");
		}

		std::vector<ClipId> ClipsOf(const EditSequence& sequence, const Json& args)
		{
			std::vector<ClipId> ids;

			for (const Json& id : args["clips"].GetArray())
			{
				const auto value = static_cast<ClipId>(std::max<std::int64_t>(id.AsInt(0), 0));

				if (!sequence.FindClip(value))
				{
					throw ToolError("no clip " + std::to_string(value));
				}

				ids.push_back(value);
			}

			if (ids.empty())
			{
				ids.push_back(ClipOf(sequence, args));
			}

			return ids;
		}

		Json Ids(const std::vector<ClipId>& ids)
		{
			Json array = Json::MakeArray();

			for (const ClipId id : ids)
			{
				array.Push(static_cast<std::uint64_t>(id));
			}

			return array;
		}

		Json TransitionJson(const Transition& t)
		{
			Json j = Json::MakeObject();
			j["kind"] = ToString(t.Kind);
			j["duration"] = t.Duration;

			if (t.Kind == TransitionKind::Fade || t.Kind == TransitionKind::Flash)
			{
				j["color"] = Internal::Times({ t.Color[0], t.Color[1], t.Color[2] });
			}

			if (t.Strength > 0.0f)
			{
				j["strength"] = t.Strength;
			}

			if (t.Kind == TransitionKind::WhipPan)
			{
				j["angle"] = t.Angle;
			}

			TransitionRegistryToJson(t, j);
			return j;
		}

		// A camera layer's keys (timeline and source seconds).
		Json CameraLayerKeysJson(const EditClip& clip)
		{
			Json keys = Json::MakeArray();

			for (const CameraLayerKey& k : ListCameraLayerKeys(clip))
			{
				Json j = Json::MakeObject();
				j["time"] = k.Time;
				j["source"] = k.Source;

				if (k.Position)
				{
					j["position"] = ToJson(*k.Position);
				}

				keys.Push(std::move(j));
			}

			Json r = Json::MakeObject();
			r["keys"] = std::move(keys);
			return r;
		}

		Json ClipJson(const EditClip& clip, const EditTrack& track)
		{
			Json j = Json::MakeObject();
			j["id"] = static_cast<std::uint64_t>(clip.Id);
			j["track"] = track.Id;
			j["name"] = clip.Name;
			j["source"] = clip.Source;
			j["start"] = clip.Start;
			j["end"] = clip.End();
			j["duration"] = clip.Duration;
			j["sourceIn"] = clip.SourceIn;
			j["sourceOut"] = clip.Freeze ? clip.SourceIn : clip.SourceIn + clip.Duration * clip.Speed;
			j["speed"] = clip.Speed;
			j["freeze"] = clip.Freeze;
			j["enabled"] = clip.Enabled;

			if (!clip.Group.empty())
			{
				j["group"] = clip.Group;
			}

			if (!clip.Picture.empty())
			{
				j["picture"] = clip.Picture;
				j["blend"] = ToString(clip.Blend);
			}

			if (clip.Enter.Kind != TransitionKind::Cut || !clip.Enter.Name.empty())
			{
				j["transition"] = TransitionJson(clip.Enter);
			}

			Json effects = Json::MakeArray();

			for (const auto& [name, track_] : clip.Effects.Floats)
			{
				effects.Push(name);
			}

			for (const auto& [name, track_] : clip.Effects.Colors)
			{
				effects.Push(name);
			}

			j["effects"] = std::move(effects);

			if (!clip.Lut.empty())
			{
				j["lut"] = clip.Lut;
			}

			if (!clip.Color.empty())
			{
				j["color"] = clip.Color;
			}

			if (!clip.Stack.empty())
			{
				Json stack = Json::MakeArray();

				for (const ClipEffect& effect : clip.Stack)
				{
					stack.Push(effect.Effect);
				}

				j["stack"] = std::move(stack);
			}

			if (clip.Text)
			{
				j["text"] = ToJson(*clip.Text);
			}

			if (clip.Camera)
			{
				j["camera"] = CameraLayerKeysJson(clip);
			}

			if (track.Kind == TrackKind::Video)
			{
				Json cameras = Json::MakeArray();

				for (const auto& [name, rig] : clip.Project.Cameras)
				{
					cameras.Push(name);
				}

				j["cameras"] = std::move(cameras);
				j["remapped"] = !clip.Project.TimeRemap.empty();
			}

			if (track.Kind == TrackKind::Audio)
			{
				j["gain"] = clip.Gain;
				j["fadeIn"] = clip.FadeIn;
				j["fadeOut"] = clip.FadeOut;
				j["muted"] = clip.Muted;
			}

			return j;
		}

		Json TrackJson(const EditTrack& track)
		{
			Json j = Json::MakeObject();
			j["id"] = track.Id;
			j["kind"] = ToString(track.Kind);
			j["name"] = track.Name;
			j["clips"] = static_cast<std::uint64_t>(track.Clips.size());
			j["muted"] = track.Muted;
			j["solo"] = track.Solo;
			j["locked"] = track.Locked;

			if (track.Kind == TrackKind::Audio)
			{
				j["volume"] = track.Volume;
				j["pan"] = track.Pan;
			}

			if (track.Kind == TrackKind::Fx)
			{
				j["fx"] = static_cast<std::uint64_t>(track.Fx.size());
			}

			return j;
		}

		Json ClipResult(const EditSequence& sequence, ClipId id)
		{
			const EditTrack* track = nullptr;
			const EditClip* clip = sequence.FindClip(id, &track);
			return clip ? ClipJson(*clip, *track) : Json(nullptr);
		}

		const EditClip& ClipRef(const EditSequence& sequence, ClipId id, const EditTrack** track = nullptr)
		{
			const EditClip* clip = sequence.FindClip(id, track);

			if (!clip)
			{
				throw ToolError("no clip " + std::to_string(id));
			}

			return *clip;
		}

		Transition ReadTransition(const Json& args)
		{
			Transition t;

			if (!ParseTransitionKind(args["kind"].AsString("crossfade"), t.Kind))
			{
				throw ToolError("unknown transition kind " + args["kind"].AsString());
			}

			t.Duration = std::max(args["duration"].AsNumber(t.Kind == TransitionKind::Cut ? 0.0 : 0.5), 0.0);
			t.Color = Internal::ReadVec3(args, "color").value_or(Vec3{ 0.0f, 0.0f, 0.0f });
			t.Strength = std::max(args["strength"].AsFloat(0.0f), 0.0f);
			t.Angle = args["angle"].AsFloat(0.0f);
			return t;
		}

		// A source (bin item id) by "source", or the source of "clip".
		std::string SourceOf(const Context& c, const Json& args)
		{
			if (args.Contains("source"))
			{
				const std::string id = args["source"].AsString();

				if (!ProjectOf(c).FindBin(id))
				{
					throw ToolError("no bin item " + id);
				}

				return id;
			}

			const EditSequence& sequence = SequenceOf(c, args);
			return ClipRef(sequence, ClipOf(sequence, args)).Source;
		}

		Json ProjectInfo(const EditProject& project)
		{
			Json j = Json::MakeObject();
			j["name"] = project.Name;
			j["folder"] = project.GetFolder().string();
			j["main"] = project.Main;
			j["bin"] = static_cast<std::uint64_t>(project.Bin.size());
			Json sequences = Json::MakeArray();

			for (const EditSequence& s : project.Sequences)
			{
				Json sj = Json::MakeObject();
				sj["id"] = s.Id;
				sj["name"] = s.Name;
				sj["length"] = s.Length();
				sj["tracks"] = static_cast<std::uint64_t>(s.Tracks.size());
				sequences.Push(std::move(sj));
			}

			j["sequences"] = std::move(sequences);
			j["canUndo"] = project.CanUndo();
			j["canRedo"] = project.CanRedo();
			j["historyPosition"] = static_cast<std::uint64_t>(project.GetHistoryPosition());
			j["historySteps"] = static_cast<std::uint64_t>(project.GetHistory().size());
			j["revision"] = project.GetRevision();
			return j;
		}

		Json SequenceSchema()
		{
			return Schema::String("Sequence id (default the main one).");
		}

		Json ClipSchema()
		{
			return Schema::Integer("Clip id (or give track and time).");
		}

		Json::Object ClipArgs(Json::Object extra = {})
		{
			Json::Object fields{ { "sequence", SequenceSchema() }, { "clip", ClipSchema() },
				{ "track", Schema::String("Track id (with time, instead of clip).") },
				{ "time", Schema::Number("Timeline seconds (with track, instead of clip).") } };

			for (auto& [key, value] : extra)
			{
				fields[key] = std::move(value);
			}

			return fields;
		}

		std::vector<double> ReadTimes(const Json& args, const char* field)
		{
			std::vector<double> times;

			for (const Json& t : args[field].GetArray())
			{
				if (t.IsNumber() && std::isfinite(t.AsNumber()))
				{
					times.push_back(t.AsNumber());
				}
			}

			return times;
		}

		// Timeline times of hits: an audio clip's analysis of a kind ("audioClip" + "kind"), or
		// "times" as given.
		std::vector<double> HitTimes(const Context& c, const EditSequence& sequence, const Json& args)
		{
			if (args.Contains("times"))
			{
				return ReadTimes(args, "times");
			}

			const ClipId audio = ClipOf(sequence, args, "audioClip");
			const auto times = ClipAnalysisTimes(ProjectOf(c), ClipRef(sequence, audio), args["kind"].AsString("low"));

			if (times.empty())
			{
				throw ToolError("no analysis times of that kind in the audio clip (run audio.analyze first)");
			}

			return times;
		}

		void RegisterProjectTools(
			const Context& c, const std::function<void(std::string, std::string, Json, std::function<Json(const Json&)>)>& add)
		{
			add("project.info", "The project: name, folder, bin size, sequences with lengths, undo state.", Schema::Object(),
				[c](const Json&)
				{
					return ProjectInfo(ProjectOf(c));
				});
			add("project.new", "Starts an empty project (main sequence with V1, A1, X1 adjustment and F1 FX tracks) in a folder.",
				Schema::Object({ { "name", Schema::String("Project name.") },
					{ "folder", Schema::String("Project folder (project.json, media/, assets/, analysis/).") } }),
				[c](const Json& args)
				{
					// One undo step like any change (the history and revision keep counting).
					Edit(c,
						[&](EditProject& project)
						{
							const EditProject fresh;
							project.Name = args["name"].AsString("Untitled");
							project.Bin.clear();
							project.Sequences = fresh.Sequences;
							project.Main = fresh.Main;
							project.Analyses.clear();
						});
					EditProject& project = ProjectOf(c);

					if (args.Contains("folder"))
					{
						project.SetFolder(ResolvePath(c, args["folder"].AsString()));
					}

					return ProjectInfo(project);
				});
			add("project.save", "Saves the project folder (default its current folder).",
				Schema::Object({ { "folder", Schema::String("Project folder.") } }),
				[c](const Json& args)
				{
					EditProject& project = ProjectOf(c);
					const auto folder = args.Contains("folder") ? ResolvePath(c, args["folder"].AsString()) : project.GetFolder();

					if (folder.empty())
					{
						throw ToolError("give folder (the project has none yet)");
					}

					std::string error;

					if (!project.Save(folder, &error))
					{
						throw ToolError(error);
					}

					return ProjectInfo(project);
				});
			add("project.load", "Opens a project folder.",
				Schema::Object({ { "folder", Schema::String("Project folder.") } }, { "folder" }),
				[c](const Json& args)
				{
					EditProject& project = ProjectOf(c);
					std::string error;

					if (!project.Load(ResolvePath(c, Text(args, "folder")), &error))
					{
						throw ToolError(error);
					}

					return ProjectInfo(project);
				});
			add("project.undo", "Undoes the last change.", Schema::Object(),
				[c](const Json&)
				{
					if (!ProjectOf(c).Undo())
					{
						throw ToolError("nothing to undo");
					}

					return ProjectInfo(ProjectOf(c));
				});
			add("project.redo", "Redoes the last undone change.", Schema::Object(),
				[c](const Json&)
				{
					if (!ProjectOf(c).Redo())
					{
						throw ToolError("nothing to redo");
					}

					return ProjectInfo(ProjectOf(c));
				});
			add("project.history",
				"The undo history, oldest first: each step's label and size. Steps before position are done, the rest undone "
				"(redoable). Memory-bounded: past the budget the oldest steps go.",
				Schema::Object(),
				[c](const Json&)
				{
					const EditProject& project = ProjectOf(c);
					Json steps = Json::MakeArray();

					for (const EditHistoryEntry& entry : project.GetHistory())
					{
						Json step = Json::MakeObject();
						step["label"] = entry.Label;
						step["bytes"] = static_cast<std::uint64_t>(entry.Bytes);
						steps.Push(std::move(step));
					}

					Json r = Json::MakeObject();
					r["steps"] = std::move(steps);
					r["position"] = static_cast<std::uint64_t>(project.GetHistoryPosition());
					r["bytes"] = static_cast<std::uint64_t>(project.GetHistoryBytes());
					r["budget"] = static_cast<std::uint64_t>(project.GetHistoryBudget());
					return r;
				});
			add("project.history_jump", "Undoes or redoes to a history position (project.history): 0 is before every step kept.",
				Schema::Object({ { "position", Schema::Integer("Steps done afterwards.") } }, { "position" }),
				[c](const Json& args)
				{
					const std::int64_t position = args["position"].AsInt(-1);

					if (position < 0 || !ProjectOf(c).JumpToHistory(static_cast<std::size_t>(position)))
					{
						throw ToolError("position is 0.." + std::to_string(ProjectOf(c).GetHistory().size()));
					}

					return ProjectInfo(ProjectOf(c));
				});
		}

		void RegisterBinTools(
			const Context& c, const std::function<void(std::string, std::string, Json, std::function<Json(const Json&)>)>& add)
		{
			add("bin.import",
				"Adds a recording, audio file (mp3, wav, ogg, flac), LUT, image (png, jpg) or model (.gltf with its files, .glb, .obj "
				"with its .mtl and textures: converted to glTF) to the bin, copied into the project's media folder with its original "
				"path and a content hash. A "
				"recording's cached assets go into the project's asset store; keyOnly lists assets it holds only by key (repairable).",
				Schema::Object(
					{ { "path", Schema::String("File to import.") },
						{ "kind", Schema::Enum({ "recording", "audio", "lut", "image", "model" }, "Default from the extension.") },
						{ "duration", Schema::Number("Seconds (audio: probed when omitted).") },
						{ "copy", Schema::Boolean("Copy into media/ (default true).") } },
					{ "path" }),
				[c](const Json& args)
				{
					const std::filesystem::path file = ResolvePath(c, Text(args, "path"));
					std::string ext = file.extension().string();
					std::transform(ext.begin(), ext.end(), ext.begin(),
						[](unsigned char ch)
						{
							return static_cast<char>(std::tolower(ch));
						});
					BinKind kind = ext == ".mp3" || ext == ".wav" || ext == ".ogg" || ext == ".flac" ? BinKind::Audio
						: ext == ".cube"															 ? BinKind::Lut
						: ext == ".png" || ext == ".jpg" || ext == ".jpeg"							 ? BinKind::Image
						: ext == ".gltf" || ext == ".glb" || ext == ".obj"							 ? BinKind::Model
																									 : BinKind::Recording;

					if (args.Contains("kind") && !ParseBinKind(args["kind"].AsString(), kind))
					{
						throw ToolError("unknown kind " + args["kind"].AsString());
					}

					double duration = args["duration"].AsNumber(0.0);

					if (kind == BinKind::Audio && duration <= 0.0 && c->Desc.ProbeAudio)
					{
						duration = c->Desc.ProbeAudio(file);
					}

					ImportReport report;
					Edit(c,
						[&](EditProject& project)
						{
							report = ImportMedia(project, file, kind, c->Desc.Store, duration, args["copy"].AsBool(true));
						});
					Json r = Json::MakeObject();
					r["id"] = report.Id;
					const BinItem* item = ProjectOf(c).FindBin(report.Id);
					r["path"] = item ? item->Path : std::string();
					r["duration"] = item ? item->Duration : 0.0;
					r["assets"] = static_cast<std::uint64_t>(report.Assets.Assets);
					r["added"] = static_cast<std::uint64_t>(report.Assets.Added);
					r["deduplicated"] = static_cast<std::uint64_t>(report.Assets.Deduplicated);
					r["keyOnly"] = static_cast<std::uint64_t>(report.Assets.KeyOnly.size());
					return r;
				});
			add("bin.list",
				"The bin's items (id, kind, name, path, original, hash, duration, folder), whether each file is missing, and whether "
				"each has an audio analysis. kind filters (recording, audio, lut, image, model).",
				Schema::Object({ { "kind", Schema::String("Only this kind.") } }),
				[c](const Json& args)
				{
					Json items = Json::MakeArray();
					std::error_code ec;

					for (const BinItem& item : ProjectOf(c).Bin)
					{
						if (args.Contains("kind") && args["kind"].AsString() != ToString(item.Kind))
						{
							continue;
						}

						Json j = Json::MakeObject();
						j["id"] = item.Id;
						j["kind"] = ToString(item.Kind);
						j["name"] = item.Name;
						j["path"] = item.Path;
						j["original"] = item.Original;
						j["hash"] = item.Hash;
						j["missing"] = !std::filesystem::exists(ProjectOf(c).Resolve(item.Path), ec);
						j["duration"] = item.Duration;
						j["folder"] = item.Folder;

						if (const auto it = ProjectOf(c).Analyses.find(item.Id); it != ProjectOf(c).Analyses.end())
						{
							j["analysis"] = it->second.HasRhythm ? "full" : "waveform";
						}

						items.Push(std::move(j));
					}

					return items;
				});
			add("bin.remove", "Removes a bin item no clip uses.", Schema::Object({ { "id", Schema::String("Bin item id.") } }, { "id" }),
				[c](const Json& args)
				{
					const std::string id = Text(args, "id");
					Edit(c,
						[&](EditProject& project)
						{
							for (const EditSequence& s : project.Sequences)
							{
								for (const EditTrack& t : s.Tracks)
								{
									for (const EditClip& clip : t.Clips)
									{
										const bool object = std::any_of(clip.Objects.begin(), clip.Objects.end(),
											[&](const SceneObject& o)
											{
												return o.Model == id;
											});

										if (clip.Source == id || clip.Lut == id || clip.Picture == id || object)
										{
											throw EditError("clip " + std::to_string(clip.Id) + " uses " + id);
										}
									}
								}
							}

							const auto before = project.Bin.size();
							std::erase_if(project.Bin,
								[&](const BinItem& item)
								{
									return item.Id == id;
								});

							if (project.Bin.size() == before)
							{
								throw EditError("no bin item " + id);
							}

							project.Analyses.erase(id);
						});
					return ProjectInfo(ProjectOf(c));
				});
			add("bin.missing", "Bin items whose file is gone: id, kind, the expected path, the original path and whether it still exists.",
				Schema::Object(),
				[c](const Json&)
				{
					Json items = Json::MakeArray();

					for (const MissingMedia& m : FindMissingMedia(ProjectOf(c)))
					{
						Json j = Json::MakeObject();
						j["id"] = m.Id;
						j["kind"] = ToString(m.Kind);
						j["path"] = m.Path;
						j["original"] = m.Original;
						j["originalExists"] = m.OriginalExists;
						items.Push(std::move(j));
					}

					Json r = Json::MakeObject();
					r["missing"] = std::move(items);
					return r;
				});
			add("bin.relink",
				"Points a bin item at another file (imported again: copied into media/, OBJ converted); every clip keeps using it. "
				"hashMatches false: the file differs from what was imported. Without path: its original path.",
				Schema::Object({ { "id", Schema::String("Bin item id.") }, { "path", Schema::String("The file (default: the original).") },
								   { "copy", Schema::Boolean("Copy into media/ (default true).") } },
					{ "id" }),
				[c](const Json& args)
				{
					const std::string id = Text(args, "id");
					const BinItem* item = ProjectOf(c).FindBin(id);

					if (!item)
					{
						throw ToolError("no bin item " + id);
					}

					const std::filesystem::path file = args.Contains("path")
						? ResolvePath(c, Text(args, "path"))
						: std::filesystem::path(std::u8string(item->Original.begin(), item->Original.end()));
					RelinkReport report;
					Edit(c,
						[&](EditProject& project)
						{
							report = RelinkMedia(project, id, file, args["copy"].AsBool(true));
						});
					Json r = Json::MakeObject();
					r["id"] = id;
					r["path"] = report.Path;
					r["hashMatches"] = report.HashMatches;
					return r;
				});
			add("bin.rename", "Renames a bin item (its display name; files stay).",
				Schema::Object({ { "id", Schema::String("Bin item id.") }, { "name", Schema::String("New name.") } }, { "id", "name" }),
				[c](const Json& args)
				{
					Edit(c,
						[&](EditProject& project)
						{
							for (BinItem& item : project.Bin)
							{
								if (item.Id == Text(args, "id"))
								{
									item.Name = Text(args, "name");
									return;
								}
							}

							throw EditError("no bin item " + Text(args, "id"));
						});
					return ProjectInfo(ProjectOf(c));
				});
			add("picture.place",
				"Places an image bin item as a picture clip on a video track (over what is below; move, scale, rotate and fade it "
				"with transform.key). Returns the clip.",
				Schema::Object({ { "sequence", SequenceSchema() }, { "image", Schema::String("Image bin item id.") },
								   { "track", Schema::String("Video track (default V2, made when missing).") },
								   { "start", Schema::Number("Timeline seconds.") }, { "duration", Schema::Number("Seconds (default 5).") },
								   { "blend", Schema::String("normal (default), add, multiply or screen.") } },
					{ "image", "start" }),
				[c](const Json& args)
				{
					ClipId id = NoClip;
					Edit(c,
						[&](EditProject& project)
						{
							EditSequence& s = SequenceOf(c, args);
							const std::string track = args.Contains("track") ? Text(args, "track") : "V2";

							for (int added = 0; !s.FindTrack(track) && track.starts_with("V") && added < 8; ++added)
							{
								AddTrack(s, TrackKind::Video);
							}

							id = AddPictureClip(
								project, s, track, Text(args, "image"), Number(args, "start"), args["duration"].AsNumber(5.0));

							if (args.Contains("blend") && !ParsePictureBlend(Text(args, "blend"), s.FindClip(id)->Blend))
							{
								throw EditError("unknown blend " + Text(args, "blend"));
							}
						});
					return ClipResult(SequenceOf(c, args), id);
				});
			add("picture.blend", "Sets how a picture clip mixes with what is below it.",
				Schema::Object(ClipArgs({ { "blend", Schema::String("normal, add, multiply or screen.") } })),
				[c](const Json& args)
				{
					ClipId id = NoClip;
					Edit(c,
						[&](EditProject&)
						{
							EditSequence& s = SequenceOf(c, args);
							id = ClipOf(s, args);
							EditClip& clip = *s.FindClip(id);

							if (clip.Picture.empty())
							{
								throw EditError("not a picture clip");
							}

							if (!ParsePictureBlend(Text(args, "blend"), clip.Blend))
							{
								throw EditError("unknown blend " + Text(args, "blend"));
							}
						});
					return ClipResult(SequenceOf(c, args), id);
				});
			add("bin.move", "Moves bin items into a bin folder (\"/\" between levels; empty: the root).",
				Schema::Object({ { "items", Schema::ArrayOf(Schema::String("Bin item id."), "Bin item ids.") },
								   { "folder", Schema::String("Folder path, e.g. \"Fights/Day 2\".") } },
					{ "items", "folder" }),
				[c](const Json& args)
				{
					// Normalised: no empty levels, no outer spaces.
					std::string folder;
					const std::string raw = args["folder"].AsString();

					for (std::size_t at = 0; at <= raw.size();)
					{
						const std::size_t end = std::min(raw.find('/', at), raw.size());
						std::string part = raw.substr(at, end - at);
						part.erase(0, part.find_first_not_of(' '));
						part.erase(part.find_last_not_of(' ') + 1);

						if (!part.empty())
						{
							folder += (folder.empty() ? "" : "/") + part;
						}

						at = end + 1;
					}

					std::vector<std::string> ids;

					for (const Json& id : args["items"].GetArray())
					{
						ids.push_back(id.AsString());
					}

					Edit(c,
						[&](EditProject& project)
						{
							for (const std::string& id : ids)
							{
								if (!project.FindBin(id))
								{
									throw EditError("no bin item " + id);
								}
							}

							for (BinItem& item : project.Bin)
							{
								if (std::find(ids.begin(), ids.end(), item.Id) != ids.end())
								{
									item.Folder = folder;
								}
							}
						});
					return ProjectInfo(ProjectOf(c));
				});
		}

		void RegisterTimelineTools(
			const Context& c, const std::function<void(std::string, std::string, Json, std::function<Json(const Json&)>)>& add)
		{
			add("timeline.describe",
				"A compact text dump of a sequence: grid, tracks with their clips (#id start-end source window, speed, transition, "
				"group), FX and markers; lint adds the validation (camera lint and sequence checks, as timeline.validate).",
				Schema::Object({ { "sequence", SequenceSchema() }, { "lint", Schema::Boolean("Append the validation.") } }),
				[c](const Json& args)
				{
					Json r = Json::MakeObject();
					std::string text = DescribeTimeline(ProjectOf(c), SequenceOf(c, args));

					if (args["lint"].AsBool(false))
					{
						text += Validate(c, SequenceOf(c, args)).Format();
					}

					r["text"] = std::move(text);
					return r;
				});
			add("timeline.validate",
				"Every authoring problem in a sequence, coalesced into frame ranges with a severity: the camera lint (speed_floor, "
				"multi_move, tracking, pov_subject_gone, subject_invalid, empty_world, cut_mismatch) and the sequence checks "
				"(duplicate_events, handles, fx_unreachable). Each issue reads 'frames N-M (t a-b), clip X: check: text'.",
				Schema::Object({ { "sequence", SequenceSchema() } }),
				[c](const Json& args)
				{
					return ValidationJson(Validate(c, SequenceOf(c, args)));
				});
			add("timeline.set", "Changes the sequence's fps, name or grid (bpm 0: no grid; offset is a bar line).",
				Schema::Object({ { "sequence", SequenceSchema() }, { "name", Schema::String("Name.") },
					{ "fps", Schema::Number("Frame rate.") }, { "bpm", Schema::Number("Tempo.") },
					{ "offset", Schema::Number("A bar line, timeline seconds.") }, { "beatsPerBar", Schema::Integer("Default 4.") } }),
				[c](const Json& args)
				{
					Edit(c,
						[&](EditProject&)
						{
							EditSequence& s = SequenceOf(c, args);
							s.Name = args["name"].AsString(s.Name);
							s.Fps = std::clamp(args["fps"].AsNumber(s.Fps), 1.0, 240.0);
							s.Grid.Bpm = std::clamp(args["bpm"].AsNumber(s.Grid.Bpm), 0.0, 400.0);
							s.Grid.Offset = args["offset"].AsNumber(s.Grid.Offset);
							s.Grid.BeatsPerBar =
								static_cast<std::uint32_t>(std::clamp<std::int64_t>(args["beatsPerBar"].AsInt(s.Grid.BeatsPerBar), 1, 16));
						});
					Json r = Json::MakeObject();
					const EditSequence& s = SequenceOf(c, args);
					r["fps"] = s.Fps;
					r["bpm"] = s.Grid.Bpm;
					r["offset"] = s.Grid.Offset;
					r["beatsPerBar"] = s.Grid.BeatsPerBar;
					return r;
				});
			add("timeline.snap",
				"The nearest snap target to a time within tolerance: playhead, clip edges, markers, beats (the active grid at the time).",
				Schema::Object({ { "sequence", SequenceSchema() }, { "time", Schema::Number("Timeline seconds.") },
								   { "tolerance", Schema::Number("Seconds (default 0.1).") }, { "ignore", ClipSchema() } },
					{ "time" }),
				[c](const Json& args)
				{
					EditSequence copy = SequenceOf(c, args);
					const double time = Number(args, "time");
					copy.Grid = ActiveGrid(ProjectOf(c), copy, time);
					std::optional<double> playhead;

					if (c->Desc.Player)
					{
						playhead = c->Desc.Player->GetTime();
					}

					Json r = Json::MakeObject();
					const std::vector<double> marked = MarkerTimes(SequenceMarkers(ProjectOf(c), SequenceOf(c, args)));
					r["time"] = SnapTime(copy, time, args["tolerance"].AsNumber(0.1), playhead,
						static_cast<ClipId>(std::max<std::int64_t>(args["ignore"].AsInt(0), 0)), marked);
					return r;
				});
			add("timeline.snap_rhythm",
				"The nearest beat, bar or section start to a time (beats and bars from the active grid; sections from analysed "
				"audio clips and section markers). time is null when there is none within maxDistance.",
				Schema::Object({ { "sequence", SequenceSchema() }, { "time", Schema::Number("Timeline seconds.") },
								   { "kind", Schema::Enum({ "beat", "bar", "section" }, "Default beat.") },
								   { "maxDistance", Schema::Number("Seconds (default any).") } },
					{ "time" }),
				[c](const Json& args)
				{
					RhythmSnap kind = RhythmSnap::Beat;

					if (!ParseRhythmSnap(args["kind"].AsString("beat"), kind))
					{
						throw ToolError("kind is beat, bar or section");
					}

					const double time = Number(args, "time");
					const auto snapped = SnapToRhythm(ProjectOf(c), SequenceOf(c, args), time, kind, args["maxDistance"].AsNumber(1.0e300));
					Json r = Json::MakeObject();
					r["time"] = snapped ? Json(*snapped) : Json(nullptr);
					r["snapped"] = snapped.has_value() && *snapped != time;
					return r;
				});
			add("timeline.grid",
				"Bars or beats of the active grid over a range (the analysed audio under each time, else the sequence grid).",
				Schema::Object({ { "sequence", SequenceSchema() }, { "from", Schema::Number("Default 0.") },
					{ "to", Schema::Number("Default the sequence's end.") }, { "bars", Schema::Boolean("Bars only.") } }),
				[c](const Json& args)
				{
					const EditSequence& s = SequenceOf(c, args);
					const double from = args["from"].AsNumber(0.0);
					const double to = args["to"].AsNumber(s.Length());
					const TimelineGrid grid = ActiveGrid(ProjectOf(c), s, from);
					Json r = Json::MakeObject();
					r["bpm"] = grid.Bpm;
					r["offset"] = grid.Offset;
					r["beatsPerBar"] = grid.BeatsPerBar;
					r["times"] = Internal::Times(grid.Beats(from, to, args["bars"].AsBool(false)));
					return r;
				});
		}

		void RegisterTrackTools(
			const Context& c, const std::function<void(std::string, std::string, Json, std::function<Json(const Json&)>)>& add)
		{
			add("track.list", "The sequence's tracks (video tracks later in the list sit higher).",
				Schema::Object({ { "sequence", SequenceSchema() } }),
				[c](const Json& args)
				{
					Json tracks = Json::MakeArray();

					for (const EditTrack& t : SequenceOf(c, args).Tracks)
					{
						tracks.Push(TrackJson(t));
					}

					return tracks;
				});
			add("track.add", "Adds a track (video tracks go on top).",
				Schema::Object(
					{ { "sequence", SequenceSchema() }, { "kind", Schema::Enum({ "video", "audio", "adjustment", "fx" }, "Kind.") },
						{ "name", Schema::String("Name.") } },
					{ "kind" }),
				[c](const Json& args)
				{
					TrackKind kind{};

					if (!ParseTrackKind(args["kind"].AsString(), kind))
					{
						throw ToolError("unknown track kind " + args["kind"].AsString());
					}

					std::string id;
					Edit(c,
						[&](EditProject&)
						{
							id = AddTrack(SequenceOf(c, args), kind, args["name"].AsString(""));
						});
					return TrackJson(*SequenceOf(c, args).FindTrack(id));
				});
			add("track.remove", "Removes a track and its clips.",
				Schema::Object({ { "sequence", SequenceSchema() }, { "track", Schema::String("Track id.") } }, { "track" }),
				[c](const Json& args)
				{
					Edit(c,
						[&](EditProject&)
						{
							RemoveTrack(SequenceOf(c, args), Text(args, "track"));
						});
					Json r = Json::MakeObject();
					r["ok"] = true;
					return r;
				});
			add("track.set", "Changes a track: name, muted, solo, locked, volume (or volumeDb) and pan (audio).",
				Schema::Object(
					{ { "sequence", SequenceSchema() }, { "track", Schema::String("Track id.") }, { "name", Schema::String("Name.") },
						{ "muted", Schema::Boolean("Muted (video: hidden).") }, { "solo", Schema::Boolean("Solo (audio).") },
						{ "locked", Schema::Boolean("Locked against ripple and razor.") }, { "volume", Schema::Number("Linear gain.") },
						{ "volumeDb", Schema::Number("Gain in dB.") }, { "pan", Schema::Number("-1..1.") } },
					{ "track" }),
				[c](const Json& args)
				{
					Edit(c,
						[&](EditProject&)
						{
							EditTrack* t = SequenceOf(c, args).FindTrack(Text(args, "track"));

							if (!t)
							{
								throw EditError("no track " + args["track"].AsString());
							}

							t->Name = args["name"].AsString(t->Name);
							t->Muted = args["muted"].AsBool(t->Muted);
							t->Solo = args["solo"].AsBool(t->Solo);
							t->Locked = args["locked"].AsBool(t->Locked);
							t->Volume = std::clamp(args["volume"].AsFloat(t->Volume), 0.0f, 16.0f);

							if (args.Contains("volumeDb"))
							{
								t->Volume = std::clamp(std::pow(10.0f, args["volumeDb"].AsFloat(0.0f) / 20.0f), 0.0f, 16.0f);
							}

							t->Pan = std::clamp(args["pan"].AsFloat(t->Pan), -1.0f, 1.0f);
						});
					return TrackJson(*SequenceOf(c, args).FindTrack(args["track"].AsString()));
				});
		}

		void RegisterClipTools(
			const Context& c, const std::function<void(std::string, std::string, Json, std::function<Json(const Json&)>)>& add)
		{
			add("clip.get", "One clip in full: placement, source window, speed, transition, effects, cameras, audio settings.",
				Schema::Object(ClipArgs()),
				[c](const Json& args)
				{
					const EditSequence& s = SequenceOf(c, args);
					return ClipResult(s, ClipOf(s, args));
				});
			add("clip.list", "The clips of a track (or every track).",
				Schema::Object({ { "sequence", SequenceSchema() }, { "track", Schema::String("Track id (default all).") } }),
				[c](const Json& args)
				{
					Json clips = Json::MakeArray();

					for (const EditTrack& t : SequenceOf(c, args).Tracks)
					{
						if (args.Contains("track") && t.Id != args["track"].AsString())
						{
							continue;
						}

						for (const EditClip& clip : t.Clips)
						{
							clips.Push(ClipJson(clip, t));
						}
					}

					return clips;
				});
			add("clip.insert",
				"Places a source range on a track at a time: overwrite (default), insert (later clips on the track move right), or "
				"ripple_all (every unlocked track moves).",
				Schema::Object(
					{ { "sequence", SequenceSchema() }, { "track", Schema::String("Track id.") },
						{ "source", Schema::String("Bin item id or seq:<id>.") }, { "sourceIn", Schema::Number("Default 0.") },
						{ "sourceOut", Schema::Number("Default the end of the source.") }, { "at", Schema::Number("Timeline seconds.") },
						{ "mode", Schema::Enum({ "overwrite", "insert", "ripple_all" }, "Default overwrite.") },
						{ "snap", Schema::Number("Snap 'at' within this many seconds (0: off).") } },
					{ "track", "source", "at" }),
				[c](const Json& args)
				{
					ClipId id = NoClip;
					const std::string mode = args["mode"].AsString("overwrite");
					Edit(c,
						[&](EditProject& project)
						{
							EditSequence& s = SequenceOf(c, args);
							double at = Number(args, "at");

							if (args["snap"].AsNumber(0.0) > 0.0)
							{
								at = SnapTime(s, at, args["snap"].AsNumber(0.0));
							}

							id = InsertClip(project, s, Text(args, "track"), Text(args, "source"), args["sourceIn"].AsNumber(0.0),
								args["sourceOut"].AsNumber(-1.0), at, mode != "overwrite", mode == "ripple_all");
						});
					return ClipResult(SequenceOf(c, args), id);
				});
			add("clip.adjustment", "An adjustment clip (effects and grade over everything below) on an adjustment track.",
				Schema::Object({ { "sequence", SequenceSchema() }, { "track", Schema::String("Adjustment track (default X1).") },
								   { "at", Schema::Number("Timeline seconds.") }, { "duration", Schema::Number("Seconds.") } },
					{ "at", "duration" }),
				[c](const Json& args)
				{
					ClipId id = NoClip;
					Edit(c,
						[&](EditProject& project)
						{
							id = AddAdjustmentClip(
								project, SequenceOf(c, args), args["track"].AsString("X1"), Number(args, "at"), Number(args, "duration"));
						});
					return ClipResult(SequenceOf(c, args), id);
				});
			add("clip.split",
				"Razor: cuts a clip at a time (or every unlocked track with all); nothing else on the track moves. snap: the cut "
				"lands on the playhead, a clip edge, marker or beat within that many seconds. Returns the right parts.",
				Schema::Object(
					ClipArgs({ { "at", Schema::Number("Cut time (default time).") }, { "all", Schema::Boolean("Every unlocked track.") },
						{ "snap", Schema::Number("Snap within this many seconds (0: off).") } })),
				[c](const Json& args)
				{
					std::vector<ClipId> parts;
					Edit(c,
						[&](EditProject& project)
						{
							EditSequence& s = SequenceOf(c, args);
							double at = args.Contains("at") ? Number(args, "at") : Number(args, "time");

							if (const double snap = args["snap"].AsNumber(0.0); snap > 0.0)
							{
								std::optional<double> playhead;

								if (c->Desc.Player)
								{
									playhead = c->Desc.Player->GetTime();
								}

								const std::vector<double> marked = MarkerTimes(SequenceMarkers(project, s));
								at = SnapTime(s, at, snap, playhead, args["all"].AsBool(false) ? NoClip : ClipOf(s, args), marked);
							}

							if (args["all"].AsBool(false))
							{
								parts = SplitAt(project, s, at);
							}
							else
							{
								parts.push_back(SplitClip(project, s, ClipOf(s, args), at));
							}
						});
					Json r = Json::MakeObject();
					r["parts"] = Ids(parts);
					return r;
				});
			add("clip.trim", "Moves a clip's in or out edge to a time (clamped to its source and, without ripple, its neighbours).",
				Schema::Object(
					ClipArgs({ { "edge", Schema::Enum({ "in", "out" }, "Which edge.") }, { "to", Schema::Number("Timeline seconds.") },
						{ "ripple", Schema::Boolean("Shift later clips on the track by the change.") } })),
				[c](const Json& args)
				{
					ClipId id = NoClip;
					Edit(c,
						[&](EditProject& project)
						{
							EditSequence& s = SequenceOf(c, args);
							id = ClipOf(s, args);
							TrimClip(project, s, id, args["edge"].AsString("out") == "in" ? ClipEdge::In : ClipEdge::Out,
								Number(args, "to"), args["ripple"].AsBool(false));
						});
					return ClipResult(SequenceOf(c, args), id);
				});
			add("clip.move", "Moves a clip (and its group) to a start time and optionally another track of the same kind; overwrites.",
				Schema::Object(ClipArgs({ { "start", Schema::Number("New start.") }, { "toTrack", Schema::String("Destination track.") },
					{ "snap", Schema::Number("Snap within this many seconds (0: off).") } })),
				[c](const Json& args)
				{
					ClipId id = NoClip;
					Edit(c,
						[&](EditProject& project)
						{
							EditSequence& s = SequenceOf(c, args);
							id = ClipOf(s, args);
							double start = Number(args, "start");

							if (args["snap"].AsNumber(0.0) > 0.0)
							{
								std::optional<double> playhead;

								if (c->Desc.Player)
								{
									playhead = c->Desc.Player->GetTime();
								}

								const std::vector<double> marked = MarkerTimes(SequenceMarkers(project, s));
								start = SnapClipStart(s, id, start, args["snap"].AsNumber(0.0), playhead, marked);
							}

							MoveClip(project, s, id, start, args["toTrack"].AsString(""));
						});
					return ClipResult(SequenceOf(c, args), id);
				});
			add("clip.copy", "Copies clips (with cameras, keys and effects) to the tools' clipboard.",
				Schema::Object(ClipArgs({ { "clips", Schema::ArrayOf(Schema::Integer("Clip id."), "Clip ids.") } })),
				[c](const Json& args)
				{
					const EditSequence& s = SequenceOf(c, args);
					c->Clipboard = CopyClips(s, ClipsOf(s, args));
					Json r = Json::MakeObject();
					r["copied"] = static_cast<std::uint64_t>(c->Clipboard.size());
					return r;
				});
			add("clip.paste", "Pastes the clipboard at a time (on the clips' own tracks, or all on toTrack); overwrites.",
				Schema::Object({ { "sequence", SequenceSchema() }, { "at", Schema::Number("Timeline seconds.") },
								   { "toTrack", Schema::String("Destination track.") } },
					{ "at" }),
				[c](const Json& args)
				{
					if (c->Clipboard.empty())
					{
						throw ToolError("the clipboard is empty (clip.copy first)");
					}

					std::vector<ClipId> ids;
					Edit(c,
						[&](EditProject& project)
						{
							ids = PasteClips(project, SequenceOf(c, args), c->Clipboard, Number(args, "at"), args["toTrack"].AsString(""));
						});
					Json r = Json::MakeObject();
					r["clips"] = Ids(ids);
					return r;
				});
			add("clip.duplicate", "Copies clips right after the selection's end.",
				Schema::Object(ClipArgs({ { "clips", Schema::ArrayOf(Schema::Integer("Clip id."), "Clip ids.") } })),
				[c](const Json& args)
				{
					std::vector<ClipId> ids;
					Edit(c,
						[&](EditProject& project)
						{
							EditSequence& s = SequenceOf(c, args);
							ids = DuplicateClips(project, s, ClipsOf(s, args));
						});
					Json r = Json::MakeObject();
					r["clips"] = Ids(ids);
					return r;
				});
			add("clip.delete", "Removes clips; ripple closes the gaps (on every unlocked track with allTracks).",
				Schema::Object(ClipArgs({ { "clips", Schema::ArrayOf(Schema::Integer("Clip id."), "Clip ids.") },
					{ "ripple", Schema::Boolean("Close the gap.") }, { "allTracks", Schema::Boolean("Ripple every unlocked track.") } })),
				[c](const Json& args)
				{
					std::vector<ClipId> ids;
					Edit(c,
						[&](EditProject& project)
						{
							EditSequence& s = SequenceOf(c, args);
							ids = ClipsOf(s, args);
							DeleteClips(project, s, ids, args["ripple"].AsBool(false), args["allTracks"].AsBool(false));
						});
					Json r = Json::MakeObject();
					r["deleted"] = Ids(ids);
					return r;
				});
			add("clip.slip", "Shifts a clip's source window by delta source seconds without moving it.",
				Schema::Object(ClipArgs({ { "delta", Schema::Number("Source seconds.") } })),
				[c](const Json& args)
				{
					ClipId id = NoClip;
					Edit(c,
						[&](EditProject& project)
						{
							EditSequence& s = SequenceOf(c, args);
							id = ClipOf(s, args);
							SlipClip(project, s, id, Number(args, "delta"));
						});
					return ClipResult(SequenceOf(c, args), id);
				});
			add("clip.slide", "Moves a clip by delta while its neighbours' edges follow.",
				Schema::Object(ClipArgs({ { "delta", Schema::Number("Seconds.") } })),
				[c](const Json& args)
				{
					ClipId id = NoClip;
					Edit(c,
						[&](EditProject& project)
						{
							EditSequence& s = SequenceOf(c, args);
							id = ClipOf(s, args);
							SlideClip(project, s, id, Number(args, "delta"));
						});
					return ClipResult(SequenceOf(c, args), id);
				});
			add("clip.speed",
				"Constant speed (below 0 reverses; the source range stays, so the duration changes), or a new duration for the same "
				"range.",
				Schema::Object(ClipArgs({ { "speed", Schema::Number("Source seconds per timeline second.") },
					{ "duration", Schema::Number("Instead of speed: the new timeline length.") },
					{ "ripple", Schema::Boolean("Shift later clips by the change.") } })),
				[c](const Json& args)
				{
					ClipId id = NoClip;
					Edit(c,
						[&](EditProject& project)
						{
							EditSequence& s = SequenceOf(c, args);
							id = ClipOf(s, args);
							const EditClip& clip = ClipRef(s, id);
							double speed = args["speed"].AsNumber(clip.Speed);

							if (args.Contains("duration"))
							{
								const double duration = Number(args, "duration");

								if (!(duration > 0.0))
								{
									throw EditError("duration must be positive");
								}

								speed = clip.Speed * clip.Duration / duration;
							}

							SetClipSpeed(project, s, id, speed, args["ripple"].AsBool(false));
						});
					return ClipResult(SequenceOf(c, args), id);
				});
			add("clip.freeze", "Freeze frame: holds the source at a timeline time for a duration (0: the clip's length).",
				Schema::Object(ClipArgs({ { "at", Schema::Number("Timeline seconds.") }, { "duration", Schema::Number("Seconds.") } })),
				[c](const Json& args)
				{
					ClipId id = NoClip;
					Edit(c,
						[&](EditProject& project)
						{
							EditSequence& s = SequenceOf(c, args);
							id = ClipOf(s, args);
							FreezeClip(project, s, id, Number(args, "at"), args["duration"].AsNumber(0.0));
						});
					return ClipResult(SequenceOf(c, args), id);
				});
			add("clip.set", "Changes a clip's name, enabled, LUT, label colour, and audio gain (or gainDb), fades and mute.",
				Schema::Object(ClipArgs({ { "name", Schema::String("Name.") }, { "enabled", Schema::Boolean("Shown/heard.") },
					{ "lut", Schema::String("LUT bin id or path ('' clears).") }, { "gain", Schema::Number("Linear gain.") },
					{ "gainDb", Schema::Number("Gain in dB.") }, { "fadeIn", Schema::Number("Seconds.") },
					{ "fadeOut", Schema::Number("Seconds.") }, { "muted", Schema::Boolean("Muted.") },
					{ "color", Schema::String("Label colour #rrggbb ('' : default for its kind).") } })),
				[c](const Json& args)
				{
					ClipId id = NoClip;
					Edit(c,
						[&](EditProject&)
						{
							EditSequence& s = SequenceOf(c, args);
							id = ClipOf(s, args);
							EditClip& clip = *s.FindClip(id);
							clip.Name = args["name"].AsString(clip.Name);
							clip.Enabled = args["enabled"].AsBool(clip.Enabled);
							clip.Lut = args["lut"].AsString(clip.Lut);
							clip.Gain = std::clamp(args["gain"].AsFloat(clip.Gain), 0.0f, 16.0f);

							if (args.Contains("gainDb"))
							{
								clip.Gain = std::clamp(std::pow(10.0f, args["gainDb"].AsFloat(0.0f) / 20.0f), 0.0f, 16.0f);
							}

							clip.FadeIn = std::clamp(args["fadeIn"].AsNumber(clip.FadeIn), 0.0, clip.Duration);
							clip.FadeOut = std::clamp(args["fadeOut"].AsNumber(clip.FadeOut), 0.0, clip.Duration);
							clip.Muted = args["muted"].AsBool(clip.Muted);
							clip.Color = args["color"].AsString(clip.Color);
						});
					return ClipResult(SequenceOf(c, args), id);
				});
			add("clip.group", "Links clips so they move together; returns the group.",
				Schema::Object(ClipArgs({ { "clips", Schema::ArrayOf(Schema::Integer("Clip id."), "Clip ids.") } })),
				[c](const Json& args)
				{
					std::string group;
					Edit(c,
						[&](EditProject& project)
						{
							EditSequence& s = SequenceOf(c, args);
							group = GroupClips(project, s, ClipsOf(s, args));
						});
					Json r = Json::MakeObject();
					r["group"] = group;
					return r;
				});
			add("clip.ungroup", "Unlinks clips.",
				Schema::Object(ClipArgs({ { "clips", Schema::ArrayOf(Schema::Integer("Clip id."), "Clip ids.") } })),
				[c](const Json& args)
				{
					Edit(c,
						[&](EditProject&)
						{
							EditSequence& s = SequenceOf(c, args);
							UngroupClips(s, ClipsOf(s, args));
						});
					Json r = Json::MakeObject();
					r["ok"] = true;
					return r;
				});
			add("clip.nest", "Turns clips into a nested sequence placed as one clip over their range; returns the sequence id.",
				Schema::Object(ClipArgs(
					{ { "clips", Schema::ArrayOf(Schema::Integer("Clip id."), "Clip ids.") }, { "name", Schema::String("Name.") } })),
				[c](const Json& args)
				{
					std::string nested;
					Edit(c,
						[&](EditProject& project)
						{
							EditSequence& s = SequenceOf(c, args);
							const auto ids = ClipsOf(s, args);
							nested = NestClips(project, s, ids, args["name"].AsString(""));
						});
					Json r = Json::MakeObject();
					r["sequence"] = nested;
					return r;
				});
		}

		void RegisterMarkerTools(
			const Context& c, const std::function<void(std::string, std::string, Json, std::function<Json(const Json&)>)>& add)
		{
			add("marker.add", "Adds a timeline marker.",
				Schema::Object({ { "sequence", SequenceSchema() }, { "time", Schema::Number("Timeline seconds.") },
								   { "name", Schema::String("Name.") }, { "kind", Schema::String("marker (default), cue, section...") },
								   { "color", Schema::String("Colour.") } },
					{ "time" }),
				[c](const Json& args)
				{
					Edit(c,
						[&](EditProject&)
						{
							AddMarker(SequenceOf(c, args),
								{ args["name"].AsString(""), Number(args, "time"), args["kind"].AsString("marker"),
									args["color"].AsString("") });
						});
					Json r = Json::MakeObject();
					r["ok"] = true;
					return r;
				});
			add("marker.remove", "Removes markers (of a kind) near a time.",
				Schema::Object({ { "sequence", SequenceSchema() }, { "time", Schema::Number("Timeline seconds.") },
								   { "tolerance", Schema::Number("Default 0.001.") }, { "kind", Schema::String("Only this kind.") } },
					{ "time" }),
				[c](const Json& args)
				{
					std::size_t removed = 0;
					Edit(c,
						[&](EditProject&)
						{
							removed = RemoveMarkers(
								SequenceOf(c, args), Number(args, "time"), args["tolerance"].AsNumber(1.0e-3), args["kind"].AsString(""));

							if (removed == 0)
							{
								throw EditError("no marker there");
							}
						});
					Json r = Json::MakeObject();
					r["removed"] = static_cast<std::uint64_t>(removed);
					return r;
				});
			add("marker.list", "The sequence's markers (of a kind).",
				Schema::Object({ { "sequence", SequenceSchema() }, { "kind", Schema::String("Only this kind.") } }),
				[c](const Json& args)
				{
					Json markers = Json::MakeArray();

					for (const EditMarker& m : SequenceOf(c, args).Markers)
					{
						if (args.Contains("kind") && m.Kind != args["kind"].AsString())
						{
							continue;
						}

						Json j = Json::MakeObject();
						j["time"] = m.Time;
						j["name"] = m.Name;
						j["kind"] = m.Kind;

						if (!m.Color.empty())
						{
							j["color"] = m.Color;
						}

						markers.Push(std::move(j));
					}

					return markers;
				});
			add("marker.beats", "Beat (or bar) markers from the sequence grid over a range.",
				Schema::Object({ { "sequence", SequenceSchema() }, { "from", Schema::Number("Default 0.") },
					{ "to", Schema::Number("Default the end.") }, { "bars", Schema::Boolean("Bars only.") } }),
				[c](const Json& args)
				{
					std::size_t added = 0;
					Edit(c,
						[&](EditProject&)
						{
							EditSequence& s = SequenceOf(c, args);
							added =
								AddBeatMarkers(s, args["from"].AsNumber(0.0), args["to"].AsNumber(s.Length()), args["bars"].AsBool(false));
						});
					Json r = Json::MakeObject();
					r["added"] = static_cast<std::uint64_t>(added);
					return r;
				});
			add("marker.from_analysis",
				"Turns an audio clip's analysis into timeline markers: beat, bar, section (named), low/kick, mid/snare, high/hat, vocal.",
				Schema::Object(ClipArgs({ { "kinds", Schema::ArrayOf(Schema::String("Kind."), "Default bar and section.") } })),
				[c](const Json& args)
				{
					std::vector<std::string> kinds;

					for (const Json& k : args["kinds"].GetArray())
					{
						kinds.push_back(k.AsString());
					}

					if (kinds.empty())
					{
						kinds = { "bar", "section" };
					}

					std::size_t added = 0;
					Edit(c,
						[&](EditProject& project)
						{
							EditSequence& s = SequenceOf(c, args);
							added = MarkersFromAnalysis(project, s, ClipOf(s, args), kinds);
						});
					Json r = Json::MakeObject();
					r["added"] = static_cast<std::uint64_t>(added);
					return r;
				});
		}

		// Any JSON value (no type).
		Json AnySchema(std::string_view description)
		{
			Json j = Json::MakeObject();
			j["description"] = std::string(description);
			return j;
		}

		// A clip's effect stack and transform as Effect Controls shows them.
		Json EffectControlsJson(const EditClip& clip)
		{
			Json stack = Json::MakeArray();

			for (const ClipEffect& effect : clip.Stack)
			{
				Json e = ToJson(effect);

				if (const EffectSpec* spec = FindEffect(effect.Effect))
				{
					e["name"] = spec->Name;
				}

				stack.Push(std::move(e));
			}

			Json r = Json::MakeObject();
			r["clip"] = static_cast<std::uint64_t>(clip.Id);
			r["stack"] = std::move(stack);
			r["transform"] = ToJson(clip.Transform);
			return r;
		}

		// Clips an effect goes onto: the clip given, or every clip of a track given without a time.
		std::vector<ClipId> EffectTargets(const EditSequence& s, const Json& args)
		{
			if (!args.Contains("clip") && args.Contains("track") && !args.Contains("time"))
			{
				const std::string id = args["track"].AsString();

				for (const EditTrack& track : s.Tracks)
				{
					if (track.Id == id)
					{
						std::vector<ClipId> ids;

						for (const EditClip& clip : track.Clips)
						{
							ids.push_back(clip.Id);
						}

						return ids;
					}
				}

				throw ToolError("no track " + id);
			}

			return { ClipOf(s, args) };
		}

		// Source seconds of a key: at (timeline seconds), else source, else the clip's in-point.
		double KeySource(const EditClip& clip, const Json& args)
		{
			if (args.Contains("at"))
			{
				return clip.SourceAt(Number(args, "at"));
			}

			return args.Contains("source") ? Number(args, "source") : clip.SourceAt(clip.Start);
		}

		void RegisterEffectTools(
			const Context& c, const std::function<void(std::string, std::string, Json, std::function<Json(const Json&)>)>& add)
		{
			add("effect.library",
				"Every video effect for the Effects browser: id, name, folder, category, description, thumbnail hint and params "
				"(id, name, kind, default, min, max, unit).",
				Schema::Object(),
				[](const Json&)
				{
					Json effects = Json::MakeArray();

					for (const EffectSpec& spec : EffectLibrary())
					{
						effects.Push(ToJson(spec));
					}

					Json r = Json::MakeObject();
					r["effects"] = std::move(effects);
					return r;
				});
			add("effect.beat_hits",
				"Beat hits on a clip in one undo step: one burst of a Beat Hits preset (beat_zoom_pulse, beat_shake_hit, "
				"beat_flash_hit, beat_rgb_split_hit, beat_blur_pump, beat_spin_hit) on every beat, bar or marker in a range, from "
				"the song analysis (else the sequence grid). Adds the preset to the clip's stack with its hit envelope keyed.",
				Schema::Object(ClipArgs({ { "effect", Schema::String("Beat Hits preset id.") },
					{ "on", Schema::Enum({ "beat", "bar", "marker" }, "Anchors (default beat).") },
					{ "from", Schema::Number("Timeline seconds (default the clip's start).") },
					{ "to", Schema::Number("Timeline seconds (default the clip's end).") },
					{ "every", Schema::Number("Every n-th anchor (default 1).") },
					{ "markerKind", Schema::String("Marker anchors: only this kind.") },
					{ "intensity", Schema::Number("0..2 (default 1).") }, { "attack", Schema::Number("Seconds (default the preset's).") },
					{ "decay", Schema::Number("Seconds (default the preset's).") } })),
				[c](const Json& args)
				{
					BeatHitDesc desc;
					desc.Effect = Text(args, "effect");

					if (args.Contains("on") && !ParseBeatHitAnchor(args["on"].AsString(), desc.Anchor))
					{
						throw ToolError("on is beat, bar or marker");
					}

					desc.From = args["from"].AsNumber(0.0);
					desc.To = args["to"].AsNumber(0.0);
					desc.Every = static_cast<std::uint32_t>(std::clamp<std::int64_t>(args["every"].AsInt(1), 1, 1024));
					desc.MarkerKind = args["markerKind"].AsString("");
					desc.Intensity = args["intensity"].AsFloat(1.0f);
					desc.Attack = args["attack"].AsNumber(-1.0);
					desc.Decay = args["decay"].AsNumber(-1.0);
					BeatHitResult result;
					ClipId id = NoClip;
					Edit(c,
						[&](EditProject& project)
						{
							EditSequence& s = SequenceOf(c, args);
							id = ClipOf(s, args);
							result = ApplyBeatHits(project, s, id, desc);
						});
					Json r = EffectControlsJson(ClipRef(SequenceOf(c, args), id));
					r["instance"] = result.Instance;
					r["hits"] = static_cast<std::uint64_t>(result.Hits);
					return r;
				});
			add("transition.library",
				"Every shader transition for the Effects browser: id, name, folder (Transitions), category, description, thumbnail "
				"hint, default duration, align and ease, and params (id, name, kind, default, min, max, unit).",
				Schema::Object(),
				[](const Json&)
				{
					Json transitions = Json::MakeArray();

					for (const TransitionSpec& spec : TransitionLibrary())
					{
						transitions.Push(ToJson(spec));
					}

					Json r = Json::MakeObject();
					r["transitions"] = std::move(transitions);
					return r;
				});
			add("effects.browser", "The Effects browser's folders: Transitions and Video Effects, each grouped by category.",
				Schema::Object(),
				[](const Json&)
				{
					const auto folder = [](const char* name, std::vector<Json> items)
					{
						Json categories = Json::MakeObject();

						for (Json& item : items)
						{
							const std::string category = item["category"].AsString();

							if (!categories.Contains(category))
							{
								categories[category] = Json::MakeArray();
							}

							categories[category].Push(std::move(item));
						}

						Json f = Json::MakeObject();
						f["name"] = name;
						f["categories"] = std::move(categories);
						return f;
					};
					std::vector<Json> transitions;
					std::vector<Json> effects;

					for (const TransitionSpec& spec : TransitionLibrary())
					{
						transitions.push_back(ToJson(spec));
					}

					for (const EffectSpec& spec : EffectLibrary())
					{
						effects.push_back(ToJson(spec));
					}

					Json folders = Json::MakeArray();
					folders.Push(folder("Transitions", std::move(transitions)));
					folders.Push(folder("Video Effects", std::move(effects)));
					Json r = Json::MakeObject();
					r["folders"] = std::move(folders);
					return r;
				});
			add("transition.apply",
				"Puts a shader transition (transition.library id) on a join: the clip it goes into (clip, or track and a time near "
				"its start). duration (default: the transition's), align center/start/end on the cut, ease, params {id: value}.",
				Schema::Object(ClipArgs({ { "transition", Schema::String("Transition id.") }, { "duration", Schema::Number("Seconds.") },
								   { "align", Schema::Enum({ "center", "start", "end" }, "On the cut.") },
								   { "ease", Internal::EaseSchema() }, { "params", AnySchema("{param: number or [r, g, b]}.") } }),
					{ "transition" }),
				[c](const Json& args)
				{
					ClipId id = NoClip;
					Edit(c,
						[&](EditProject&)
						{
							EditSequence& s = SequenceOf(c, args);
							id = !args.Contains("clip") && args.Contains("track") && args.Contains("time")
								? FindJoin(s, args["track"].AsString(), Number(args, "time"))
								: ClipOf(s, args);

							if (id == NoClip)
							{
								throw ToolError("no clip starts near that time on that track");
							}

							std::optional<TransitionAlign> align;

							if (args.Contains("align"))
							{
								TransitionAlign a = TransitionAlign::Center;

								if (!ParseTransitionAlign(args["align"].AsString(), a))
								{
									throw ToolError("align is center, start or end");
								}

								align = a;
							}

							ApplyTransition(s, id, Text(args, "transition"), args["duration"].AsNumber(0.0), align, args["params"],
								args.Contains("ease") ? std::optional<EaseSpec>(Internal::ReadEase(args)) : std::nullopt);
						});
					return ClipResult(SequenceOf(c, args), id);
				});
			add("effect.apply",
				"Adds a video effect (effect.library id) to a clip's stack, or to every clip of a track given without a time; on an "
				"adjustment clip it applies to the tracks below. Returns the new instance ids.",
				Schema::Object(ClipArgs({ { "effect", Schema::String("Effect id.") },
								   { "index", Schema::Integer("Stack position (default: last).") } }),
					{ "effect" }),
				[c](const Json& args)
				{
					Json instances = Json::MakeArray();
					Edit(c,
						[&](EditProject&)
						{
							EditSequence& s = SequenceOf(c, args);
							const std::string effect = Text(args, "effect");
							std::optional<std::size_t> index;

							if (args.Contains("index"))
							{
								index = static_cast<std::size_t>(std::max<std::int64_t>(args["index"].AsInt(0), 0));
							}

							for (const ClipId id : EffectTargets(s, args))
							{
								Json one = Json::MakeObject();
								one["clip"] = static_cast<std::uint64_t>(id);
								one["instance"] = AddClipEffect(*s.FindClip(id), effect, index).Id;
								instances.Push(std::move(one));
							}
						});
					Json r = Json::MakeObject();
					r["applied"] = std::move(instances);
					return r;
				});
			add("effect.remove", "Removes an effect instance from a clip's stack.",
				Schema::Object(ClipArgs({ { "instance", Schema::String("Instance id (fx1...).") } }), { "instance" }),
				[c](const Json& args)
				{
					ClipId id = NoClip;
					Edit(c,
						[&](EditProject&)
						{
							EditSequence& s = SequenceOf(c, args);
							id = ClipOf(s, args);
							RemoveClipEffect(*s.FindClip(id), Text(args, "instance"));
						});
					return EffectControlsJson(ClipRef(SequenceOf(c, args), id));
				});
			add("effect.move", "Moves an effect instance to a stack position (effects apply top to bottom).",
				Schema::Object(ClipArgs({ { "instance", Schema::String("Instance id.") }, { "index", Schema::Integer("New position.") } }),
					{ "instance", "index" }),
				[c](const Json& args)
				{
					ClipId id = NoClip;
					Edit(c,
						[&](EditProject&)
						{
							EditSequence& s = SequenceOf(c, args);
							id = ClipOf(s, args);
							MoveClipEffect(*s.FindClip(id), Text(args, "instance"),
								static_cast<std::size_t>(std::max<std::int64_t>(args["index"].AsInt(0), 0)));
						});
					return EffectControlsJson(ClipRef(SequenceOf(c, args), id));
				});
			add("effect.enable", "Turns an effect instance on or off (fx switch).",
				Schema::Object(ClipArgs({ { "instance", Schema::String("Instance id.") }, { "enabled", Schema::Boolean("On.") } }),
					{ "instance", "enabled" }),
				[c](const Json& args)
				{
					ClipId id = NoClip;
					Edit(c,
						[&](EditProject&)
						{
							EditSequence& s = SequenceOf(c, args);
							id = ClipOf(s, args);
							FindClipEffect(*s.FindClip(id), Text(args, "instance")).Enabled = args["enabled"].AsBool(true);
						});
					return EffectControlsJson(ClipRef(SequenceOf(c, args), id));
				});
			add("effect.param",
				"Keys an effect parameter at a time (at: timeline seconds, or source: clip source seconds), or sets it for the whole "
				"clip (constant). Numbers clamp to the param's range; colours are [r, g, b].",
				Schema::Object(ClipArgs({ { "instance", Schema::String("Instance id.") }, { "param", Schema::String("Param id.") },
					{ "value", AnySchema("Number, or [r, g, b] for colours.") }, { "at", Schema::Number("Timeline seconds.") },
					{ "source", Schema::Number("Clip source seconds (instead of at).") }, { "ease", Internal::EaseSchema() },
					{ "constant", Schema::Boolean("One value for the whole clip (clears its keys).") } })),
				[c](const Json& args)
				{
					ClipId id = NoClip;
					Edit(c,
						[&](EditProject&)
						{
							EditSequence& s = SequenceOf(c, args);
							id = ClipOf(s, args);
							EditClip& clip = *s.FindClip(id);
							KeyClipEffect(clip, Text(args, "instance"), Text(args, "param"), KeySource(clip, args), args["value"],
								Internal::ReadEaseOr(args, Ease::Linear), args["constant"].AsBool(false));
						});
					return EffectControlsJson(ClipRef(SequenceOf(c, args), id));
				});
			add("effect.stack", "A clip's Effect Controls: its effect stack with keyed params, and its transform channels.",
				Schema::Object(ClipArgs()),
				[c](const Json& args)
				{
					const EditSequence& s = SequenceOf(c, args);
					return EffectControlsJson(ClipRef(s, ClipOf(s, args)));
				});
			add("transform.key",
				"Keys a clip's transform channel at a time (at or source), or sets it for the whole clip (constant): position_x, "
				"position_y, scale, scale_x, scale_y, rotation, anchor_x, anchor_y, opacity, crop_left, crop_top, crop_right, "
				"crop_bottom.",
				Schema::Object(ClipArgs({ { "channel", Schema::String("Channel.") }, { "value", Schema::Number("Value.") },
					{ "at", Schema::Number("Timeline seconds.") }, { "source", Schema::Number("Clip source seconds.") },
					{ "ease", Internal::EaseSchema() }, { "constant", Schema::Boolean("One value for the whole clip.") } })),
				[c](const Json& args)
				{
					ClipId id = NoClip;
					Edit(c,
						[&](EditProject&)
						{
							EditSequence& s = SequenceOf(c, args);
							id = ClipOf(s, args);
							EditClip& clip = *s.FindClip(id);
							KeyClipTransform(clip, Text(args, "channel"), KeySource(clip, args), static_cast<float>(Number(args, "value")),
								Internal::ReadEaseOr(args, Ease::Linear), args["constant"].AsBool(false));
						});
					return EffectControlsJson(ClipRef(SequenceOf(c, args), id));
				});
			add("transform.clear", "Clears a clip's transform channel (or every channel without one) back to its default.",
				Schema::Object(ClipArgs({ { "channel", Schema::String("Channel (default: all).") } })),
				[c](const Json& args)
				{
					ClipId id = NoClip;
					Edit(c,
						[&](EditProject&)
						{
							EditSequence& s = SequenceOf(c, args);
							id = ClipOf(s, args);
							EditClip& clip = *s.FindClip(id);

							if (args.Contains("channel"))
							{
								clip.Transform.Channels.erase(args["channel"].AsString());
							}
							else
							{
								clip.Transform.Channels.clear();
							}
						});
					return EffectControlsJson(ClipRef(SequenceOf(c, args), id));
				});
		}

		Json TextLayerSchema()
		{
			return AnySchema("Text fields (any subset): text (UTF-8; a newline breaks lines), font (bin item id or font file), size "
							 "(em, fraction of frame height), color [r,g,b], tracking, lineSpacing (em), align (left, center, "
							 "right), stroke (em, up to 0.1), strokeColor, shadow {opacity, distance, angle, softness, color}, "
							 "extrude (em depth; > 0 makes 3D text).");
		}

		EditClip& TextClipOf(const Context& c, const Json& args, ClipId& id)
		{
			EditSequence& s = SequenceOf(c, args);
			id = ClipOf(s, args);
			EditClip& clip = *s.FindClip(id);

			if (!clip.Text)
			{
				throw EditError("not a text clip");
			}

			return clip;
		}

		void RegisterTextTools(
			const Context& c, const std::function<void(std::string, std::string, Json, std::function<Json(const Json&)>)>& add)
		{
			add("text.add",
				"A text clip on a video track: a title over the picture, or 3D text in the world with extrude > 0. Placed and "
				"faded with transform.key like any clip; overwrites what was there.",
				Schema::Object({ { "sequence", SequenceSchema() }, { "track", Schema::String("Video track (default V2).") },
								   { "at", Schema::Number("Timeline seconds.") }, { "duration", Schema::Number("Seconds.") },
								   { "text", TextLayerSchema() } },
					{ "at", "duration", "text" }),
				[c](const Json& args)
				{
					ClipId id = NoClip;
					Edit(c,
						[&](EditProject& project)
						{
							id = AddTextClip(project, SequenceOf(c, args), args["track"].AsString("V2"), Number(args, "at"),
								Number(args, "duration"), TextLayerFromJson(args["text"]));
						});
					return ClipResult(SequenceOf(c, args), id);
				});
			add("text.set", "Changes a text clip's fields (the ones given).", Schema::Object(ClipArgs({ { "text", TextLayerSchema() } })),
				[c](const Json& args)
				{
					ClipId id = NoClip;
					Edit(c,
						[&](EditProject&)
						{
							EditClip& clip = TextClipOf(c, args, id);
							clip.Text = TextLayerFromJson(args["text"], *clip.Text);
						});
					return ClipResult(SequenceOf(c, args), id);
				});
			add("text.key_world",
				"Keys 3D text's world placement at a time (at or source): position [x,y,z], rotation [pitch,yaw,roll] degrees, "
				"or scale (world units per em). remove: true deletes the key there instead.",
				Schema::Object(ClipArgs({ { "channel", Schema::String("position, rotation or scale.") },
					{ "value", AnySchema("[x,y,z] for position and rotation, a number for scale.") },
					{ "at", Schema::Number("Timeline seconds.") }, { "source", Schema::Number("Clip source seconds.") },
					{ "ease", Internal::EaseSchema() }, { "remove", Schema::Boolean("Delete the key at that time.") } })),
				[c](const Json& args)
				{
					ClipId id = NoClip;
					Edit(c,
						[&](EditProject&)
						{
							EditClip& clip = TextClipOf(c, args, id);
							TextLayer& text = *clip.Text;
							const std::string channel = Text(args, "channel");
							const double source = KeySource(clip, args);
							const bool remove = args["remove"].AsBool(false);
							const EaseSpec ease = Internal::ReadEaseOr(args, Ease::Linear);

							if (channel == "scale")
							{
								if (remove)
								{
									text.WorldScale.Remove(source);
								}
								else
								{
									text.WorldScale.Set(source, static_cast<float>(Number(args, "value")), ease);
								}

								return;
							}

							Track<Vec3>* track = channel == "position" ? &text.WorldPosition
								: channel == "rotation"				   ? &text.WorldRotation
																	   : nullptr;

							if (!track)
							{
								throw EditError("channel is position, rotation or scale");
							}

							if (remove)
							{
								track->Remove(source);
								return;
							}

							const auto value = Internal::ReadVec3(args, "value");

							if (!value)
							{
								throw EditError("give value as [x, y, z]");
							}

							track->Set(source, *value, ease);
						});
					return ClipResult(SequenceOf(c, args), id);
				});
		}

		Json ObjectSchema()
		{
			return AnySchema("Object fields (any subset): name, model (bin id), visible, position/rotation/scale (key "
							 "tracks), material {tint, roughness, metallic, emissive, opacity} (null removes it), animation "
							 "{clip, start (source s), speed, offset, loop} (null removes it).");
		}

		Json ObjectsJson(const EditClip& clip)
		{
			Json objects = Json::MakeArray();

			for (const SceneObject& object : clip.Objects)
			{
				objects.Push(ToJson(object));
			}

			Json r = Json::MakeObject();
			r["clip"] = static_cast<std::uint64_t>(clip.Id);
			r["objects"] = std::move(objects);
			return r;
		}

		SceneObject& ObjectOf(EditClip& clip, const Json& args)
		{
			SceneObject* object = FindObject(clip, Text(args, "object"));

			if (!object)
			{
				throw EditError("no object " + args["object"].AsString() + " in that clip");
			}

			return *object;
		}

		void RegisterObjectTools(
			const Context& c, const std::function<void(std::string, std::string, Json, std::function<Json(const Json&)>)>& add)
		{
			const auto change = [c](const Json& args, const std::function<void(EditProject&, EditClip&)>& apply)
			{
				ClipId id = NoClip;
				Edit(c,
					[&](EditProject& project)
					{
						EditSequence& s = SequenceOf(c, args);
						id = ClipOf(s, args);
						apply(project, *s.FindClip(id));
					});
				const EditSequence& s = SequenceOf(c, args);
				return ObjectsJson(*s.FindClip(id));
			};

			add("object.list", "A clip's scene objects (imported models) with their components and keys.", Schema::Object(ClipArgs()),
				[c](const Json& args)
				{
					const EditSequence& s = SequenceOf(c, args);
					return ObjectsJson(*s.FindClip(ClipOf(s, args)));
				});
			add("object.add",
				"Places a model (a bin item of kind model: import .gltf/.glb with bin.import) in a recording clip's scene. Optional "
				"starting fields; returns the clip's objects and the new id.",
				Schema::Object(ClipArgs({ { "model", Schema::String("Bin item id.") }, { "object", ObjectSchema() } })),
				[change](const Json& args)
				{
					std::string id;
					Json r = change(args,
						[&](EditProject& project, EditClip& clip)
						{
							SceneObject object = SceneObjectFromJson(args["object"]);
							object.Model = Text(args, "model");
							id = AddObject(project, clip, std::move(object));
						});
					r["id"] = id;
					return r;
				});
			add("object.set", "Changes an object's fields and components (the ones given).",
				Schema::Object(ClipArgs({ { "object", Schema::String("Object id.") }, { "fields", ObjectSchema() } })),
				[change](const Json& args)
				{
					return change(args,
						[&](EditProject& project, EditClip& clip)
						{
							SceneObject& object = ObjectOf(clip, args);
							SceneObject updated = SceneObjectFromJson(args["fields"], object);
							updated.Id = object.Id;
							const BinItem* item = project.FindBin(updated.Model);

							if (!item || item->Kind != BinKind::Model)
							{
								throw EditError("no model in the bin: " + updated.Model);
							}

							object = std::move(updated);
						});
				});
			add("object.key",
				"Keys an object channel at a time (at or source): position, rotation (degrees), scale ([x,y,z] or a number), tint, "
				"emissive ([r,g,b]), roughness, metallic, opacity (0..1; material channels add the material). remove: true "
				"deletes the key there.",
				Schema::Object(ClipArgs({ { "object", Schema::String("Object id.") }, { "channel", Schema::String("Channel.") },
					{ "value", AnySchema("A number or [x,y,z].") }, { "at", Schema::Number("Timeline seconds.") },
					{ "source", Schema::Number("Clip source seconds.") }, { "ease", Internal::EaseSchema() },
					{ "remove", Schema::Boolean("Delete the key at that time.") } })),
				[change](const Json& args)
				{
					return change(args,
						[&](EditProject&, EditClip& clip)
						{
							KeyObject(ObjectOf(clip, args), Text(args, "channel"), KeySource(clip, args), args["value"],
								Internal::ReadEaseOr(args, Ease::Linear), args["remove"].AsBool(false));
						});
				});
			add("object.remove", "Removes an object from its clip.",
				Schema::Object(ClipArgs({ { "object", Schema::String("Object id.") } })),
				[change](const Json& args)
				{
					return change(args,
						[&](EditProject&, EditClip& clip)
						{
							const SceneObject& object = ObjectOf(clip, args);
							std::erase_if(clip.Objects,
								[&](const SceneObject& o)
								{
									return &o == &object;
								});
						});
				});
		}

		void RegisterCameraLayerTools(
			const Context& c, const std::function<void(std::string, std::string, Json, std::function<Json(const Json&)>)>& add)
		{
			// Runs one undoable change on a camera layer; returns the layer.
			const auto change = [c](const Json& args, const std::function<void(EditClip&)>& apply)
			{
				ClipId id = NoClip;
				Edit(c,
					[&](EditProject&)
					{
						EditSequence& s = SequenceOf(c, args);
						id = ClipOf(s, args);
						EditClip& clip = *s.FindClip(id);

						if (!clip.Camera)
						{
							throw EditError("not a camera layer");
						}

						apply(clip);
					});
				return ClipResult(SequenceOf(c, args), id);
			};

			add("camera_layer.add",
				"A camera-path layer: a clip on a camera track that drives the camera of the recording clips below it while it "
				"covers them (the top-most layer wins). Empty until keyed (camera_layer.key).",
				Schema::Object({ { "sequence", SequenceSchema() },
								   { "track", Schema::String("Camera track (default: the top one, made when there is none).") },
								   { "at", Schema::Number("Timeline seconds.") }, { "duration", Schema::Number("Seconds.") } },
					{ "at", "duration" }),
				[c](const Json& args)
				{
					ClipId id = NoClip;
					Edit(c,
						[&](EditProject& project)
						{
							id = AddCameraLayerClip(
								project, SequenceOf(c, args), args["track"].AsString(""), Number(args, "at"), Number(args, "duration"));
						});
					return ClipResult(SequenceOf(c, args), id);
				});
			add("camera_layer.key",
				"Keys a camera layer at a timeline time: position, rotation (quaternion) or euler, fov, roll.",
				Schema::Object(ClipArgs({ { "at", Schema::Number("Timeline seconds.") }, { "position", Schema::Vector(3, "Eye position.") },
					{ "rotation", Schema::Vector(4, "Quaternion [x, y, z, w] (looks down -Z).") },
					{ "euler", Schema::Vector(3, "Yaw, pitch, roll degrees.") }, { "fov", Schema::Number("Vertical degrees.") },
					{ "roll", Schema::Number("Degrees.") }, { "ease", Internal::EaseSchema() } })),
				[change](const Json& args)
				{
					return change(args,
						[&](EditClip& clip)
						{
							CameraPathKey key;
							key.Position = Internal::ReadVec3(args, "position");
							key.Rotation = Internal::ReadRotation(args);

							if (args.Contains("fov"))
							{
								key.Fov = static_cast<float>(Number(args, "fov"));
							}

							if (args.Contains("roll"))
							{
								key.Roll = static_cast<float>(Number(args, "roll"));
							}

							KeyCameraLayer(clip, Number(args, "at"), key, Internal::ReadEaseOr(args, Ease::Smooth));
						});
				});
			add("camera_layer.key_remove", "Removes a camera layer's key (every channel) at a timeline time.",
				Schema::Object(ClipArgs({ { "at", Schema::Number("Timeline seconds.") } })),
				[change](const Json& args)
				{
					return change(args,
						[&](EditClip& clip)
						{
							if (!RemoveCameraLayerKey(clip, Number(args, "at")))
							{
								throw EditError("no key there");
							}
						});
				});
			add("camera_layer.key_move", "Moves a camera layer's key (every channel) from one timeline time to another.",
				Schema::Object(ClipArgs({ { "from", Schema::Number("Timeline seconds.") }, { "to", Schema::Number("Timeline seconds.") } })),
				[change](const Json& args)
				{
					return change(args,
						[&](EditClip& clip)
						{
							if (!MoveCameraLayerKey(clip, Number(args, "from"), Number(args, "to")))
							{
								throw EditError("no key there");
							}
						});
				});
			add("camera_layer.at",
				"The camera layer driving the camera of the clip showing at a time (none: the clip's own camera).",
				Schema::Object({ { "sequence", SequenceSchema() }, { "time", Schema::Number("Timeline seconds.") } }, { "time" }),
				[c](const Json& args)
				{
					const EditSequence& s = SequenceOf(c, args);
					const double time = Number(args, "time");
					const EditHit hit = ResolveVideo(ProjectOf(c), s, time);
					const EditClip* layer = hit.Sequence ? ResolveCameraLayer(*hit.Sequence, hit.Time, hit.Track) : nullptr;
					Json r = Json::MakeObject();
					r["clip"] = static_cast<std::uint64_t>(hit.Clip ? hit.Clip->Id : NoClip);
					r["layer"] = static_cast<std::uint64_t>(layer ? layer->Id : NoClip);

					if (layer)
					{
						r["source"] = layer->SourceAt(hit.Time);
					}

					return r;
				});
		}

		MarkerFilter ReadMarkerFilter(const EditSequence& s, const Json& args)
		{
			MarkerFilter filter;

			for (const Json& kind : args["kinds"].GetArray())
			{
				filter.Kinds.push_back(kind.AsString());
			}

			for (const Json& tag : args["tags"].GetArray())
			{
				filter.Tags.push_back(tag.AsString());
			}

			if (args.Contains("subject"))
			{
				filter.Subject = static_cast<NodeId>(args["subject"].AsInt(0));
			}

			filter.MinValue = args["minValue"].AsFloat(filter.MinValue);
			filter.From = args["from"].AsNumber(filter.From);
			filter.To = args["to"].AsNumber(filter.To);

			if (args.Contains("clip"))
			{
				filter.Clip = ClipOf(s, args);
			}

			return filter;
		}

		Json MarkerFilterArgs(Json::Object extra = {})
		{
			Json::Object args{ { "sequence", SequenceSchema() }, { "clip", ClipSchema() },
				{ "kinds", AnySchema("Kinds, e.g. [\"kill\", \"hit\"] (default any).") },
				{ "tags", AnySchema("Tags every marker must have.") }, { "subject", Schema::Integer("Node id: subject or other.") },
				{ "minValue", Schema::Number("Smallest value.") }, { "from", Schema::Number("Sequence seconds.") },
				{ "to", Schema::Number("Sequence seconds.") } };

			for (auto& [key, value] : extra)
			{
				args[key] = std::move(value);
			}

			return Schema::Object(std::move(args));
		}

		Json ClipMarkerJson(const ClipMarker& m)
		{
			Json j = Json::MakeObject();
			j["time"] = m.Time;
			j["clip"] = static_cast<std::uint64_t>(m.Clip);
			j["track"] = m.Track;
			j["source"] = m.Source;
			j["recording"] = m.Marker.Time;
			j["kind"] = m.Marker.Kind;
			j["subject"] = static_cast<std::uint64_t>(m.Marker.Subject);
			Json others = Json::MakeArray();

			for (const NodeId other : m.Marker.Others)
			{
				others.Push(static_cast<std::uint64_t>(other));
			}

			j["others"] = std::move(others);
			j["value"] = m.Marker.Value;
			Json tags = Json::MakeArray();

			for (const std::string& tag : m.Marker.Tags)
			{
				tags.Push(tag);
			}

			j["tags"] = std::move(tags);
			Json data = Json::MakeObject();

			for (const auto& [key, value] : m.Marker.Data)
			{
				data[key] = value;
			}

			j["data"] = std::move(data);
			return j;
		}

		void RegisterRecordedMarkerTools(
			const Context& c, const std::function<void(std::string, std::string, Json, std::function<Json(const Json&)>)>& add)
		{
			add("marker.recorded",
				"Recorded markers (hits, kills... as the game named them) on the sequence's recording clips, in sequence seconds "
				"through each clip's trim, speed and time remap; filter by kinds, tags, subject, value, range or clip.",
				MarkerFilterArgs(),
				[c](const Json& args)
				{
					const EditSequence& s = SequenceOf(c, args);
					Json markers = Json::MakeArray();

					for (const ClipMarker& m : SequenceMarkers(ProjectOf(c), s, ReadMarkerFilter(s, args)))
					{
						markers.Push(ClipMarkerJson(m));
					}

					Json r = Json::MakeObject();
					r["markers"] = std::move(markers);
					return r;
				});
			add("marker.suggest",
				"Proposes anchors at recorded markers, strongest first (kind weight times value), kept minGap apart. apply: "
				"'cut' razors the clips there, 'marker' adds sequence markers (kind anchor); omitted: only lists them.",
				MarkerFilterArgs({ { "weights", AnySchema("Kind weights, e.g. {\"kill\": 3, \"hit\": 1} (default every kind 1).") },
					{ "minGap", Schema::Number("Seconds (default 0.5).") }, { "max", Schema::Integer("Most suggestions.") },
					{ "apply", Schema::Enum({ "cut", "marker" }, "What to do with them.") } }),
				[c](const Json& args)
				{
					SuggestDesc desc;

					if (args["weights"].IsObject())
					{
						for (const auto& [kind, weight] : args["weights"].GetObject())
						{
							desc.KindWeights[kind] = weight.AsFloat(1.0f);
						}
					}

					desc.MinGap = args["minGap"].AsNumber(0.5);
					desc.Max = static_cast<std::size_t>(std::max<std::int64_t>(args["max"].AsInt(0), 0));
					const std::string apply = args["apply"].AsString("");
					std::vector<AnchorSuggestion> suggestions;
					const auto suggest = [&](const EditProject& project, const EditSequence& s)
					{
						suggestions = SuggestAnchors(SequenceMarkers(project, s, ReadMarkerFilter(s, args)), desc);
					};

					if (apply.empty())
					{
						suggest(ProjectOf(c), SequenceOf(c, args));
					}
					else
					{
						Edit(c,
							[&](EditProject& project)
							{
								EditSequence& s = SequenceOf(c, args);
								suggest(project, s);

								for (const AnchorSuggestion& a : suggestions)
								{
									if (apply == "cut")
									{
										const EditClip* clip = s.FindClip(a.Marker.Clip);

										if (clip && a.Time > clip->Start + 1.0e-3 && a.Time < clip->End() - 1.0e-3)
										{
											SplitClip(project, s, a.Marker.Clip, a.Time);
										}
									}
									else
									{
										s.Markers.push_back({ a.Marker.Marker.Kind, a.Time, "anchor", "" });
									}
								}

								std::stable_sort(s.Markers.begin(), s.Markers.end(),
									[](const EditMarker& x, const EditMarker& y)
									{
										return x.Time < y.Time;
									});
							});
					}

					Json list = Json::MakeArray();

					for (const AnchorSuggestion& a : suggestions)
					{
						Json j = ClipMarkerJson(a.Marker);
						j["weight"] = a.Weight;
						list.Push(std::move(j));
					}

					Json r = Json::MakeObject();
					r["suggestions"] = std::move(list);
					return r;
				});
			add("marker.retime",
				"Retimes a recording clip so its recorded markers (filtered) land on the nearest beat, bar or sequence marker "
				"within maxShift: a smooth speed ramp, content kept (one undo step).",
				MarkerFilterArgs({ { "on", Schema::Enum({ "beat", "bar", "section" }, "Where they land (default beat).") },
					{ "maxShift", Schema::Number("Seconds a marker may move (default 0.5).") },
					{ "minScale", Schema::Number("Slowest speed (default 0.05).") },
					{ "maxScale", Schema::Number("Fastest speed (default 8).") } }),
				[c](const Json& args)
				{
					RhythmSnap on = RhythmSnap::Beat;

					if (args.Contains("on") && !ParseRhythmSnap(args["on"].AsString(), on))
					{
						throw ToolError("on is beat, bar or section");
					}

					AnchorRetimeResult result;
					std::size_t anchors = 0;
					Edit(c,
						[&](EditProject& project)
						{
							EditSequence& s = SequenceOf(c, args);
							const ClipId id = ClipOf(s, args);
							EditClip& clip = *s.FindClip(id);
							MarkerFilter filter = ReadMarkerFilter(s, args);
							filter.Clip = id;
							AnchorRetimeDesc desc;
							desc.From = clip.SourceLow();
							desc.To = clip.SourceHigh();
							desc.MinScale = args["minScale"].AsFloat(desc.MinScale);
							desc.MaxScale = args["maxScale"].AsFloat(desc.MaxScale);

							for (const ClipMarker& m : SequenceMarkers(project, s, filter))
							{
								if (const auto beat = SnapToRhythm(project, s, m.Time, on, args["maxShift"].AsNumber(0.5)))
								{
									desc.ContentAnchors.emplace_back(m.Source, clip.SourceAt(*beat));
								}
							}

							anchors = desc.ContentAnchors.size();
							const BinItem* item = project.FindBin(clip.Source);
							result = RetimeToAnchors(clip.Project, desc, item ? item->Duration : 0.0);
						});
					Json r = Json::MakeObject();
					r["anchors"] = static_cast<std::uint64_t>(anchors);
					r["dropped"] = static_cast<std::uint64_t>(result.Sync.Dropped);
					r["maxError"] = result.Sync.MaxError;
					return r;
				});
		}

		void RegisterLookTools(
			const Context& c, const std::function<void(std::string, std::string, Json, std::function<Json(const Json&)>)>& add)
		{
			add("transition.set",
				"The transition into a clip at its start: crossfade or fade (dip to color) over duration after the cut, or whip_pan, "
				"zoom_blur, flash centred on it; cut clears.",
				Schema::Object(ClipArgs({ { "kind",
											  Schema::Enum({ "cut", "crossfade", "fade", "whip_pan", "zoom_blur", "flash" }, "Kind.") },
					{ "duration", Schema::Number("Seconds (default 0.5).") }, { "color", Schema::Vector(3, "Linear RGB (fade, flash).") },
					{ "strength", Schema::Number("Effect strength (0: default).") }, { "angle", Schema::Number("Whip pan degrees.") } })),
				[c](const Json& args)
				{
					ClipId id = NoClip;
					Edit(c,
						[&](EditProject&)
						{
							EditSequence& s = SequenceOf(c, args);
							id = ClipOf(s, args);
							SetClipTransition(s, id, ReadTransition(args));
						});
					return ClipResult(SequenceOf(c, args), id);
				});
			add("remap.set",
				"Time remap inside a recording clip: speed keys (clip timeline seconds, eased) baked into its remap; [] clears it.",
				Schema::Object(ClipArgs({ { "keys",
					Schema::ArrayOf(Schema::Object({ { "time", Schema::Number("Timeline seconds.") }, { "speed", Schema::Number("Speed.") },
										{ "ease", Internal::EaseSchema() } }),
						"Speed keys.") } })),
				[c](const Json& args)
				{
					ClipId id = NoClip;
					Edit(c,
						[&](EditProject& project)
						{
							EditSequence& s = SequenceOf(c, args);
							id = ClipOf(s, args);
							const EditClip& clip = ClipRef(s, id);
							Track<float> scale;

							for (const Json& key : args["keys"].GetArray())
							{
								scale.Set(clip.SourceAt(Number(key, "time")), static_cast<float>(std::max(Number(key, "speed"), 0.01)),
									Internal::ReadEase(key));
							}

							SetClipTimeScale(project, s, id, scale);
						});
					return ClipResult(SequenceOf(c, args), id);
				});
			add("remap.ramps_on_hits",
				"Speed ramps on a recording clip at hits: an audio clip's analysis times of a kind (audioClip + kind, default low) or "
				"given times; the speed eases to slow at each and back to 1 over length either side.",
				Schema::Object(ClipArgs(
					{ { "audioClip", Schema::Integer("Analysed audio clip.") }, { "kind", Schema::String("low, mid, beat, bar...") },
						{ "times", Schema::ArrayOf(Schema::Number("Timeline seconds."), "Hit times.") },
						{ "slow", Schema::Number("Default 0.35.") }, { "length", Schema::Number("Seconds either side (default 0.25).") },
						{ "ease", Internal::EaseSchema() } })),
				[c](const Json& args)
				{
					std::size_t ramps = 0;
					Edit(c,
						[&](EditProject& project)
						{
							EditSequence& s = SequenceOf(c, args);
							const auto times = HitTimes(c, s, args);
							ramps =
								RampsOnHits(project, s, ClipOf(s, args), times, args["slow"].AsFloat(0.35f), args["length"].AsNumber(0.25),
									args.Contains("ease") ? Internal::ReadEase(args) : EaseSpec(Ease::SineInOut));
						});
					Json r = Json::MakeObject();
					r["ramps"] = static_cast<std::uint64_t>(ramps);
					return r;
				});
			add("camera.key",
				"Keys a clip's camera (created when new) at a timeline time: position, lookAt, fov, roll. Keys sit in the clip's source "
				"time, so they stay on the content.",
				Schema::Object(ClipArgs({ { "camera", Schema::String("Camera name (default 'main').") },
					{ "at", Schema::Number("Timeline seconds.") }, { "position", Schema::Vector(3, "World position.") },
					{ "lookAt", Schema::Vector(3, "World point to aim at.") }, { "fov", Schema::Number("Vertical degrees.") },
					{ "roll", Schema::Number("Degrees.") }, { "ease", Internal::EaseSchema() },
					{ "cut", Schema::Boolean("Also cut to this camera there (default true for a new camera).") } })),
				[c](const Json& args)
				{
					ClipId id = NoClip;
					Edit(c,
						[&](EditProject&)
						{
							EditSequence& s = SequenceOf(c, args);
							id = ClipOf(s, args);
							EditTrack* track = nullptr;
							EditClip& clip = *s.FindClip(id, &track);

							if (track->Kind != TrackKind::Video || clip.Source.starts_with("seq:"))
							{
								throw EditError("cameras are on recording clips");
							}

							const std::string name = args["camera"].AsString("main");
							const double at = args.Contains("at") ? Number(args, "at") : Number(args, "time");
							const double source = clip.SourceAt(at);
							const EaseSpec ease = Internal::ReadEaseOr(args, Ease::Smooth);
							const bool fresh = !clip.Project.Cameras.contains(name);
							CameraRig& rig = clip.Project.Cameras[name];
							rig.Name = name;

							if (const auto p = Internal::ReadVec3(args, "position"))
							{
								rig.Position.Set(source, *p, ease);
							}

							if (const auto p = Internal::ReadVec3(args, "lookAt"))
							{
								rig.Aim = CameraAim::Point;
								rig.LookAt.Set(source, *p, ease);
							}

							if (args.Contains("fov"))
							{
								rig.Fov.Set(source, std::clamp(args["fov"].AsFloat(60.0f), 1.0f, 170.0f), ease);
							}

							if (args.Contains("roll"))
							{
								rig.Roll.Set(source, args["roll"].AsFloat(0.0f), ease);
							}

							if (args["cut"].AsBool(fresh))
							{
								clip.Project.SetCut(source, name);
							}
						});
					return ClipResult(SequenceOf(c, args), id);
				});
			add("camera.cut", "Cuts a clip to one of its cameras (or back to the recorded view with camera '') at a timeline time.",
				Schema::Object(ClipArgs(
					{ { "camera", Schema::String("Camera name ('' = recorded view).") }, { "at", Schema::Number("Timeline seconds.") } })),
				[c](const Json& args)
				{
					ClipId id = NoClip;
					Edit(c,
						[&](EditProject&)
						{
							EditSequence& s = SequenceOf(c, args);
							id = ClipOf(s, args);
							EditClip& clip = *s.FindClip(id);
							const std::string name = args["camera"].AsString("");

							if (!name.empty() && !clip.Project.Cameras.contains(name))
							{
								throw EditError("no camera " + name + " on that clip");
							}

							clip.Project.SetCut(clip.SourceAt(args.Contains("at") ? Number(args, "at") : Number(args, "time")), name);
						});
					return ClipResult(SequenceOf(c, args), id);
				});
			add("camera.list", "A clip's cameras with their key counts and cuts (cut times in timeline seconds).",
				Schema::Object(ClipArgs()),
				[c](const Json& args)
				{
					const EditSequence& s = SequenceOf(c, args);
					const EditClip& clip = ClipRef(s, ClipOf(s, args));
					Json cameras = Json::MakeArray();

					for (const auto& [name, rig] : clip.Project.Cameras)
					{
						Json j = Json::MakeObject();
						j["name"] = name;
						j["positionKeys"] = Internal::KeyCount(rig.Position);
						j["lookAtKeys"] = Internal::KeyCount(rig.LookAt);
						j["fovKeys"] = Internal::KeyCount(rig.Fov);
						cameras.Push(std::move(j));
					}

					Json cuts = Json::MakeArray();

					for (const CameraCut& cut : clip.Project.Cuts)
					{
						if (cut.Time < clip.SourceLow() - 1.0e-6 || cut.Time > clip.SourceHigh() + 1.0e-6 || clip.Freeze)
						{
							continue;
						}

						Json j = Json::MakeObject();
						j["time"] = clip.Start + (cut.Time - clip.SourceIn) / clip.Speed;
						j["camera"] = cut.Camera;
						cuts.Push(std::move(j));
					}

					Json r = Json::MakeObject();
					r["cameras"] = std::move(cameras);
					r["cuts"] = std::move(cuts);
					return r;
				});
			add("camera.lint",
				"Checks every shot's camera (sampled each frame) against the one-move rules: speed_floor (below 30% of the shot's "
				"peak away from the ends), multi_move (acceleration changing sign more than once), tracking (the look following the "
				"subject), subject_invalid (missing, out of play or teleporting), empty_world, cut_mismatch (speed or direction "
				"jumping at a cut no transition covers). Times are timeline seconds.",
				Schema::Object({ { "sequence", SequenceSchema() }, { "fps", Schema::Number("Sampling rate (default the sequence's).") } }),
				[c](const Json& args)
				{
					CameraLintDesc desc = LintDesc(c);
					desc.Fps = args["fps"].AsNumber(desc.Fps);
					return LintJson(LintCameras(ProjectOf(c), SequenceOf(c, args), desc));
				});
			add("camera.single_move",
				"One continuous move for a whole clip: a centripetal spline through 3-6 points with one velocity profile from its "
				"first frame to its last (slowest at the cuts, minSpeed of the peak). lookAt: one point, or one per point (a look "
				"path on the same profile). The clip shows this camera throughout.",
				Schema::Object(ClipArgs({ { "camera", Schema::String("Camera name (default 'move').") },
					{ "points", Schema::ArrayOf(Schema::Vector(3, "World point."), "3 to 6 path points.") },
					{ "lookAt", Schema::ArrayOf(Schema::Vector(3, "World point."), "None, one, or one per point.") },
					{ "minSpeed", Schema::Number("Slowest speed as a fraction of the peak (default 0.45).") } })),
				[c](const Json& args)
				{
					ClipId id = NoClip;
					Edit(c,
						[&](EditProject& project)
						{
							EditSequence& s = SequenceOf(c, args);
							id = ClipOf(s, args);
							SingleMove(project, s, id, args["camera"].AsString("move"), ReadPoints(args, "points"),
								ReadPoints(args, "lookAt"), args["minSpeed"].AsFloat(0.45f));
						});
					return ClipResult(SequenceOf(c, args), id);
				});
			add("camera.match_cut",
				"Makes a clip's single-move camera leave with the speed and direction the camera before the cut ends with.",
				Schema::Object(ClipArgs()),
				[c](const Json& args)
				{
					ClipId id = NoClip;
					const CameraLintDesc desc = LintDesc(c);
					Edit(c,
						[&](EditProject& project)
						{
							EditSequence& s = SequenceOf(c, args);
							id = ClipOf(s, args);
							MatchCut(project, s, id, desc);
						});
					return ClipResult(SequenceOf(c, args), id);
				});
			add("camera.bullet_time",
				"Bullet time on a recording clip: the world eases to a stop at a timeline time, holds while the camera orbits the "
				"subject (an orbit shot), then eases back to real time. The hold moves the rest of the clip later. Without a target "
				"or point the orbit circles the point radius in front of the clip's camera.",
				Schema::Object(ClipArgs({ { "at", Schema::Number("Timeline seconds where the world stops.") },
					{ "hold", Schema::Number("Seconds frozen (default 2).") },
					{ "ramp", Schema::Number("Seconds easing out and back in (default 0.2; 0: hard stop).") },
					{ "name", Schema::String("Shot name.") }, { "target", Internal::NodeSchema("Subject node.") },
					{ "point", Schema::Vector(3, "World subject point.") },
					{ "targetOffset", Schema::Vector(3, "Look-at offset from the target (default [0, 1, 0]).") },
					{ "radius", Schema::Number("Orbit radius (default 4).") }, { "height", Schema::Number("Height (default 1).") },
					{ "startAngle", Schema::Number("Degrees around +Y (default: the camera's side).") },
					{ "degrees", Schema::Number("Orbit sweep (default 180; negative: clockwise).") },
					{ "fov", Schema::Number("Degrees (default: recorded).") } })),
				[c](const Json& args)
				{
					ClipId id = NoClip;
					std::string shot;
					Edit(c,
						[&](EditProject& project)
						{
							EditSequence& s = SequenceOf(c, args);
							id = ClipOf(s, args);
							BulletTimeDesc d;
							d.At = Number(args, "at");
							d.Hold = args["hold"].AsNumber(d.Hold);
							d.Ramp = args["ramp"].AsNumber(d.Ramp);
							d.Name = args["name"].AsString();
							d.Target = Internal::OptionalNode(args, "target");
							d.Point = Internal::ReadVec3(args, "point");
							d.TargetOffset = Internal::ReadVec3(args, "targetOffset").value_or(d.TargetOffset);
							d.Radius = args["radius"].AsFloat(d.Radius);
							d.Height = args["height"].AsFloat(d.Height);
							d.Degrees = args["degrees"].AsFloat(d.Degrees);
							d.Fov = args["fov"].AsFloat(0.0f);

							if (args.Contains("startAngle"))
							{
								d.StartAngle = args["startAngle"].AsFloat(0.0f);
							}

							if (c->Desc.CameraAt)
							{
								shot = BulletTime(project, s, id, d, c->Desc.CameraAt);
							}
							else
							{
								ReplayPlayer* player = c->Desc.Player ? c->Desc.Player->GetPlayer(id) : nullptr;
								shot = BulletTime(project, s, id, d, player);
							}
						});
					Json r = ClipResult(SequenceOf(c, args), id);
					r["shot"] = shot;
					return r;
				});
			add("camera.remove", "Removes a camera from a clip (and its cuts).",
				Schema::Object(ClipArgs({ { "camera", Schema::String("Camera name.") } })),
				[c](const Json& args)
				{
					ClipId id = NoClip;
					Edit(c,
						[&](EditProject&)
						{
							EditSequence& s = SequenceOf(c, args);
							id = ClipOf(s, args);
							EditClip& clip = *s.FindClip(id);
							const std::string name = Text(args, "camera");

							if (clip.Project.Cameras.erase(name) == 0)
							{
								throw EditError("no camera " + name);
							}

							std::erase_if(clip.Project.Cuts,
								[&](const CameraCut& cut)
								{
									return cut.Camera == name;
								});
						});
					return ClipResult(SequenceOf(c, args), id);
				});

			const auto keyEffect = [c](const Json& args, bool gradeOnly)
			{
				ClipId id = NoClip;
				Edit(c,
					[&](EditProject&)
					{
						EditSequence& s = SequenceOf(c, args);
						id = ClipOf(s, args);
						EditClip& clip = *s.FindClip(id);
						const std::string channel = Text(args, "channel");
						const auto& grade = EffectTracks::GradeChannels();

						if (gradeOnly && std::find(grade.begin(), grade.end(), channel) == grade.end())
						{
							throw EditError("not a grade channel: " + channel);
						}

						const double source = clip.SourceAt(args.Contains("at") ? Number(args, "at") : Number(args, "time"));
						const EaseSpec ease = Internal::ReadEase(args);

						if (EffectTracks::IsFloatChannel(channel))
						{
							clip.Effects.Floats[channel].Set(source, static_cast<float>(Number(args, "value")), ease);
						}
						else if (EffectTracks::IsColorChannel(channel))
						{
							const auto value = Internal::ReadVec3(args, "value");

							if (!value)
							{
								throw EditError("give value as [r, g, b]");
							}

							clip.Effects.Colors[channel].Set(source, *value, ease);
						}
						else
						{
							throw EditError("unknown channel " + channel);
						}
					});
				return ClipResult(SequenceOf(c, args), id);
			};
			const auto clearEffect = [c](const Json& args)
			{
				ClipId id = NoClip;
				Edit(c,
					[&](EditProject&)
					{
						EditSequence& s = SequenceOf(c, args);
						id = ClipOf(s, args);
						EditClip& clip = *s.FindClip(id);

						if (!args.Contains("channel"))
						{
							clip.Effects = {};
							return;
						}

						const std::string channel = args["channel"].AsString();

						if (args.Contains("at"))
						{
							const double source = clip.SourceAt(Number(args, "at"));
							const bool removed =
								(clip.Effects.Floats.contains(channel) && clip.Effects.Floats[channel].Remove(source, 1.0e-3)) ||
								(clip.Effects.Colors.contains(channel) && clip.Effects.Colors[channel].Remove(source, 1.0e-3));

							if (!removed)
							{
								throw EditError("no " + channel + " key there");
							}
						}
						else
						{
							clip.Effects.Floats.erase(channel);
							clip.Effects.Colors.erase(channel);
						}
					});
				return ClipResult(SequenceOf(c, args), id);
			};
			std::vector<std::string> channels = EffectTracks::FloatChannels();
			channels.insert(channels.end(), EffectTracks::ColorChannels().begin(), EffectTracks::ColorChannels().end());
			const Json::Object effectFields{ { "channel", Schema::Enum(channels, "Effect or grade channel.") },
				{ "at", Schema::Number("Timeline seconds (default time).") },
				{ "value", Schema::Number("A number, or [r, g, b] for colour channels.") }, { "ease", Internal::EaseSchema() } };
			add("effect.key",
				"Keys a screen effect or grade channel on a clip (adjustment clips apply to everything below) at a timeline time; keys "
				"sit in the clip's source time.",
				Schema::Object(ClipArgs(effectFields)),
				[keyEffect](const Json& args)
				{
					return keyEffect(args, false);
				});
			add("effect.clear", "Removes a channel's key at a time, a whole channel, or (no channel) every effect of a clip.",
				Schema::Object(ClipArgs({ { "channel", Schema::String("Channel.") }, { "at", Schema::Number("Key time (timeline).") } })),
				clearEffect);
			add("effect.channels", "Effect and grade channel names.", Schema::Object(),
				[](const Json&)
				{
					Json r = Json::MakeObject();
					Json floats = Json::MakeArray();
					Json colors = Json::MakeArray();
					Json grade = Json::MakeArray();

					for (const auto& n : EffectTracks::FloatChannels())
					{
						floats.Push(n);
					}

					for (const auto& n : EffectTracks::ColorChannels())
					{
						colors.Push(n);
					}

					for (const auto& n : EffectTracks::GradeChannels())
					{
						grade.Push(n);
					}

					r["floats"] = std::move(floats);
					r["colors"] = std::move(colors);
					r["grade"] = std::move(grade);
					return r;
				});
			add("grade.key", "Keys a grade channel on a clip or adjustment clip (see effect.channels: grade).",
				Schema::Object(ClipArgs(effectFields)),
				[keyEffect](const Json& args)
				{
					return keyEffect(args, true);
				});
			add("grade.lut", "Sets (or with '' clears) a clip's LUT: a bin item id or a path; lut_blend mixes it in.",
				Schema::Object(ClipArgs({ { "lut", Schema::String("LUT bin id or path.") } })),
				[c](const Json& args)
				{
					ClipId id = NoClip;
					Edit(c,
						[&](EditProject&)
						{
							EditSequence& s = SequenceOf(c, args);
							id = ClipOf(s, args);
							s.FindClip(id)->Lut = args["lut"].AsString("");
						});
					return ClipResult(SequenceOf(c, args), id);
				});
		}

		void RegisterFxTools(
			const Context& c, const std::function<void(std::string, std::string, Json, std::function<Json(const Json&)>)>& add)
		{
			const auto nextId = [](const EditSequence& s)
			{
				std::uint32_t next = 1;

				for (const EditTrack& t : s.Tracks)
				{
					for (const FxEvent& fx : t.Fx)
					{
						next = std::max(next, fx.Id + 1);
					}
				}

				return next;
			};
			add("fx.add",
				"Places screen-space FX on an FX track: a preset (impact_small, impact_big, kill...) or one event as JSON (kind, clock, "
				"world/screen point, strength, duration...).",
				Schema::Object({ { "sequence", SequenceSchema() }, { "track", Schema::String("FX track (default F1).") },
								   { "time", Schema::Number("Timeline seconds.") }, { "preset", Schema::String("Preset name.") },
								   { "event", Schema::Object({}, {}) } },
					{ "time" }),
				[c, nextId](const Json& args)
				{
					std::vector<std::uint32_t> ids;
					Edit(c,
						[&](EditProject&)
						{
							EditSequence& s = SequenceOf(c, args);
							EditTrack* track = s.FindTrack(args["track"].AsString("F1"));

							if (!track || track->Kind != TrackKind::Fx)
							{
								throw EditError("no FX track " + args["track"].AsString("F1"));
							}

							std::vector<FxEvent> events;

							if (args.Contains("preset"))
							{
								events = FxPreset(args["preset"].AsString());

								if (events.empty())
								{
									throw EditError("unknown preset " + args["preset"].AsString());
								}
							}
							else
							{
								try
								{
									events.push_back(FxEventFromJson(args["event"]));
								}
								catch (const std::exception& e)
								{
									throw EditError(e.what());
								}

								events.back().Time = 0.0;
							}

							std::uint32_t next = nextId(s);

							for (FxEvent fx : events)
							{
								fx.Time += Number(args, "time");
								fx.Id = next++;
								ids.push_back(fx.Id);
								track->Fx.push_back(fx);
							}

							std::stable_sort(track->Fx.begin(), track->Fx.end(),
								[](const FxEvent& a, const FxEvent& b)
								{
									return a.Time < b.Time;
								});
						});
					Json r = Json::MakeObject();
					Json list = Json::MakeArray();

					for (const auto id : ids)
					{
						list.Push(id);
					}

					r["ids"] = std::move(list);
					return r;
				});
			add("fx.remove", "Removes FX events by id.",
				Schema::Object(
					{ { "sequence", SequenceSchema() }, { "ids", Schema::ArrayOf(Schema::Integer("Id."), "FX ids.") } }, { "ids" }),
				[c](const Json& args)
				{
					std::size_t removed = 0;
					Edit(c,
						[&](EditProject&)
						{
							std::vector<std::uint32_t> ids;

							for (const Json& id : args["ids"].GetArray())
							{
								ids.push_back(static_cast<std::uint32_t>(id.AsInt(0)));
							}

							for (EditTrack& t : SequenceOf(c, args).Tracks)
							{
								removed += std::erase_if(t.Fx,
									[&](const FxEvent& fx)
									{
										return std::find(ids.begin(), ids.end(), fx.Id) != ids.end();
									});
							}

							if (removed == 0)
							{
								throw EditError("no such FX");
							}
						});
					Json r = Json::MakeObject();
					r["removed"] = static_cast<std::uint64_t>(removed);
					return r;
				});
			add("fx.list", "FX events on the sequence's FX tracks.", Schema::Object({ { "sequence", SequenceSchema() } }),
				[c](const Json& args)
				{
					Json list = Json::MakeArray();

					for (const EditTrack& t : SequenceOf(c, args).Tracks)
					{
						for (const FxEvent& fx : t.Fx)
						{
							Json j = ToJson(fx);
							j["track"] = t.Id;
							list.Push(std::move(j));
						}
					}

					return list;
				});
			add("fx.on_hits",
				"A preset at every hit: an audio clip's analysis times of a kind (audioClip + kind, default mid) or given times.",
				Schema::Object({ { "sequence", SequenceSchema() }, { "track", Schema::String("FX track (default F1).") },
					{ "audioClip", Schema::Integer("Analysed audio clip.") }, { "kind", Schema::String("mid, low, beat, bar...") },
					{ "times", Schema::ArrayOf(Schema::Number("Timeline seconds."), "Hit times.") },
					{ "preset", Schema::String("Preset (default impact_small).") },
					{ "intensity", Schema::Number("Scales every event's strength (shake, punch, flash), 0..2; default 0.3: on every beat the preset's full strength is far too much.") } }),
				[c](const Json& args)
				{
					std::size_t placed = 0;
					Edit(c,
						[&](EditProject&)
						{
							EditSequence& s = SequenceOf(c, args);
							Json hitArgs = args;

							if (!hitArgs.Contains("kind"))
							{
								hitArgs["kind"] = "mid";
							}

							const auto times = HitTimes(c, s, hitArgs);
							auto events = FxPreset(args["preset"].AsString("impact_small"));
							const float intensity = static_cast<float>(std::clamp(args["intensity"].AsNumber(DefaultBeatFxIntensity), 0.0, 2.0));

							for (FxEvent& event : events)
							{
								event.Strength *= intensity;
							}

							if (events.empty())
							{
								throw EditError("unknown preset " + args["preset"].AsString());
							}

							placed = FxOnHits(s, args["track"].AsString("F1"), times, events);
						});
					Json r = Json::MakeObject();
					r["events"] = static_cast<std::uint64_t>(placed);
					return r;
				});
		}

		void RegisterAudioTools(
			const Context& c, const std::function<void(std::string, std::string, Json, std::function<Json(const Json&)>)>& add)
		{
			add("audio.analyze",
				"Analyses an audio source (or a clip's): waveform peaks, tempo, beats, bars, band onsets, energy and sections, cached in "
				"the project. In the background when the host has an analyzer (wait blocks until done).",
				Schema::Object(ClipArgs({ { "source", Schema::String("Bin item id (instead of clip).") },
					{ "sensitivity", Schema::Number("Onsets (default 1).") }, { "minBpm", Schema::Number("Default 70.") },
					{ "maxBpm", Schema::Number("Default 180.") }, { "beatsPerBar", Schema::Integer("Default 4.") },
					{ "minSectionSeconds", Schema::Number("Default 8.") },
					{ "wait", Schema::Boolean("Block until done (background only).") } })),
				[c](const Json& args)
				{
					EditProject& project = ProjectOf(c);
					const std::string source = SourceOf(c, args);
					const BinItem* item = project.FindBin(source);

					if (!item || item->Kind != BinKind::Audio)
					{
						throw ToolError(source + " is not audio");
					}

					const AudioAnalysisSettings settings = AudioAnalysisSettings::FromJson(args);
					const auto file = project.Resolve(item->Path);
					Json r = Json::MakeObject();
					r["source"] = source;

					if (c->Desc.Analyzer)
					{
						c->Desc.Analyzer->Request(source, file, settings);

						if (args["wait"].AsBool(false))
						{
							c->Desc.Analyzer->Wait(120.0);
						}

						c->Desc.Analyzer->Collect(project);
						const std::string error = c->Desc.Analyzer->GetError(source);

						if (!error.empty())
						{
							throw ToolError(error);
						}

						r["busy"] = c->Desc.Analyzer->IsBusy(source);
					}
					else
					{
						if (!c->Desc.Decoder)
						{
							throw ToolError("no audio decoder");
						}

						std::vector<float> mono;
						double rate = 0.0;
						std::string error;

						if (!c->Desc.Decoder(file, mono, rate, error) || rate <= 0.0)
						{
							throw ToolError(error.empty() ? "cannot decode " + file.string() : error);
						}

						AudioAnalysis analysis = AnalyzeWaveform(mono, rate, settings);
						analysis.Source = source;
						AnalyzeRhythm(analysis, mono);
						project.Analyses[source] = std::move(analysis);
						r["busy"] = false;
					}

					if (const auto it = project.Analyses.find(source); it != project.Analyses.end())
					{
						r["analyzed"] = it->second.HasRhythm;
						r["bpm"] = it->second.Bpm;
						r["sections"] = static_cast<std::uint64_t>(it->second.Sections.size());
					}

					return r;
				});
			add("audio.analysis",
				"An audio source's (or clip's) analysis over a source range: length, offset, bpm, phase, peaks (0..1), energy, beats, "
				"bars, kicks, snares, hats, vocals, sections [{t, name, confidence}]. Times are relative to from; for a clip, "
				"timelineOffset maps them to the timeline.",
				Schema::Object(ClipArgs(
					{ { "source", Schema::String("Bin item id (instead of clip).") }, { "from", Schema::Number("Source seconds.") },
						{ "to", Schema::Number("Source seconds.") }, { "peaksPerSecond", Schema::Number("Default 25.") } })),
				[c](const Json& args)
				{
					EditProject& project = ProjectOf(c);

					if (c->Desc.Analyzer)
					{
						c->Desc.Analyzer->Collect(project);
					}

					const std::string source = SourceOf(c, args);
					const auto it = project.Analyses.find(source);

					if (it == project.Analyses.end())
					{
						throw ToolError("no analysis of " + source + " (run audio.analyze)");
					}

					double from = args["from"].AsNumber(0.0);
					double to = args["to"].AsNumber(-1.0);
					std::optional<double> offset;

					if (!args.Contains("source"))
					{
						const EditSequence& s = SequenceOf(c, args);
						const EditClip& clip = ClipRef(s, ClipOf(s, args));

						if (!args.Contains("from"))
						{
							from = clip.SourceLow();
							to = clip.SourceHigh();
						}

						offset = clip.Start + (from - clip.SourceIn);
					}

					Json r = it->second.Summary(from, to, args["peaksPerSecond"].AsNumber(25.0));

					if (offset)
					{
						r["timelineOffset"] = *offset;
					}

					return r;
				});
			add("audio.promote_grid", "Makes an audio clip's analysed grid the sequence grid (ruler and snapping).",
				Schema::Object(ClipArgs()),
				[c](const Json& args)
				{
					Edit(c,
						[&](EditProject& project)
						{
							EditSequence& s = SequenceOf(c, args);
							PromoteGrid(project, s, ClipOf(s, args));
						});
					const TimelineGrid& g = SequenceOf(c, args).Grid;
					Json r = Json::MakeObject();
					r["bpm"] = g.Bpm;
					r["offset"] = g.Offset;
					r["beatsPerBar"] = g.BeatsPerBar;
					return r;
				});
			add("audio.rhythm",
				"Edits an analysis' grid: taps (source seconds, one per beat) fit the tempo and phase, or bpm + downbeat set it; "
				"downbeat alone moves the bar phase.",
				Schema::Object(ClipArgs({ { "source", Schema::String("Bin item id (instead of clip).") },
					{ "taps", Schema::ArrayOf(Schema::Number("Source seconds."), "Tapped beats.") }, { "bpm", Schema::Number("Tempo.") },
					{ "downbeat", Schema::Number("A downbeat, source seconds.") },
					{ "beatsPerBar", Schema::Integer("Default the analysis'.") } })),
				[c](const Json& args)
				{
					EditProject& project = ProjectOf(c);
					const std::string source = SourceOf(c, args);
					const auto it = project.Analyses.find(source);

					if (it == project.Analyses.end())
					{
						throw ToolError("no analysis of " + source + " (run audio.analyze)");
					}

					AudioAnalysis& a = it->second;
					const auto perBar =
						static_cast<std::uint32_t>(std::clamp<std::int64_t>(args["beatsPerBar"].AsInt(a.BeatsPerBar), 1, 16));

					try
					{
						if (args.Contains("taps"))
						{
							const auto taps = ReadTimes(args, "taps");
							double bpm = 0.0;
							double phase = 0.0;

							if (!TempoFromTaps(taps, bpm, phase))
							{
								throw ToolError("need at least two taps about a beat apart");
							}

							a.SetRhythm(bpm, args["downbeat"].AsNumber(phase), perBar);
						}
						else if (args.Contains("bpm"))
						{
							a.SetRhythm(Number(args, "bpm"), args["downbeat"].AsNumber(a.Bars.empty() ? a.Phase : a.Bars.front()), perBar);
						}
						else if (args.Contains("downbeat"))
						{
							a.SetDownbeat(Number(args, "downbeat"));
						}
						else
						{
							throw ToolError("give taps, bpm or downbeat");
						}
					}
					catch (const std::invalid_argument& e)
					{
						throw ToolError(e.what());
					}

					project.Touch(); // Grids drawn from it change.
					Json r = Json::MakeObject();
					r["bpm"] = a.Bpm;
					r["phase"] = a.Phase;
					r["bars"] = static_cast<std::uint64_t>(a.Bars.size());
					return r;
				});
			add("audio.cut_on_beats", "Razors a clip at every N-th beat of the active grid inside it; returns the new parts.",
				Schema::Object(ClipArgs({ { "every", Schema::Integer("Beats (default 1; 4 = every bar in 4/4).") } })),
				[c](const Json& args)
				{
					std::vector<ClipId> parts;
					Edit(c,
						[&](EditProject& project)
						{
							EditSequence& s = SequenceOf(c, args);
							parts = CutOnBeats(project, s, ClipOf(s, args),
								static_cast<std::uint32_t>(std::clamp<std::int64_t>(args["every"].AsInt(1), 1, 64)));
						});
					Json r = Json::MakeObject();
					r["parts"] = Ids(parts);
					return r;
				});
			add("audio.snap_cuts", "Moves each clip's start to the nearest beat within tolerance (a cut rolls both edges).",
				Schema::Object(ClipArgs({ { "clips", Schema::ArrayOf(Schema::Integer("Clip id."), "Clip ids.") },
					{ "tolerance", Schema::Number("Seconds (default 0.25).") } })),
				[c](const Json& args)
				{
					std::size_t moved = 0;
					Edit(c,
						[&](EditProject& project)
						{
							EditSequence& s = SequenceOf(c, args);
							moved = SnapCutsToBeats(project, s, ClipsOf(s, args), args["tolerance"].AsNumber(0.25));
						});
					Json r = Json::MakeObject();
					r["moved"] = static_cast<std::uint64_t>(moved);
					return r;
				});
		}

		void RegisterPlaybackTools(
			const Context& c, const std::function<void(std::string, std::string, Json, std::function<Json(const Json&)>)>& add)
		{
			const auto player = [c]() -> EditPlayer&
			{
				if (!c->Desc.Player)
				{
					throw ToolError("no edit player");
				}

				return *c->Desc.Player;
			};
			const auto status = [player]()
			{
				EditPlayer& p = player();
				const EditView& v = p.GetView();
				Json r = Json::MakeObject();
				r["time"] = p.GetTime();
				r["length"] = p.GetLength();
				r["playing"] = p.IsPlaying();
				r["speed"] = p.GetSpeed();
				r["clip"] = static_cast<std::uint64_t>(v.PrimaryClip);

				if (v.SecondaryClip != NoClip)
				{
					r["blendingTo"] = static_cast<std::uint64_t>(v.SecondaryClip);
					r["weight"] = v.Weight;
				}

				if (v.PrimaryClip != NoClip && !p.GetError(v.PrimaryClip).empty())
				{
					r["error"] = p.GetError(v.PrimaryClip);
				}

				return r;
			};
			add("playback.play", "Plays from the current time.", Schema::Object(),
				[player, status](const Json&)
				{
					player().Play();
					return status();
				});
			add("playback.pause", "Pauses.", Schema::Object(),
				[player, status](const Json&)
				{
					player().Pause();
					return status();
				});
			add("playback.seek", "Moves the playhead.", Schema::Object({ { "time", Schema::Number("Timeline seconds.") } }, { "time" }),
				[player, status](const Json& args)
				{
					player().Seek(Number(args, "time"));
					return status();
				});
			add("playback.speed", "Playback speed (below 0: backwards).",
				Schema::Object({ { "speed", Schema::Number("Speed.") } }, { "speed" }),
				[player, status](const Json& args)
				{
					player().SetSpeed(Number(args, "speed"));
					return status();
				});
			add("playback.status", "Time, length, playing, speed and the clip showing.", Schema::Object(),
				[status](const Json&)
				{
					return status();
				});
		}

		std::string Fixed(double value, int digits = 3)
		{
			char buffer[64];
			std::snprintf(buffer, sizeof(buffer), "%.*f", digits, value);
			return buffer;
		}

		ShaderLabHost& LabOf(const Context& c)
		{
			if (!c->Desc.Shaders)
			{
				throw ToolError("no shader lab in this host");
			}

			return *c->Desc.Shaders;
		}

		ShaderStatus LabStatus(const Context& c, const std::string& id)
		{
			auto status = LabOf(c).Status(id);

			if (!status)
			{
				throw ToolError("no shader '" + id + "'");
			}

			return *status;
		}

		EditClip& ShaderClipOf(const Context& c, const Json& args, ClipId& id)
		{
			EditSequence& s = SequenceOf(c, args);
			id = ClipOf(s, args);
			EditClip& clip = *s.FindClip(id);

			if (!clip.Shader)
			{
				throw EditError("not a shader clip");
			}

			return clip;
		}

		// A parameter value: a number or an array of 1 to 4 numbers.
		std::vector<float> ShaderValueArg(const Json& value)
		{
			std::vector<float> out;

			if (value.IsArray())
			{
				for (const Json& v : value.GetArray())
				{
					out.push_back(v.AsFloat());
				}
			}
			else if (value.IsNumber() || value.IsBool())
			{
				out.push_back(value.IsBool() ? (value.AsBool() ? 1.0f : 0.0f) : value.AsFloat());
			}

			if (out.empty() || out.size() > 4)
			{
				throw ToolError("value is a number or an array of 1 to 4 numbers");
			}

			return out;
		}

		// The shader's parameter id for a name (an alias maps to its current id).
		std::string ShaderParamId(const ShaderStatus& status, const std::string& name)
		{
			for (const ShaderParamInfo& p : status.Params)
			{
				if (p.Id == name || std::find(p.Aliases.begin(), p.Aliases.end(), name) != p.Aliases.end())
				{
					return p.Id;
				}
			}

			throw ToolError("shader '" + status.Id + "' has no parameter '" + name + "'");
		}

		Json ShaderPlacementSchema()
		{
			return Schema::Object(ClipArgs({ { "position", AnySchema("[x,y,z] world centre (volumes, objects).") },
				{ "rotation", AnySchema("[pitch,yaw,roll] degrees.") }, { "scale", AnySchema("[x,y,z] half extents, or a number.") },
				{ "shape", Schema::Enum({ "box", "sphere" }, "Volume or object shape.") },
				{ "steps", Schema::Integer("Raymarch steps per pixel, 1..256 (default 64).") },
				{ "mask", Schema::Integer("Render mask layer bits it applies to (0: all).") },
				{ "at", Schema::Number("Key the placement at this timeline time (default: constant).") } }));
		}

		// Sets the placement fields given, keyed at "at" or constant.
		void ApplyShaderPlacement(EditClip& clip, const Json& args, bool keyAt)
		{
			ShaderClip& s = *clip.Shader;
			const bool keyed = keyAt && args.Contains("at");
			const double local = keyed ? Number(args, "at") - clip.Start : 0.0;
			const auto key = [&](Track<Vec3>& track, const Vec3& value)
			{
				if (!keyed)
				{
					track.Keys.clear();
				}

				track.Set(local, value);
			};

			if (const auto position = Internal::ReadVec3(args, "position"))
			{
				key(s.Position, *position);
			}

			if (const auto rotation = Internal::ReadVec3(args, "rotation"))
			{
				key(s.Rotation, *rotation);
			}

			if (args["scale"].IsNumber())
			{
				const float k = args["scale"].AsFloat(1.0f);
				key(s.Scale, Vec3{ k, k, k });
			}
			else if (const auto scale = Internal::ReadVec3(args, "scale"))
			{
				key(s.Scale, *scale);
			}

			if (args.Contains("shape") && !ParseShaderShape(args["shape"].AsString(), s.Shape))
			{
				throw ToolError("shape is box or sphere");
			}

			if (args.Contains("steps"))
			{
				s.Steps = static_cast<std::uint32_t>(std::clamp(args["steps"].AsNumber(64.0), 1.0, 256.0));
			}

			if (args.Contains("mask"))
			{
				s.Mask = static_cast<std::uint32_t>(std::max(args["mask"].AsNumber(0.0), 0.0));
			}
		}

		// An audio effect chain the arguments name: a clip's (clip, or track and time; it must be on
		// an audio track) or a track's (track alone). time: the chain's key time for "at".
		struct AudioChain
		{
			std::vector<ClipEffect>* Stack = nullptr;
			EditClip* Clip = nullptr;
			EditTrack* Track = nullptr;
		};

		AudioChain AudioChainOf(EditSequence& s, const Json& args)
		{
			AudioChain chain;

			if (args.Contains("clip") || args.Contains("time"))
			{
				const ClipId id = ClipOf(s, args);

				for (EditTrack& t : s.Tracks)
				{
					if (EditClip* clip = t.Find(id))
					{
						if (t.Kind != TrackKind::Audio)
						{
							throw ToolError("audio effects go on audio clips and tracks");
						}

						chain.Clip = clip;
						chain.Track = &t;
						chain.Stack = &clip->Stack;
						return chain;
					}
				}

				throw ToolError("no clip");
			}

			EditTrack* track = s.FindTrack(Text(args, "track"));

			if (!track || track->Kind != TrackKind::Audio)
			{
				throw ToolError("give an audio clip (clip, or track and time) or an audio track");
			}

			chain.Track = track;
			chain.Stack = &track->Effects;
			return chain;
		}

		Json AudioChainJson(const std::vector<ClipEffect>& stack)
		{
			Json effects = Json::MakeArray();

			for (const ClipEffect& effect : stack)
			{
				effects.Push(ToJson(effect));
			}

			Json r = Json::MakeObject();
			r["effects"] = std::move(effects);
			return r;
		}

		void RegisterAudioEffectTools(
			const Context& c, const std::function<void(std::string, std::string, Json, std::function<Json(const Json&)>)>& add)
		{
			const auto chainArgs = [](Json::Object extra = {})
			{
				Json::Object fields = ClipArgs(std::move(extra));
				fields["track"] = Schema::String("Track id: with time, that audio clip; alone, the track's own chain (its mix).");
				return fields;
			};

			add("audio_fx.library",
				"Every audio effect for the Effects browser (Audio Effects folder): id, name, folder, category, description and params "
				"(id, name, kind, default, min, max, unit).",
				Schema::Object(),
				[](const Json&)
				{
					Json effects = Json::MakeArray();

					for (const auto& spec : Engine::AudioEffectLibrary())
					{
						effects.Push(ToJson(spec));
					}

					Json r = Json::MakeObject();
					r["effects"] = std::move(effects);
					return r;
				});
			add("audio_fx.list", "An audio clip's or audio track's effect chain with keyed params.", Schema::Object(chainArgs()),
				[c](const Json& args)
				{
					return AudioChainJson(*AudioChainOf(SequenceOf(c, args), args).Stack);
				});
			add("audio_fx.apply", "Adds an audio effect (audio_fx.library id) to an audio clip's chain or an audio track's chain.",
				Schema::Object(chainArgs({ { "effect", Schema::String("Audio effect id.") },
								   { "index", Schema::Integer("Chain position (default: last).") } }),
					{ "effect" }),
				[c](const Json& args)
				{
					std::string instance;
					Edit(c,
						[&](EditProject&)
						{
							const auto chain = AudioChainOf(SequenceOf(c, args), args);
							std::optional<std::size_t> index;

							if (args.Contains("index"))
							{
								index = static_cast<std::size_t>(std::max<std::int64_t>(args["index"].AsInt(0), 0));
							}

							instance = AddAudioEffect(*chain.Stack, Text(args, "effect"), index).Id;
						});
					Json r = AudioChainJson(*AudioChainOf(SequenceOf(c, args), args).Stack);
					r["instance"] = instance;
					return r;
				});
			add("audio_fx.remove", "Removes an audio effect instance.",
				Schema::Object(chainArgs({ { "instance", Schema::String("Instance id (afx1...).") } }), { "instance" }),
				[c](const Json& args)
				{
					Edit(c,
						[&](EditProject&)
						{
							RemoveAudioEffect(*AudioChainOf(SequenceOf(c, args), args).Stack, Text(args, "instance"));
						});
					return AudioChainJson(*AudioChainOf(SequenceOf(c, args), args).Stack);
				});
			add("audio_fx.enable", "Turns an audio effect instance on or off.",
				Schema::Object(chainArgs({ { "instance", Schema::String("Instance id.") }, { "enabled", Schema::Boolean("On.") } }),
					{ "instance", "enabled" }),
				[c](const Json& args)
				{
					Edit(c,
						[&](EditProject&)
						{
							FindAudioEffectInstance(*AudioChainOf(SequenceOf(c, args), args).Stack, Text(args, "instance")).Enabled =
								args["enabled"].AsBool(true);
						});
					return AudioChainJson(*AudioChainOf(SequenceOf(c, args), args).Stack);
				});
			add("audio_fx.key",
				"Keys an audio effect parameter at a timeline time (at), or sets one value for the whole clip or track (constant). Clip "
				"keys are stored in file seconds, so they stay on the sound when the clip moves.",
				Schema::Object(chainArgs({ { "instance", Schema::String("Instance id.") }, { "param", Schema::String("Param id.") },
								   { "value", Schema::Number("Value.") }, { "at", Schema::Number("Timeline seconds.") },
								   { "ease", Internal::EaseSchema() }, { "constant", Schema::Boolean("One value (clears its keys).") },
								   { "remove", Schema::Boolean("Removes the key at at instead.") } }),
					{ "instance", "param" }),
				[c](const Json& args)
				{
					Edit(c,
						[&](EditProject&)
						{
							const auto chain = AudioChainOf(SequenceOf(c, args), args);
							const double at = args.Contains("at") ? Number(args, "at") : (chain.Clip ? chain.Clip->Start : 0.0);
							const double time = chain.Clip ? chain.Clip->SourceAt(at) : at;

							if (args["remove"].AsBool(false))
							{
								auto& track = FindAudioEffectInstance(*chain.Stack, Text(args, "instance")).Numbers[Text(args, "param")];
								std::erase_if(track.Keys,
									[&](const auto& key)
									{
										return std::abs(key.Time - time) < 1.0e-4;
									});
								return;
							}

							KeyAudioEffect(*chain.Stack, Text(args, "instance"), Text(args, "param"), time,
								static_cast<float>(Number(args, "value")), Internal::ReadEaseOr(args, Ease::Linear),
								args["constant"].AsBool(false));
						});
					return AudioChainJson(*AudioChainOf(SequenceOf(c, args), args).Stack);
				});
			add("audio.export",
				"Renders the sequence's audio offline (clips, fades, track volume and pan, clip and track effect chains) to a 16-bit WAV.",
				Schema::Object({ { "sequence", SequenceSchema() }, { "path", Schema::String("Output .wav (relative: the project root).") },
								   { "start", Schema::Number("Timeline seconds (default 0).") },
								   { "end", Schema::Number("Timeline seconds (default: the end).") },
								   { "rate", Schema::Integer("Sample rate (default 48000).") } },
					{ "path" }),
				[c](const Json& args)
				{
					const EditSequence& s = SequenceOf(c, args);
					Engine::TimelineMixDesc desc;
					desc.Start = args["start"].AsNumber(0.0);
					desc.End = args.Contains("end") ? Number(args, "end") : s.Length();
					desc.SampleRate = static_cast<std::uint32_t>(std::clamp<std::int64_t>(args["rate"].AsInt(48000), 8000, 192000));
					desc.Buses = SequenceAudioBuses(s);

					if (desc.End <= desc.Start)
					{
						throw ToolError("nothing to export (end is not after start)");
					}

					const auto clips = FlattenAudio(ProjectOf(c), s);
					const auto mix = Engine::MixTimelineAudio(clips, desc);
					const auto path = ResolvePath(c, Text(args, "path"));
					std::string error;

					if (!Engine::WriteWavFile(path, mix.Samples, mix.SampleRate, 2, &error))
					{
						throw ToolError(error);
					}

					Json r = Json::MakeObject();
					r["path"] = path.generic_string();
					r["seconds"] = desc.End - desc.Start;
					r["rate"] = mix.SampleRate;
					Json warnings = Json::MakeArray();

					for (const auto& warning : mix.Warnings)
					{
						warnings.Push(warning);
					}

					r["warnings"] = std::move(warnings);
					return r;
				});
		}

		ExportHost& ExportOf(const Context& c)
		{
			if (!c->Desc.Export)
			{
				throw ToolError("no video export in this host");
			}

			return *c->Desc.Export;
		}

		Json SettingsSchema()
		{
			Json schema = Schema::Object();
			schema["description"] = "A preset object (export.presets' fields); \"base\" names the preset it starts from.";
			return schema;
		}

		void RegisterExportTools(
			const Context& c, const std::function<void(std::string, std::string, Json, std::function<Json(const Json&)>)>& add)
		{
			add("export.presets", "The export presets (built-in and the project's) and the encoders this build has.", Schema::Object(),
				[c](const Json&)
				{
					Json presets = Json::MakeArray();

					for (const ExportPreset& preset : ExportOf(c).GetPresets())
					{
						presets.Push(ToJson(preset));
					}

					Json encoders = Json::MakeArray();

					for (const std::string& name : ExportOf(c).GetEncoders())
					{
						encoders.Push(name);
					}

					// The H.264 / HEVC profiles and levels a preset may name.
					Json profiles = Json::MakeObject();
					Json levels = Json::MakeObject();

					for (const char* codec : { "h264", "hevc" })
					{
						Json p = Json::MakeArray();
						Json l = Json::MakeArray();

						for (const std::string& name : ExportProfiles(codec))
						{
							p.Push(name);
						}

						for (const std::string& name : ExportLevels(codec))
						{
							l.Push(name);
						}

						profiles[codec] = std::move(p);
						levels[codec] = std::move(l);
					}

					Json r = Json::MakeObject();
					r["presets"] = std::move(presets);
					r["encoders"] = std::move(encoders);
					r["profiles"] = std::move(profiles);
					r["levels"] = std::move(levels);
					return r;
				});
			add("export.start",
				"Renders and encodes a range of a sequence offline (deterministic, frame by frame). Returns at once; "
				"poll export.status. One export at a time.",
				Schema::Object({ { "preset", Schema::String("A preset id (export.presets).") }, { "settings", SettingsSchema() },
					{ "output",
						Schema::String(
							"The file (or the folder of an image sequence). Default: exports/<sequence>.<ext> in the project folder.") },
					{ "sequence", SequenceSchema() }, { "range", Schema::Enum({ "timeline", "inout", "selection" }, "Default timeline.") },
					{ "start", Schema::Number("inout: start seconds.") }, { "end", Schema::Number("inout: end seconds.") },
					{ "clips", Schema::ArrayOf(Schema::Integer("Clip id."), "selection: the clips.") } }),
				[c](const Json& args)
				{
					ExportHost& host = ExportOf(c);
					const EditSequence& sequence = SequenceOf(c, args);
					ExportRequest request;
					request.Sequence = args.Contains("sequence") ? args["sequence"].AsString() : std::string();

					try
					{
						const auto presets = host.GetPresets();

						if (args["settings"].IsObject())
						{
							request.Preset = ExportPresetFromJson(args["settings"], presets);
						}
						else
						{
							const std::string id = args["preset"].IsString() ? args["preset"].AsString() : std::string("youtube-1080p60");
							const auto it = std::find_if(presets.begin(), presets.end(),
								[&](const ExportPreset& p)
								{
									return p.Id == id;
								});

							if (it == presets.end())
							{
								throw ToolError("no preset '" + id + "' (export.presets lists them)");
							}

							request.Preset = *it;
						}

						const std::string range = args["range"].IsString() ? args["range"].AsString() : std::string("timeline");
						ExportRangeKind kind = ExportRangeKind::Timeline;
						std::optional<double> start, end;
						std::vector<ClipId> selection;

						if (range == "inout")
						{
							kind = ExportRangeKind::InOut;
							start = Number(args, "start");
							end = Number(args, "end");
						}
						else if (range == "selection")
						{
							kind = ExportRangeKind::Selection;
							selection = ClipsOf(sequence, args);
						}
						else if (range != "timeline")
						{
							throw ToolError("range is timeline, inout or selection");
						}

						request.Range = ResolveExportRange(sequence, kind, start, end, selection);
					}
					catch (const EditError& e)
					{
						throw ToolError(e.what());
					}

					if (args["output"].IsString() && !args["output"].AsString().empty())
					{
						request.Output = ResolvePath(c, args["output"].AsString());
					}
					else
					{
						const std::filesystem::path folder =
							c->Desc.Project && !c->Desc.Project->GetFolder().empty() ? c->Desc.Project->GetFolder() : c->Desc.Root;
						const std::string ext = request.Preset.Codec == "png" ? std::string() : "." + request.Preset.Container;
						request.Output = folder / "exports" / ((sequence.Id.empty() ? std::string("main") : sequence.Id) + ext);
					}

					const std::string error = host.Start(request);

					if (!error.empty())
					{
						throw ToolError(error);
					}

					Json r = ToJson(host.GetStatus());
					r["output"] = request.Output.generic_string();
					r["start"] = request.Range.Start;
					r["end"] = request.Range.End;
					return r;
				});
			add("export.status", "The running (or last) export: state, frames, fps, ETA, encoder, output, error.", Schema::Object(),
				[c](const Json&)
				{
					return ToJson(ExportOf(c).GetStatus());
				});
			add("export.cancel", "Stops the running export and deletes its output.", Schema::Object(),
				[c](const Json&)
				{
					ExportOf(c).Cancel();
					return ToJson(ExportOf(c).GetStatus());
				});
		}

		void RegisterShaderTools(const Context& c,
			const std::function<void(std::string, std::string, Json, std::function<Json(const Json&)>)>& add, Tooling::ToolServer& server,
			const std::string& prefix)
		{
			add("shader.list", "The project's lab shaders: id, name, kind, version, compiling, params and errors of each.",
				Schema::Object(),
				[c](const Json&)
				{
					Json list = Json::MakeArray();

					for (const std::string& id : LabOf(c).List())
					{
						if (const auto status = LabOf(c).Status(id))
						{
							list.Push(ToJson(*status));
						}
					}

					return list;
				});
			add("shader.templates", "Starting points for shader.create: id, name, kind and description.", Schema::Object(),
				[c](const Json&)
				{
					Json list = Json::MakeArray();

					for (const ShaderTemplate& t : LabOf(c).Templates())
					{
						Json j = Json::MakeObject();
						j["id"] = t.Id;
						j["name"] = t.Name;
						j["kind"] = ToString(t.Kind);
						j["description"] = t.Description;
						list.Push(std::move(j));
					}

					return list;
				});
			add("shader.create",
				"Creates a lab shader (shaders/<id>/shader.slang and effect.json) from a template or given source and compiles it. "
				"Returns its status; shader.errors after a moment says whether it compiled.",
				Schema::Object(
					{ { "id", Schema::String("Folder name: letters, digits, '-' and '_'.") }, { "name", Schema::String("Display name.") },
						{ "kind", Schema::Enum({ "screen", "volume", "object" }, "What it draws (default screen).") },
						{ "template", Schema::String("A template id (shader.templates).") },
						{ "source", Schema::String("Slang source instead of a template.") } },
					{ "id" }),
				[c](const Json& args)
				{
					ShaderCreateDesc desc;
					desc.Id = Text(args, "id");
					desc.Name = args["name"].AsString(desc.Id);
					desc.Template = args["template"].AsString();
					desc.Source = args["source"].AsString();

					if (args.Contains("kind") && !ParseShaderKind(args["kind"].AsString(), desc.Kind))
					{
						throw ToolError("kind is screen, volume or object");
					}

					try
					{
						return ToJson(LabOf(c).Create(desc));
					}
					catch (const std::invalid_argument& error)
					{
						throw ToolError(error.what());
					}
				});
			add("shader.read", "A lab shader's Slang source.", Schema::Object({ { "id", Schema::String("Shader id.") } }, { "id" }),
				[c](const Json& args)
				{
					const std::string id = Text(args, "id");
					LabStatus(c, id);
					Json j = Json::MakeObject();
					j["id"] = id;
					j["source"] = LabOf(c).Read(id);
					return j;
				});
			add("shader.errors",
				"A lab shader's last compile: errors and warnings with line and column (empty when it compiled), its version and "
				"whether it is compiling or disabled. The last good version keeps drawing.",
				Schema::Object({ { "id", Schema::String("Shader id.") } }, { "id" }),
				[c](const Json& args)
				{
					return ToJson(LabStatus(c, Text(args, "id")));
				});
			add("shader.params",
				"A lab shader's parameters from its annotations: id, label, kind (float, vector, color, bool, enum, texture), "
				"components, min, max, default, options.",
				Schema::Object({ { "id", Schema::String("Shader id.") } }, { "id" }),
				[c](const Json& args)
				{
					Json list = Json::MakeArray();

					for (const ShaderParamInfo& p : LabStatus(c, Text(args, "id")).Params)
					{
						list.Push(ToJson(p));
					}

					return list;
				});
			add("shader.place",
				"Places a lab shader on the timeline as a shader clip (video or adjustment track; overwrites what was there). Screen "
				"shaders draw over everything; volumes and objects sit in the scene at position, rotation and scale.",
				Schema::Object(
					{ { "sequence", SequenceSchema() }, { "id", Schema::String("Shader id.") },
						{ "track", Schema::String("Video or adjustment track (default V2).") },
						{ "start", Schema::Number("Timeline seconds.") }, { "duration", Schema::Number("Seconds.") },
						{ "position", AnySchema("[x,y,z] world centre.") }, { "rotation", AnySchema("[pitch,yaw,roll] degrees.") },
						{ "scale", AnySchema("[x,y,z] half extents, or a number.") },
						{ "shape", Schema::Enum({ "box", "sphere" }, "Volume or object shape (default box).") },
						{ "steps", Schema::Integer("Raymarch steps, 1..256 (default 64).") },
						{ "mask", Schema::Integer("Render mask layer bits (0: all).") } },
					{ "id", "start", "duration" }),
				[c](const Json& args)
				{
					const std::string id = Text(args, "id");
					LabStatus(c, id);
					ClipId clip = NoClip;
					Edit(c,
						[&](EditProject& project)
						{
							EditSequence& s = SequenceOf(c, args);
							ShaderClip shader;
							shader.Shader = id;
							clip = AddShaderClip(project, s, args["track"].AsString("V2"), Number(args, "start"), Number(args, "duration"),
								std::move(shader));
							ApplyShaderPlacement(*s.FindClip(clip), args, false);
						});
					return ClipResult(SequenceOf(c, args), clip);
				});
			add("shader.move", "Changes a shader clip's placement (position, rotation, scale, shape, steps, mask); at keys it.",
				ShaderPlacementSchema(),
				[c](const Json& args)
				{
					ClipId id = NoClip;
					Edit(c,
						[&](EditProject&)
						{
							ApplyShaderPlacement(ShaderClipOf(c, args, id), args, true);
						});
					return ClipResult(SequenceOf(c, args), id);
				});
			add("shader.remove", "Deletes a shader clip.", Schema::Object(ClipArgs({})),
				[c](const Json& args)
				{
					ClipId id = NoClip;
					Edit(c,
						[&](EditProject& project)
						{
							EditSequence& s = SequenceOf(c, args);
							ShaderClipOf(c, args, id);
							DeleteClips(project, s, { id }, false);
						});
					Json j = Json::MakeObject();
					j["removed"] = static_cast<std::uint64_t>(id);
					return j;
				});
			add("shader.set",
				"Sets a shader clip parameter for the whole clip (its keys go): value is a number, a bool or [x,y,z...]. image: a "
				"texture parameter's file or bin item.",
				Schema::Object(ClipArgs({ { "param", Schema::String("Parameter id.") }, { "value", AnySchema("Number, bool or array.") },
					{ "image", Schema::String("Texture parameters: a file path or bin item id.") } })),
				[c](const Json& args)
				{
					ClipId id = NoClip;
					Edit(c,
						[&](EditProject&)
						{
							EditClip& clip = ShaderClipOf(c, args, id);
							const std::string param = ShaderParamId(LabStatus(c, clip.Shader->Shader), Text(args, "param"));

							if (args.Contains("image"))
							{
								clip.Shader->Images[param] = args["image"].AsString();
								return;
							}

							KeyShaderValue(*clip.Shader, param, ShaderValueArg(args["value"]), 0.0, true);
						});
					return ClipResult(SequenceOf(c, args), id);
				});
			add("shader.key",
				"Keys a shader clip parameter at a time (at: timeline seconds, or local: seconds from the clip's start). remove: "
				"true deletes the key there.",
				Schema::Object(ClipArgs({ { "param", Schema::String("Parameter id.") }, { "value", AnySchema("Number, bool or array.") },
					{ "at", Schema::Number("Timeline seconds.") }, { "local", Schema::Number("Seconds from the clip's start.") },
					{ "remove", Schema::Boolean("Delete the key at that time.") } })),
				[c](const Json& args)
				{
					ClipId id = NoClip;
					Edit(c,
						[&](EditProject&)
						{
							EditClip& clip = ShaderClipOf(c, args, id);
							const std::string param = ShaderParamId(LabStatus(c, clip.Shader->Shader), Text(args, "param"));
							const double local = args.Contains("local") ? Number(args, "local")
								: args.Contains("at")					? Number(args, "at") - clip.Start
																		: Number(args, "local");

							if (args["remove"].AsBool(false))
							{
								for (auto& [channel, track] : clip.Shader->Values)
								{
									if (channel == param || channel.rfind(param + ".", 0) == 0)
									{
										track.Remove(local);
									}
								}

								return;
							}

							KeyShaderValue(*clip.Shader, param, ShaderValueArg(args["value"]), local);
						});
					return ClipResult(SequenceOf(c, args), id);
				});

			// Asynchronous: they answer once the shader compiled or the frame was captured.
			server.Register({ prefix + "shader.write",
				"Saves a lab shader's Slang source and answers once it compiled: the status with errors (line, column, message) "
				"and params. A failed compile keeps the last good version drawing.",
				Schema::Object({ { "id", Schema::String("Shader id.") }, { "source", Schema::String("The whole Slang source.") } },
					{ "id", "source" }),
				{}, [c](const Json& args, std::function<void(Json)> reply, std::function<void(std::string)> fail)
				{
					try
					{
						const std::string id = Text(args, "id");
						LabOf(c).Write(id, args["source"].AsString());
						LabOf(c).WhenCompiled(id,
							[reply](const ShaderStatus& status)
							{
								reply(ToJson(status));
							});
					}
					catch (const std::exception& error)
					{
						fail(error.what());
					}
				} });
			server.Register({ prefix + "shader.preview",
				"Captures a frame of the edit at a timeline time with the shaders as they are now; returns the image's path.",
				Schema::Object({ { "at", Schema::Number("Timeline seconds (default: the playhead).") } }), {},
				[c](const Json& args, std::function<void(Json)> reply, std::function<void(std::string)> fail)
				{
					if (!c->Desc.Preview)
					{
						fail("this host does not capture previews");
						return;
					}

					const double at = args.Contains("at") ? args["at"].AsNumber() : std::numeric_limits<double>::quiet_NaN();
					c->Desc.Preview(at,
						[reply, fail](std::string path, std::string error)
						{
							if (!error.empty())
							{
								fail(std::move(error));
								return;
							}

							Json j = Json::MakeObject();
							j["path"] = std::move(path);
							reply(std::move(j));
						});
				} });
		}

	} // namespace

	std::string DescribeTimeline(const EditProject& project, const EditSequence& s)
	{
		std::ostringstream out;
		out << "sequence " << s.Id << " \"" << s.Name << "\" fps " << Fixed(s.Fps, 2) << " length " << Fixed(s.Length()) << "s";

		if (s.Grid.Bpm > 0.0)
		{
			out << " grid " << Fixed(s.Grid.Bpm, 2) << "bpm offset " << Fixed(s.Grid.Offset) << " " << s.Grid.BeatsPerBar << "/4";
		}

		out << "\n";

		// Top track first, as an editor shows them.
		for (auto t = s.Tracks.rbegin(); t != s.Tracks.rend(); ++t)
		{
			out << t->Id << " " << ToString(t->Kind);

			if (t->Muted)
			{
				out << " muted";
			}

			if (t->Solo)
			{
				out << " solo";
			}

			if (t->Locked)
			{
				out << " locked";
			}

			if (t->Kind == TrackKind::Audio && (t->Volume != 1.0f || t->Pan != 0.0f))
			{
				out << " vol " << Fixed(t->Volume, 2) << " pan " << Fixed(t->Pan, 2);
			}

			out << ":";

			for (const EditClip& clip : t->Clips)
			{
				out << "\n  #" << clip.Id << " " << Fixed(clip.Start) << "-" << Fixed(clip.End()) << " ";

				if (t->Kind == TrackKind::Adjustment)
				{
					out << "adjustment";
				}
				else if (clip.Camera)
				{
					out << "camera " << ListCameraLayerKeys(clip).size() << " keys";
				}
				else
				{
					out << clip.Source << " " << Fixed(clip.SourceLow()) << ".." << Fixed(clip.SourceHigh());
				}

				if (clip.Freeze)
				{
					out << " freeze";
				}
				else if (clip.Speed != 1.0)
				{
					out << " x" << Fixed(clip.Speed, 3);
				}

				if (!clip.Enabled)
				{
					out << " off";
				}

				if (clip.Enter.Kind != TransitionKind::Cut)
				{
					out << " in:" << ToString(clip.Enter.Kind) << "/" << Fixed(clip.Enter.Duration, 2);
				}

				if (!clip.Group.empty())
				{
					out << " group:" << clip.Group;
				}

				if (!clip.Name.empty())
				{
					out << " \"" << clip.Name << "\"";
				}

				if (!clip.Effects.Empty())
				{
					out << " fx:";
					bool first = true;

					for (const auto& [name, track] : clip.Effects.Floats)
					{
						out << (first ? "" : ",") << name;
						first = false;
					}

					for (const auto& [name, track] : clip.Effects.Colors)
					{
						out << (first ? "" : ",") << name;
						first = false;
					}
				}

				if (!clip.Project.Cameras.empty())
				{
					out << " cams:" << clip.Project.Cameras.size();
				}

				if (!clip.Project.TimeRemap.empty())
				{
					out << " remap";
				}

				if (t->Kind == TrackKind::Audio)
				{
					if (clip.Gain != 1.0f)
					{
						out << " gain " << Fixed(clip.Gain, 2);
					}

					if (clip.Muted)
					{
						out << " muted";
					}

					if (project.Analyses.contains(clip.Source))
					{
						const AudioAnalysis& a = project.Analyses.at(clip.Source);
						out << (a.HasRhythm ? " analysed " + Fixed(a.Bpm, 1) + "bpm" : " waveform");
					}
				}
			}

			for (const FxEvent& fx : t->Fx)
			{
				out << "\n  fx#" << fx.Id << " " << Fixed(fx.Time) << " " << ToJson(fx)["kind"].AsString();
			}

			out << "\n";
		}

		if (!s.Markers.empty())
		{
			out << "markers:";

			for (const EditMarker& m : s.Markers)
			{
				out << " " << Fixed(m.Time) << ":" << m.Kind;

				if (!m.Name.empty())
				{
					out << "(" << m.Name << ")";
				}
			}

			out << "\n";
		}

		return out.str();
	}

	void RegisterEditTools(Tooling::ToolServer& server, EditToolsDesc desc)
	{
		auto c = std::make_shared<EditToolContext>();
		c->Desc = std::move(desc);
		const std::string prefix = c->Desc.Prefix;
		// A change to the project re-validates its sequence (incrementally) and, when the issues
		// changed, the result says so in one short line.
		const auto add = [&server, prefix, c](
							 std::string name, std::string description, Json schema, std::function<Json(const Json&)> handler)
		{
			auto wrapped = [c, name, handler = std::move(handler)](const Json& args) -> Json
			{
				const std::uint64_t before = c->Desc.Project ? c->Desc.Project->GetRevision() : 0;

				// The tool's name labels the undo step its change makes.
				struct Label
				{
					EditProject* Project;

					~Label()
					{
						if (Project)
						{
							Project->SetNextLabel({});
						}
					}
				} label{ c->Desc.Project };

				if (c->Desc.Project)
				{
					c->Desc.Project->SetNextLabel(name);
				}

				Json result = handler(args);

				if (!c->Desc.Project || c->Desc.Project->GetRevision() == before || !result.IsObject())
				{
					return result;
				}

				const EditSequence* sequence =
					args.Contains("sequence") ? c->Desc.Project->FindSequence(args["sequence"].AsString()) : &c->Desc.Project->GetMain();

				if (!sequence)
				{
					return result;
				}

				const std::string summary = Validate(c, *sequence, false).Summary();
				std::string& last = c->LastSummary[sequence->Id];

				if (summary != last)
				{
					result["validation"] = summary;
					last = summary;
				}

				return result;
			};
			server.Register({ prefix + name, std::move(description), std::move(schema), std::move(wrapped) });
		};
		RegisterProjectTools(c, add);
		RegisterBinTools(c, add);
		RegisterTimelineTools(c, add);
		RegisterTrackTools(c, add);
		RegisterClipTools(c, add);
		RegisterMarkerTools(c, add);
		RegisterEffectTools(c, add);
		RegisterTextTools(c, add);
		RegisterObjectTools(c, add);
		RegisterCameraLayerTools(c, add);
		RegisterRecordedMarkerTools(c, add);
		RegisterLookTools(c, add);
		RegisterFxTools(c, add);
		RegisterAudioTools(c, add);
		RegisterPlaybackTools(c, add);
		RegisterShaderTools(c, add, server, prefix);
		RegisterAudioEffectTools(c, add);
		RegisterExportTools(c, add);
	}

} // namespace Swim::Replay

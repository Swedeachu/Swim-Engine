#include "Engine/Systems/Replay/EditTools.h"

#include "Engine/Systems/Replay/EditOps.h"
#include "Engine/Systems/Replay/EditValidation.h"
#include "Engine/Systems/Replay/ReplayToolsInternal.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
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

		EditValidation Validate(const Context& c, const EditSequence& sequence)
		{
			return c->Validator.Validate(ProjectOf(c), sequence, ValidateDesc(c));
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

			return j;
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

			if (clip.Enter.Kind != TransitionKind::Cut)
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
		}

		void RegisterBinTools(
			const Context& c, const std::function<void(std::string, std::string, Json, std::function<Json(const Json&)>)>& add)
		{
			add("bin.import",
				"Adds a recording, audio file (mp3, wav, ogg, flac), LUT or image to the bin, copied into the project's media folder. A "
				"recording's cached assets go into the project's asset store; keyOnly lists assets it holds only by key (repairable).",
				Schema::Object({ { "path", Schema::String("File to import.") },
								   { "kind", Schema::Enum({ "recording", "audio", "lut", "image" }, "Default from the extension.") },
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
			add("bin.list", "The bin's items (id, kind, name, path, duration) and whether each has an audio analysis.", Schema::Object(),
				[c](const Json&)
				{
					Json items = Json::MakeArray();

					for (const BinItem& item : ProjectOf(c).Bin)
					{
						Json j = Json::MakeObject();
						j["id"] = item.Id;
						j["kind"] = ToString(item.Kind);
						j["name"] = item.Name;
						j["path"] = item.Path;
						j["duration"] = item.Duration;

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
										if (clip.Source == id || clip.Lut == id)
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
					r["time"] = SnapTime(copy, time, args["tolerance"].AsNumber(0.1), playhead,
						static_cast<ClipId>(std::max<std::int64_t>(args["ignore"].AsInt(0), 0)));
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
			add("clip.split", "Razor: cuts a clip at a time (or every unlocked track with all). Returns the right parts.",
				Schema::Object(ClipArgs(
					{ { "at", Schema::Number("Cut time (default time).") }, { "all", Schema::Boolean("Every unlocked track.") } })),
				[c](const Json& args)
				{
					std::vector<ClipId> parts;
					Edit(c,
						[&](EditProject& project)
						{
							EditSequence& s = SequenceOf(c, args);
							const double at = args.Contains("at") ? Number(args, "at") : Number(args, "time");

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
								start = SnapTime(s, start, args["snap"].AsNumber(0.0), std::nullopt, id);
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
			add("clip.set", "Changes a clip's name, enabled, LUT, and audio gain (or gainDb), fades and mute.",
				Schema::Object(ClipArgs({ { "name", Schema::String("Name.") }, { "enabled", Schema::Boolean("Shown/heard.") },
					{ "lut", Schema::String("LUT bin id or path ('' clears).") }, { "gain", Schema::Number("Linear gain.") },
					{ "gainDb", Schema::Number("Gain in dB.") }, { "fadeIn", Schema::Number("Seconds.") },
					{ "fadeOut", Schema::Number("Seconds.") }, { "muted", Schema::Boolean("Muted.") } })),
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
					{ "preset", Schema::String("Preset (default impact_small).") } }),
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
							const auto events = FxPreset(args["preset"].AsString("impact_small"));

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
			auto wrapped = [c, handler = std::move(handler)](const Json& args) -> Json
			{
				const std::uint64_t before = c->Desc.Project ? c->Desc.Project->GetRevision() : 0;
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

				const std::string summary = Validate(c, *sequence).Summary();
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
		RegisterLookTools(c, add);
		RegisterFxTools(c, add);
		RegisterAudioTools(c, add);
		RegisterPlaybackTools(c, add);
	}

} // namespace Swim::Replay

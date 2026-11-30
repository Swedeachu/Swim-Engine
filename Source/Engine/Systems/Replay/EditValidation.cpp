#include "Engine/Systems/Replay/EditValidation.h"

#include "Engine/Systems/Replay/EditOps.h"
#include "Engine/Systems/Replay/EditPlayer.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <functional>
#include <sstream>
#include <tuple>

namespace Swim::Replay
{

	namespace
	{

		std::string Fixed(double value, int digits = 2)
		{
			char buffer[64];
			std::snprintf(buffer, sizeof(buffer), "%.*f", digits, value);
			return buffer;
		}

		std::int64_t FrameOf(double time, double fps)
		{
			return static_cast<std::int64_t>(std::floor(time * fps + 1.0e-6));
		}

		EditIssue MakeIssue(std::string check, EditSeverity severity, ClipId clip, double from, double to, double fps, std::string text)
		{
			EditIssue issue;
			issue.Check = std::move(check);
			issue.Severity = severity;
			issue.Clip = clip;
			issue.From = from;
			issue.To = std::max(to, from);
			issue.FirstFrame = FrameOf(from, fps);
			issue.LastFrame = std::max(issue.FirstFrame, FrameOf(issue.To, fps));
			issue.Text = std::move(text);
			return issue;
		}

		// A run of frames where one clip shows on top.
		struct VisibleRun
		{
			const EditClip* Clip = nullptr;
			std::int64_t First = 0;
			std::int64_t Last = 0;
		};

		std::vector<VisibleRun> VisibleRuns(const EditProject& project, const EditSequence& sequence, double fps)
		{
			std::vector<VisibleRun> runs;
			const auto count = static_cast<std::int64_t>(std::floor(sequence.Length() * fps));

			for (std::int64_t k = 0; k < count; ++k)
			{
				const EditHit hit = ResolveVideo(project, sequence, (static_cast<double>(k) + 0.5) / fps);

				if (!hit.Clip)
				{
					continue;
				}

				if (!runs.empty() && runs.back().Clip == hit.Clip && runs.back().Last + 1 == k)
				{
					runs.back().Last = k;
				}
				else
				{
					runs.push_back({ hit.Clip, k, k });
				}
			}

			return runs;
		}

		std::size_t Combine(std::size_t seed, std::size_t value)
		{
			return seed ^ (value + 0x9e3779b97f4a7c15ull + (seed << 6) + (seed >> 2));
		}

		NodeId SubjectOf(const EditClip& clip, const std::string& camera, const CameraLintDesc& desc)
		{
			if (desc.Subject)
			{
				return desc.Subject(clip, camera);
			}

			const auto it = clip.Project.Cameras.find(camera);

			if (camera.empty() || it == clip.Project.Cameras.end())
			{
				return NoNode;
			}

			for (const NodeId id : { it->second.RelativeTo, it->second.LookAtNode, it->second.OrbitNode, it->second.FocusNode })
			{
				if (id != NoNode)
				{
					return id;
				}
			}

			return NoNode;
		}

		// When the subject is out of play within window seconds past an edge (direction +1 after
		// the out-point, -1 before the in-point): the distance, or a negative value.
		double SubjectGoneNear(const EditClip& clip, double edge, int direction, double window, double fps, const CameraLintDesc& desc)
		{
			ReplayPlayer* player = desc.Player ? desc.Player(clip) : nullptr;

			if (!player)
			{
				return -1.0;
			}

			const std::string camera = clip.Project.ActiveCamera(edge).value_or("");
			const NodeId subject = SubjectOf(clip, camera, desc);

			if (subject == NoNode)
			{
				return -1.0;
			}

			const auto steps = static_cast<int>(std::ceil(window * fps));

			for (int j = 1; j <= steps; ++j)
			{
				const double source = edge + direction * j / fps;

				if (source < 0.0 || source > player->GetLength())
				{
					break;
				}

				const ReplayView view = player->Peek(source);
				const auto node = std::find_if(view.Nodes.begin(), view.Nodes.end(),
					[&](const NodeState& n)
					{
						return n.Id == subject;
					});
				const NodeState* state = node != view.Nodes.end() ? &*node : nullptr;
				const std::string problem = desc.SubjectState ? desc.SubjectState(clip, subject, state, source) : std::string();

				if (!state || !problem.empty())
				{
					return j / fps;
				}
			}

			return -1.0;
		}

		std::vector<EditIssue> CheckClip(
			const EditProject& project, const EditSequence& sequence, const VisibleRun& run, const EditValidateDesc& desc, double fps)
		{
			std::vector<EditIssue> issues;
			const EditClip& clip = *run.Clip;

			if (desc.Lint.Player)
			{
				CameraLintDesc lint = desc.Lint;
				lint.Fps = fps;
				lint.From = static_cast<double>(std::max<std::int64_t>(run.First - 2, 0)) / fps; // The cut from the clip before.
				lint.To = static_cast<double>(run.Last + 1) / fps;
				const CameraLintReport report = LintCameras(project, sequence, lint);

				for (const CameraShotLint& shot : report.Shots)
				{
					if (shot.Clip != clip.Id || shot.End <= static_cast<double>(run.First) / fps + 1.0e-9)
					{
						continue;
					}

					for (const CameraLintIssue& li : shot.Issues)
					{
						std::string check = li.Check;
						EditSeverity severity = EditSeverity::Warning;

						if (check == "subject_invalid" && li.Value <= 0.0f)
						{
							check = "pov_subject_gone";
						}

						if (check == "subject_invalid" || check == "pov_subject_gone" || check == "empty_world")
						{
							severity = EditSeverity::Error;
						}

						issues.push_back(MakeIssue(check, severity, clip.Id, li.From, li.To, fps, li.Detail));
					}
				}
			}

			// handles: footage beyond the in and out points.
			if (!clip.Source.empty() && !clip.Source.starts_with("seq:") && !clip.Freeze)
			{
				const BinItem* item = project.FindBin(clip.Source);

				if (item && item->Kind == BinKind::Recording)
				{
					const double length = SourceLength(project, clip);
					const double low = clip.SourceLow();
					const double high = clip.SourceHigh();
					const double start = static_cast<double>(run.First) / fps;
					const double end = static_cast<double>(run.Last + 1) / fps;
					const bool forward = clip.Speed >= 0.0;
					const double inEdge = forward ? low : high;
					const double outEdge = forward ? high : low;
					// Source room before the in-point and after the out-point.
					const double roomIn = forward ? low : length - high;
					const double roomOut = forward ? length - high : low;

					if (length > 0.0 && roomIn < desc.HandleSeconds - 1.0e-9)
					{
						issues.push_back(MakeIssue("handles", EditSeverity::Warning, clip.Id, start, start, fps,
							"in-point " + Fixed(roomIn) + " s from the recording's start (want " + Fixed(desc.HandleSeconds, 1) + " s)"));
					}

					if (length > 0.0 && roomOut < desc.HandleSeconds - 1.0e-9)
					{
						issues.push_back(MakeIssue("handles", EditSeverity::Warning, clip.Id, end - 1.0 / fps, end - 1.0 / fps, fps,
							"out-point " + Fixed(roomOut) + " s from the recording's end (want " + Fixed(desc.HandleSeconds, 1) + " s)"));
					}

					if (const double gone = SubjectGoneNear(clip, outEdge, forward ? 1 : -1, desc.HandleSeconds, fps, desc.Lint);
						gone >= 0.0)
					{
						issues.push_back(MakeIssue("handles", EditSeverity::Warning, clip.Id, end - 1.0 / fps, end - 1.0 / fps, fps,
							"the subject leaves play " + Fixed(gone) + " s after the out-point"));
					}

					if (const double gone = SubjectGoneNear(clip, inEdge, forward ? -1 : 1, desc.HandleSeconds, fps, desc.Lint);
						gone >= 0.0)
					{
						issues.push_back(MakeIssue("handles", EditSeverity::Warning, clip.Id, start, start, fps,
							"the subject was out of play " + Fixed(gone) + " s before the in-point"));
					}
				}
			}

			return issues;
		}

		void CheckDuplicates(const EditProject& project, const EditSequence& sequence, double fps, std::vector<EditIssue>& issues)
		{
			(void)project;

			// FX: the same event (all but its id) at the same time on a track.
			for (const EditTrack& track : sequence.Tracks)
			{
				std::map<std::string, int> seen;
				std::size_t doubles = 0;
				double first = 0.0;
				double last = 0.0;

				for (const FxEvent& fx : track.Fx)
				{
					Tooling::Json j = ToJson(fx);
					j["id"] = 0;
					j["time"] = std::round(fx.Time * 1.0e4) / 1.0e4;

					if (seen[j.Dump()]++ > 0)
					{
						first = doubles == 0 ? fx.Time : std::min(first, fx.Time);
						last = std::max(last, fx.Time);
						++doubles;
					}
				}

				if (doubles > 0)
				{
					issues.push_back(MakeIssue("duplicate_events", EditSeverity::Error, NoClip, first, last, fps,
						std::to_string(doubles) + " duplicate FX on " + track.Id + " (same event at the same time)"));
				}

				// Adjustment clips: the same effects over the same range on two tracks.
				if (track.Kind != TrackKind::Adjustment)
				{
					continue;
				}

				for (const EditTrack& other : sequence.Tracks)
				{
					if (&other == &track)
					{
						break; // Each pair once.
					}

					if (other.Kind != TrackKind::Adjustment)
					{
						continue;
					}

					for (const EditClip& a : track.Clips)
					{
						for (const EditClip& b : other.Clips)
						{
							Tooling::Json ja = ClipToJson(a, TrackKind::Adjustment);
							Tooling::Json jb = ClipToJson(b, TrackKind::Adjustment);
							ja["id"] = 0;
							jb["id"] = 0;

							if (ja == jb)
							{
								issues.push_back(MakeIssue("duplicate_events", EditSeverity::Error, a.Id, a.Start, a.End() - 1.0 / fps, fps,
									"same effects as clip " + std::to_string(b.Id) + " on " + other.Id));
							}
						}
					}
				}
			}

			// Markers: the same name and kind at the same time.
			std::map<std::string, int> seen;
			std::size_t doubles = 0;
			double first = 0.0;
			double last = 0.0;

			for (const EditMarker& m : sequence.Markers)
			{
				if (seen[Fixed(m.Time, 4) + "|" + m.Kind + "|" + m.Name]++ > 0)
				{
					first = doubles == 0 ? m.Time : std::min(first, m.Time);
					last = std::max(last, m.Time);
					++doubles;
				}
			}

			if (doubles > 0)
			{
				issues.push_back(MakeIssue("duplicate_events", EditSeverity::Warning, NoClip, first, last, fps,
					std::to_string(doubles) + " duplicate markers (same name and kind at the same time)"));
			}
		}

		void CheckFx(const EditProject& project, const EditSequence& sequence, double fps, std::vector<EditIssue>& issues)
		{
			const double length = sequence.Length();

			for (const EditTrack& track : sequence.Tracks)
			{
				for (const FxEvent& fx : track.Fx)
				{
					std::string why;

					if (fx.Time < 0.0 || fx.Time >= length)
					{
						why = "after the end of the sequence";
					}
					else if (fx.Clock == FxClock::Scene)
					{
						const EditHit hit = ResolveVideo(project, sequence, fx.Time);
						const double step = std::clamp(fx.Duration, 1.0 / fps, 0.25);
						const EditHit later = ResolveVideo(project, sequence, std::min(fx.Time + step, std::max(length - 1.0e-6, 0.0)));

						if (!hit.Clip)
						{
							why = "no clip under it, so its scene clock never runs";
						}
						else if (hit.Clip->Freeze)
						{
							why = "on a freeze frame: scene time stands still";
						}
						else if (later.Clip == hit.Clip)
						{
							const double r0 = hit.Clip->Project.ToRecordingTime(hit.Source);
							const double r1 = hit.Clip->Project.ToRecordingTime(later.Source);
							const BinItem* item = project.FindBin(hit.Clip->Source);

							if (std::abs(r1 - r0) < 1.0e-4)
							{
								why = "the time remap holds still there: scene time never advances";
							}
							else if (item && item->Duration > 0.0 && std::min(r0, r1) >= item->Duration)
							{
								why = "past the end of the recording under it";
							}
						}
					}

					if (!why.empty())
					{
						issues.push_back(MakeIssue("fx_unreachable", EditSeverity::Error, NoClip, fx.Time, fx.Time, fps,
							"fx#" + std::to_string(fx.Id) + " on " + track.Id + ": " + why));
					}
				}
			}
		}

	} // namespace

	const char* ToString(EditSeverity severity)
	{
		return severity == EditSeverity::Error ? "error" : "warning";
	}

	std::string EditIssue::Format() const
	{
		std::ostringstream out;
		out << "frames " << FirstFrame;

		if (LastFrame != FirstFrame)
		{
			out << "-" << LastFrame;
		}

		out << " (t " << Fixed(From);

		if (To > From + 1.0e-9)
		{
			out << "-" << Fixed(To);
		}

		out << "), " << (Clip == NoClip ? std::string("sequence") : "clip " + std::to_string(Clip)) << ": " << Check << ": " << Text;
		return out.str();
	}

	std::size_t EditValidation::Errors() const
	{
		return static_cast<std::size_t>(std::count_if(Issues.begin(), Issues.end(),
			[](const EditIssue& i)
			{
				return i.Severity == EditSeverity::Error;
			}));
	}

	const EditIssue* EditValidation::Worst() const
	{
		for (const EditIssue& issue : Issues)
		{
			if (issue.Severity == EditSeverity::Error)
			{
				return &issue;
			}
		}

		return Issues.empty() ? nullptr : &Issues.front();
	}

	std::string EditValidation::Summary() const
	{
		const EditIssue* worst = Worst();

		if (!worst)
		{
			return "issues: 0";
		}

		std::string text = "issues: " + std::to_string(Issues.size());
		const std::size_t errors = Errors();

		if (errors > 0)
		{
			text += " (" + std::to_string(errors) + (errors == 1 ? " error" : " errors") + ")";
		}

		text += " (worst: " + std::string(ToString(worst->Severity)) + " " + worst->Check + " at t " + Fixed(worst->From) +
			(worst->Clip == NoClip ? std::string() : ", clip " + std::to_string(worst->Clip)) + ")";
		return text;
	}

	std::string EditValidation::Format() const
	{
		std::string text = Summary() + "\n";

		for (const EditIssue& issue : Issues)
		{
			text += "  " + std::string(ToString(issue.Severity)) + " " + issue.Format() + "\n";
		}

		return text;
	}

	std::vector<EditIssue> CoalesceIssues(std::vector<EditIssue> issues)
	{
		std::stable_sort(issues.begin(), issues.end(),
			[](const EditIssue& a, const EditIssue& b)
			{
				return std::tie(a.Check, a.Clip, a.FirstFrame) < std::tie(b.Check, b.Clip, b.FirstFrame);
			});
		std::vector<EditIssue> merged;

		for (EditIssue& issue : issues)
		{
			if (!merged.empty())
			{
				EditIssue& last = merged.back();

				if (last.Check == issue.Check && last.Clip == issue.Clip && issue.FirstFrame <= last.LastFrame + 1)
				{
					last.LastFrame = std::max(last.LastFrame, issue.LastFrame);
					last.To = std::max(last.To, issue.To);
					last.Severity = std::max(last.Severity, issue.Severity);
					continue;
				}
			}

			merged.push_back(std::move(issue));
		}

		std::stable_sort(merged.begin(), merged.end(),
			[](const EditIssue& a, const EditIssue& b)
			{
				if (a.Severity != b.Severity)
				{
					return a.Severity > b.Severity;
				}

				return a.From < b.From;
			});
		return merged;
	}

	EditValidation EditValidator::Validate(const EditProject& project, const EditSequence& sequence, const EditValidateDesc& desc)
	{
		EditValidation result;
		const double fps = std::clamp(desc.Lint.Fps > 0.0 ? desc.Lint.Fps : (sequence.Fps > 0.0 ? sequence.Fps : 30.0), 1.0, 240.0);
		result.Fps = fps;
		rechecked = 0;
		std::vector<EditIssue> issues;
		std::map<std::pair<ClipId, std::int64_t>, Cached> kept;
		const std::vector<VisibleRun> runs = VisibleRuns(project, sequence, fps);
		const std::hash<std::string> hash;

		for (std::size_t r = 0; r < runs.size(); ++r)
		{
			const VisibleRun& run = runs[r];
			const EditClip* previous = r > 0 && runs[r - 1].Last + 1 == run.First ? runs[r - 1].Clip : nullptr;
			std::size_t key = hash(ClipToJson(*run.Clip, TrackKind::Video).Dump());
			key = Combine(key, static_cast<std::size_t>(run.First));
			key = Combine(key, static_cast<std::size_t>(run.Last));
			key = Combine(key, previous ? hash(ClipToJson(*previous, TrackKind::Video).Dump()) : 0);
			key = Combine(key, static_cast<std::size_t>(fps * 1000.0));
			key = Combine(key, desc.Lint.Player ? 1 : 0);
			const std::pair<ClipId, std::int64_t> id{ run.Clip->Id, run.First };
			const auto found = clips.find(id);

			if (found != clips.end() && found->second.Key == key)
			{
				kept[id] = std::move(found->second);
			}
			else
			{
				kept[id] = { key, CheckClip(project, sequence, run, desc, fps) };
				++rechecked;
			}

			issues.insert(issues.end(), kept[id].Issues.begin(), kept[id].Issues.end());
		}

		clips = std::move(kept);
		CheckDuplicates(project, sequence, fps, issues);
		CheckFx(project, sequence, fps, issues);
		result.Issues = CoalesceIssues(std::move(issues));
		return result;
	}

	EditValidation ValidateEdit(const EditProject& project, const EditSequence& sequence, const EditValidateDesc& desc)
	{
		EditValidator validator;
		return validator.Validate(project, sequence, desc);
	}

} // namespace Swim::Replay

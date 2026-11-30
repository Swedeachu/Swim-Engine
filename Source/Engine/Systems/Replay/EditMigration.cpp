#include "Engine/Systems/Replay/EditMigration.h"

#include "Engine/Systems/Replay/EditOps.h"

#include <algorithm>
#include <cmath>
#include <map>

namespace Swim::Replay
{

	namespace
	{

		std::filesystem::path Resolve(const SequenceImportDesc& desc, const std::string& path)
		{
			const std::filesystem::path p(path);
			return p.is_relative() && !desc.Root.empty() ? desc.Root / p : p;
		}

		// A bin item for a file, imported once per path; empty (and a warning) when it fails.
		std::string BinFor(EditProject& project, const SequenceImportDesc& desc, std::map<std::string, std::string>& imported,
			const std::string& path, BinKind kind, double duration, std::vector<std::string>& warnings)
		{
			const std::filesystem::path file = Resolve(desc, path);
			const std::string key = file.lexically_normal().generic_string();

			if (const auto it = imported.find(key); it != imported.end())
			{
				return it->second;
			}

			std::string id;

			try
			{
				id = ImportMedia(project, file, kind, kind == BinKind::Recording ? desc.Store : nullptr, duration, desc.Copy).Id;
			}
			catch (const EditError& e)
			{
				warnings.push_back(std::string(e.what()) + " (skipped)");
			}

			imported[key] = id;
			return id;
		}

		// An audio track with this pan whose clips leave [start, end) free; a new one otherwise.
		EditTrack& AudioTrackFor(EditSequence& sequence, float pan, double start, double end)
		{
			for (EditTrack& track : sequence.Tracks)
			{
				if (track.Kind != TrackKind::Audio || track.Pan != pan)
				{
					continue;
				}

				const bool free = std::none_of(track.Clips.begin(), track.Clips.end(),
					[&](const EditClip& clip)
					{
						return clip.Start < end - 1.0e-9 && start < clip.End() - 1.0e-9;
					});

				if (free)
				{
					return track;
				}
			}

			// A1 still empty and centred: give it this pan rather than adding a track.
			for (EditTrack& track : sequence.Tracks)
			{
				if (track.Kind == TrackKind::Audio && track.Clips.empty())
				{
					track.Pan = pan;
					return track;
				}
			}

			EditTrack& track = *sequence.FindTrack(AddTrack(sequence, TrackKind::Audio));
			track.Pan = pan;
			return track;
		}

		EditTrack& TrackOfKind(EditSequence& sequence, TrackKind kind)
		{
			for (EditTrack& track : sequence.Tracks)
			{
				if (track.Kind == kind)
				{
					return track;
				}
			}

			return *sequence.FindTrack(AddTrack(sequence, kind));
		}

	} // namespace

	SequenceImportReport ImportSequence(EditProject& project, const ReplaySequence& sequence, const SequenceImportDesc& desc)
	{
		SequenceImportReport report;

		ApplyEdit(project,
			[&](EditProject&)
			{
				EditSequence& main = project.GetMain();

				for (const EditTrack& track : main.Tracks)
				{
					if (!track.Clips.empty() || !track.Fx.empty())
					{
						throw EditError("the main sequence is not empty");
					}
				}

				std::map<std::string, std::string> imported;

				// Items: lay them out as the old player did (crossfades overlap the previous item),
				// then place them back to back. A clip's crossfade runs after its start, the clip
				// before continuing under it, so the previous clip ends where the next begins.
				std::vector<EditClip> clips;
				std::vector<double> lengths;
				std::vector<std::size_t> placed; // Index of each item's clip, or npos.

				for (const SequenceItem& item : sequence.Items)
				{
					const std::string source = BinFor(project, desc, imported, item.Recording, BinKind::Recording, 0.0, report.Warnings);
					EditClip clip;
					clip.Name = item.Name;
					clip.Source = source;
					clip.Enter = item.Enter;

					if (!item.Project.empty())
					{
						std::string error;

						if (!clip.Project.Load(Resolve(desc, item.Project), &error))
						{
							report.Warnings.push_back("item '" + item.Name + "': project " + item.Project + " not loaded (" + error + ")");
							clip.Project = {};
						}
					}

					lengths.push_back(source.empty() ? 0.0 : SourceLength(project, clip));
					placed.push_back(source.empty() ? std::string::npos : clips.size());

					if (!source.empty())
					{
						clips.push_back(std::move(clip));
					}
				}

				const std::vector<SequenceSpan> spans = sequence.Layout(lengths);
				EditTrack& video = TrackOfKind(main, TrackKind::Video);
				double length = 0.0;

				for (std::size_t i = 0; i < sequence.Items.size(); ++i)
				{
					if (placed[i] == std::string::npos || spans[i].End <= spans[i].Start)
					{
						continue;
					}

					EditClip clip = std::move(clips[placed[i]]);
					clip.Id = project.NewClipId();
					clip.Start = spans[i].Start;
					clip.Duration = spans[i].End - spans[i].Start;
					clip.SourceIn = spans[i].In;

					if (!video.Clips.empty() && video.Clips.back().End() > clip.Start)
					{
						EditClip& previous = video.Clips.back();
						previous.Duration = std::max(clip.Start - previous.Start, 0.0);
					}

					if (video.Clips.empty() && clip.Enter.Kind == TransitionKind::Crossfade)
					{
						clip.Enter = {}; // Nothing to cross from.
					}

					length = std::max(length, clip.End());
					video.Clips.push_back(std::move(clip));
					++report.Items;
				}

				std::erase_if(video.Clips,
					[](const EditClip& clip)
					{
						return clip.Duration <= 1.0e-9;
					});

				// Audio.
				for (const AudioClip& audio : sequence.Audio)
				{
					double fileLength = 0.0;

					if (desc.ProbeAudio)
					{
						const auto file = Resolve(desc, audio.Path);
						std::error_code ec;
						fileLength = std::filesystem::is_regular_file(file, ec) ? desc.ProbeAudio(file) : 0.0;
					}

					const std::string source = BinFor(project, desc, imported, audio.Path, BinKind::Audio, fileLength, report.Warnings);

					if (source.empty())
					{
						continue;
					}

					const double known = project.FindBin(source)->Duration;
					double duration = audio.Length;

					if (duration < 0.0)
					{
						if (known > 0.0)
						{
							duration = known - audio.FileOffset;
						}
						else
						{
							duration = length - audio.Start;
							report.Warnings.push_back("audio '" + audio.Path + "': length unknown, kept to the end of the sequence");
						}
					}

					if (!(duration > 1.0e-9) || !std::isfinite(duration))
					{
						report.Warnings.push_back("audio '" + audio.Path + "': nothing to place (skipped)");
						continue;
					}

					EditClip clip;
					clip.Id = project.NewClipId();
					clip.Name = audio.Name;
					clip.Source = source;
					clip.Start = std::max(audio.Start, 0.0);
					clip.SourceIn = std::max(audio.FileOffset, 0.0);
					clip.Duration = duration;
					clip.Gain = audio.Gain;
					clip.FadeIn = std::clamp(audio.FadeIn, 0.0, duration);
					clip.FadeOut = std::clamp(audio.FadeOut, 0.0, duration);
					clip.Muted = audio.Muted;
					EditTrack& track = AudioTrackFor(main, audio.Pan, clip.Start, clip.End());
					track.Clips.push_back(std::move(clip));
					track.Sort();
					length = std::max(length, audio.Start + duration);
					++report.Audio;
				}

				// Effects and LUT: one adjustment clip whose source seconds are sequence seconds.
				if ((!sequence.Effects.Empty() || !sequence.Lut.empty()) && length > 0.0)
				{
					EditClip clip;
					clip.Id = project.NewClipId();
					clip.Name = "Sequence effects";
					clip.Duration = length;
					clip.Effects = sequence.Effects;

					if (!sequence.Lut.empty())
					{
						clip.Lut = BinFor(project, desc, imported, sequence.Lut, BinKind::Lut, 0.0, report.Warnings);

						if (clip.Lut.empty())
						{
							clip.Lut = Resolve(desc, sequence.Lut).generic_string(); // Kept as a path.
						}
					}

					TrackOfKind(main, TrackKind::Adjustment).Clips.push_back(std::move(clip));
				}

				// FX: already at sequence times.
				if (!sequence.Fx.empty())
				{
					EditTrack& fx = TrackOfKind(main, TrackKind::Fx);
					fx.Fx = sequence.Fx;
					std::stable_sort(fx.Fx.begin(), fx.Fx.end(),
						[](const FxEvent& a, const FxEvent& b)
						{
							return a.Time < b.Time;
						});
				}

				const auto problems = ValidateSequence(main);

				if (!problems.empty())
				{
					throw EditError("imported sequence is invalid: " + problems.front());
				}
			});

		return report;
	}

} // namespace Swim::Replay

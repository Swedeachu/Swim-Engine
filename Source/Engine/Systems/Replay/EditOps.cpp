#include "Engine/Systems/Replay/EditOps.h"

#include "Engine/Systems/Replay/ReplayAudio.h"
#include "Engine/Systems/Replay/ReplayFile.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <map>
#include <set>

namespace Swim::Replay
{

	namespace
	{

		constexpr double Epsilon = 1.0e-6;
		constexpr double MinDuration = 1.0e-3;
		constexpr double Unbounded = std::numeric_limits<double>::infinity();

		void RequireFinite(double value, const char* what)
		{
			if (!std::isfinite(value))
			{
				throw EditError(std::string(what) + " must be finite");
			}
		}

		EditClip& RequireClip(EditSequence& sequence, ClipId id, EditTrack*& track)
		{
			EditClip* clip = sequence.FindClip(id, &track);

			if (!clip)
			{
				throw EditError("no clip " + std::to_string(id));
			}

			if (track->Locked)
			{
				throw EditError("track " + track->Id + " is locked");
			}

			return *clip;
		}

		EditTrack& RequireTrack(EditSequence& sequence, std::string_view id)
		{
			EditTrack* track = sequence.FindTrack(id);

			if (!track)
			{
				throw EditError("no track '" + std::string(id) + "'");
			}

			if (track->Locked)
			{
				throw EditError("track " + track->Id + " is locked");
			}

			return *track;
		}

		// Timeline seconds the in edge can move earlier / the out edge later before the
		// source runs out.
		double RoomBefore(const EditProject& project, const EditClip& clip)
		{
			if (clip.Freeze || clip.Source.empty())
			{
				return Unbounded;
			}

			const double length = SourceLength(project, clip);

			if (clip.Speed > 0.0)
			{
				return std::max(clip.SourceIn, 0.0) / clip.Speed;
			}

			return length > 0.0 ? std::max(length - clip.SourceIn, 0.0) / -clip.Speed : Unbounded;
		}

		double RoomAfter(const EditProject& project, const EditClip& clip)
		{
			if (clip.Freeze || clip.Source.empty())
			{
				return Unbounded;
			}

			const double length = SourceLength(project, clip);
			const double end = clip.SourceIn + clip.Duration * clip.Speed;

			if (clip.Speed > 0.0)
			{
				return length > 0.0 ? std::max(length - end, 0.0) / clip.Speed : Unbounded;
			}

			return std::max(end, 0.0) / -clip.Speed;
		}

		const EditClip* Previous(const EditTrack& track, const EditClip& clip)
		{
			const EditClip* best = nullptr;

			for (const EditClip& c : track.Clips)
			{
				if (c.Id != clip.Id && c.Start < clip.Start - Epsilon && (!best || c.Start > best->Start))
				{
					best = &c;
				}
			}

			return best;
		}

		const EditClip* Next(const EditTrack& track, const EditClip& clip)
		{
			const EditClip* best = nullptr;

			for (const EditClip& c : track.Clips)
			{
				if (c.Id != clip.Id && c.Start > clip.Start + Epsilon && (!best || c.Start < best->Start))
				{
					best = &c;
				}
			}

			return best;
		}

		void ShiftAfter(EditTrack& track, double time, double delta, ClipId except = NoClip)
		{
			if (delta == 0.0)
			{
				return;
			}

			for (EditClip& c : track.Clips)
			{
				if (c.Id != except && c.Start >= time - Epsilon)
				{
					c.Start = std::max(0.0, c.Start + delta);
				}
			}

			for (FxEvent& fx : track.Fx)
			{
				if (fx.Time >= time - Epsilon)
				{
					fx.Time = std::max(0.0, fx.Time + delta);
				}
			}

			track.Sort();
		}

		void Place(EditTrack& track, EditClip clip)
		{
			track.Clips.push_back(std::move(clip));
			track.Sort();
		}

		bool Accepts(const EditProject& project, const EditTrack& track, const EditClip& clip)
		{
			if (clip.Source.empty())
			{
				return track.Kind == TrackKind::Adjustment;
			}

			if (clip.Source.starts_with("seq:"))
			{
				return track.Kind == TrackKind::Video;
			}

			const BinItem* item = project.FindBin(clip.Source);
			return item &&
				((item->Kind == BinKind::Recording && track.Kind == TrackKind::Video) ||
					(item->Kind == BinKind::Audio && track.Kind == TrackKind::Audio));
		}

		EditClip RightPart(EditProject& project, const EditClip& clip, double time)
		{
			EditClip right = clip;
			right.Id = project.NewClipId();
			right.Start = time;
			right.Duration = clip.End() - time;
			right.SourceIn = clip.SourceAt(time);
			right.Enter = {};
			right.FadeIn = 0.0;
			return right;
		}

		std::string NextTrackId(const EditSequence& sequence, TrackKind kind)
		{
			const char letter = kind == TrackKind::Video ? 'V' : kind == TrackKind::Audio ? 'A' : kind == TrackKind::Adjustment ? 'X' : 'F';

			for (int n = 1;; ++n)
			{
				const std::string id = std::string(1, letter) + std::to_string(n);

				if (!sequence.FindTrack(id))
				{
					return id;
				}
			}
		}

	} // namespace

	void ApplyEdit(EditProject& project, const std::function<void(EditProject&)>& change)
	{
		project.Checkpoint();

		try
		{
			change(project);
		}
		catch (...)
		{
			project.Revert();
			throw;
		}

		project.Touch();
	}

	double SourceLength(const EditProject& project, const EditClip& clip)
	{
		if (clip.Source.empty())
		{
			return 0.0;
		}

		if (clip.Source.starts_with("seq:"))
		{
			const EditSequence* nested = project.FindSequence(std::string_view(clip.Source).substr(4));
			return nested ? nested->Length() : 0.0;
		}

		const BinItem* item = project.FindBin(clip.Source);

		if (!item || item->Duration <= 0.0)
		{
			return 0.0;
		}

		const auto& remap = clip.Project.TimeRemap;

		if (item->Kind == BinKind::Recording && !remap.empty())
		{
			// Past the last anchor the remap runs at real time.
			return std::max(0.0, remap.back().first + (item->Duration - remap.back().second));
		}

		return item->Duration;
	}

	ImportReport ImportMedia(
		EditProject& project, const std::filesystem::path& file, BinKind kind, ReplayAssetStore* store, double duration, bool copy)
	{
		ImportReport report;
		std::error_code ec;

		if (!std::filesystem::is_regular_file(file, ec))
		{
			throw EditError("no file " + file.string());
		}

		std::string path = file.string();

		if (copy && !project.GetFolder().empty())
		{
			std::filesystem::create_directories(project.MediaFolder(), ec);
			std::filesystem::path target = project.MediaFolder() / file.filename();

			// Another file of the same name gets a numbered name; the same file is reused.
			for (int n = 2; std::filesystem::exists(target) && !std::filesystem::equivalent(target, file, ec); ++n)
			{
				if (std::filesystem::file_size(target, ec) == std::filesystem::file_size(file, ec))
				{
					break;
				}

				target = project.MediaFolder() / (file.stem().string() + "-" + std::to_string(n) + file.extension().string());
			}

			if (!std::filesystem::exists(target))
			{
				std::filesystem::copy_file(file, target, ec);

				if (ec)
				{
					throw EditError("cannot copy " + file.string() + ": " + ec.message());
				}
			}

			path = std::filesystem::relative(target, project.GetFolder(), ec).generic_string();
		}

		if (kind == BinKind::Recording)
		{
			ReplayReader reader;
			std::string error;

			if (!reader.Open(project.Resolve(path), &error))
			{
				throw EditError("not a recording: " + error);
			}

			duration = duration > 0.0 ? duration : reader.GetDuration();

			if (store)
			{
				report.Assets = store->ImportRecording(project.Resolve(path));
				store->Save();
			}
		}

		BinItem item;
		item.Id = project.NewId(kind == BinKind::Recording ? "rec" : kind == BinKind::Audio ? "aud" : kind == BinKind::Lut ? "lut" : "img");
		item.Kind = kind;
		item.Name = file.stem().string();
		item.Path = path;
		item.Duration = std::max(duration, 0.0);
		project.Bin.push_back(item);
		report.Id = item.Id;
		return report;
	}

	ClipId InsertClip(EditProject& project, EditSequence& sequence, std::string_view trackId, const std::string& source, double sourceIn,
		double sourceOut, double at, bool insert, bool allTracks)
	{
		RequireFinite(sourceIn, "sourceIn");
		RequireFinite(at, "time");
		EditTrack& track = RequireTrack(sequence, trackId);
		EditClip clip;
		clip.Id = project.NewClipId();
		clip.Source = source;
		clip.Start = std::max(at, 0.0);
		clip.SourceIn = std::max(sourceIn, 0.0);

		if (!Accepts(project, track, clip))
		{
			throw EditError("track " + track.Id + " (" + ToString(track.Kind) + ") cannot take source '" + source + "'");
		}

		const double length = SourceLength(project, clip);

		if (!(sourceOut > clip.SourceIn))
		{
			if (length <= 0.0)
			{
				throw EditError("give sourceOut: the source length is unknown");
			}

			sourceOut = length;
		}

		if (length > 0.0)
		{
			sourceOut = std::min(sourceOut, length);
		}

		clip.Duration = sourceOut - clip.SourceIn;

		if (clip.Duration < MinDuration)
		{
			throw EditError("the source range is empty");
		}

		if (const BinItem* item = project.FindBin(source))
		{
			clip.Name = item->Name;
		}
		else if (source.starts_with("seq:"))
		{
			clip.Name = source.substr(4);
		}

		if (insert)
		{
			for (EditTrack& t : sequence.Tracks)
			{
				if (&t != &track && (!allTracks || t.Locked))
				{
					continue;
				}

				if (const EditClip* spanning = t.At(clip.Start); spanning && spanning->Start < clip.Start - Epsilon)
				{
					SplitClip(project, sequence, spanning->Id, clip.Start);
				}

				ShiftAfter(t, clip.Start, clip.Duration);
			}
		}
		else
		{
			ClearRange(project, track, clip.Start, clip.End());
		}

		const ClipId id = clip.Id;
		Place(track, std::move(clip));
		return id;
	}

	ClipId AddAdjustmentClip(EditProject& project, EditSequence& sequence, std::string_view trackId, double at, double duration)
	{
		RequireFinite(at, "time");
		RequireFinite(duration, "duration");
		EditTrack& track = RequireTrack(sequence, trackId);

		if (track.Kind != TrackKind::Adjustment || duration < MinDuration)
		{
			throw EditError("adjustment clips go on adjustment tracks with a positive duration");
		}

		EditClip clip;
		clip.Id = project.NewClipId();
		clip.Name = "Adjustment";
		clip.Start = std::max(at, 0.0);
		clip.Duration = duration;
		ClearRange(project, track, clip.Start, clip.End());
		const ClipId id = clip.Id;
		Place(track, std::move(clip));
		return id;
	}

	ClipId SplitClip(EditProject& project, EditSequence& sequence, ClipId id, double time)
	{
		RequireFinite(time, "time");
		EditTrack* track = nullptr;
		EditClip& clip = RequireClip(sequence, id, track);

		if (!(time > clip.Start + MinDuration && time < clip.End() - MinDuration))
		{
			throw EditError("the cut must be inside the clip");
		}

		EditClip right = RightPart(project, clip, time);
		clip.Duration = time - clip.Start;
		clip.FadeOut = 0.0;
		const ClipId rightId = right.Id;
		Place(*track, std::move(right));
		return rightId;
	}

	std::vector<ClipId> SplitAt(EditProject& project, EditSequence& sequence, double time)
	{
		std::vector<ClipId> made;
		std::vector<ClipId> cut;

		for (const EditTrack& track : sequence.Tracks)
		{
			if (const EditClip* clip = track.Locked ? nullptr : track.At(time);
				clip && time > clip->Start + MinDuration && time < clip->End() - MinDuration)
			{
				cut.push_back(clip->Id);
			}
		}

		for (const ClipId id : cut)
		{
			made.push_back(SplitClip(project, sequence, id, time));
		}

		if (made.empty())
		{
			throw EditError("no clip to cut at that time");
		}

		return made;
	}

	void TrimClip(EditProject& project, EditSequence& sequence, ClipId id, ClipEdge edge, double time, bool ripple)
	{
		RequireFinite(time, "time");
		EditTrack* track = nullptr;
		EditClip& clip = RequireClip(sequence, id, track);
		const EditClip* prev = Previous(*track, clip);
		const EditClip* next = Next(*track, clip);

		if (edge == ClipEdge::Out)
		{
			double duration = std::max(time - clip.Start, MinDuration);
			duration = std::min(duration, clip.Duration + RoomAfter(project, clip));

			if (!ripple && next)
			{
				duration = std::min(duration, next->Start - clip.Start);
			}

			const double delta = duration - clip.Duration;
			const double oldEnd = clip.End();
			clip.Duration = duration;

			if (ripple)
			{
				ShiftAfter(*track, oldEnd, delta, clip.Id);
			}

			return;
		}

		// In edge: delta > 0 shortens the clip from the front.
		double delta = time - clip.Start;
		delta = std::min(delta, clip.Duration - MinDuration);
		delta = std::max(delta, -RoomBefore(project, clip));

		if (!ripple)
		{
			delta = std::max(delta, (prev ? prev->End() : 0.0) - clip.Start);
		}

		const double oldEnd = clip.End();

		if (!clip.Freeze)
		{
			clip.SourceIn += delta * clip.Speed;
		}

		clip.Duration -= delta;

		if (ripple)
		{
			// The start stays; everything after closes up (or opens) by the change.
			ShiftAfter(*track, oldEnd, -delta, clip.Id);
		}
		else
		{
			clip.Start += delta;
			track->Sort();
		}
	}

	void MoveClip(EditProject& project, EditSequence& sequence, ClipId id, double start, std::string_view trackId)
	{
		RequireFinite(start, "start");
		EditTrack* from = nullptr;
		EditClip& clip = RequireClip(sequence, id, from);
		EditTrack& to = trackId.empty() ? *from : RequireTrack(sequence, trackId);

		if (to.Kind != from->Kind)
		{
			throw EditError("clips move between tracks of the same kind");
		}

		// The clip and its group, removed first, then placed (overwriting) at the new times.
		struct Member
		{
			EditTrack* Track;
			EditClip Clip;
		};

		std::vector<Member> members;
		double delta = start - clip.Start;
		const std::string group = clip.Group;

		for (EditTrack& t : sequence.Tracks)
		{
			for (const EditClip& c : t.Clips)
			{
				if (c.Id == id || (!group.empty() && c.Group == group))
				{
					if (t.Locked)
					{
						throw EditError("track " + t.Id + " is locked");
					}

					members.push_back({ c.Id == id ? &to : &t, c });
				}
			}
		}

		for (const Member& m : members)
		{
			delta = std::max(delta, -m.Clip.Start); // Nothing before 0.
		}

		for (const Member& m : members)
		{
			for (EditTrack& t : sequence.Tracks)
			{
				std::erase_if(t.Clips,
					[&](const EditClip& c)
					{
						return c.Id == m.Clip.Id;
					});
			}
		}

		for (Member& m : members)
		{
			m.Clip.Start += delta;
			ClearRange(project, *m.Track, m.Clip.Start, m.Clip.End());
			Place(*m.Track, m.Clip);
		}
	}

	double SnapTime(const EditSequence& sequence, double time, double tolerance, std::optional<double> playhead, ClipId ignore)
	{
		std::vector<double> targets{ 0.0 };

		if (playhead)
		{
			targets.push_back(*playhead);
		}

		for (const EditTrack& track : sequence.Tracks)
		{
			for (const EditClip& c : track.Clips)
			{
				if (c.Id != ignore)
				{
					targets.push_back(c.Start);
					targets.push_back(c.End());
				}
			}
		}

		for (const EditMarker& m : sequence.Markers)
		{
			targets.push_back(m.Time);
		}

		for (const double beat : sequence.Grid.Beats(time - tolerance, time + tolerance))
		{
			targets.push_back(beat);
		}

		return Snap(time, targets, tolerance);
	}

	std::vector<ClipboardClip> CopyClips(const EditSequence& sequence, const std::vector<ClipId>& clips)
	{
		std::vector<ClipboardClip> out;

		for (const ClipId id : clips)
		{
			const EditTrack* track = nullptr;
			const EditClip* clip = sequence.FindClip(id, &track);

			if (!clip)
			{
				throw EditError("no clip " + std::to_string(id));
			}

			out.push_back({ track->Id, *clip });
		}

		std::stable_sort(out.begin(), out.end(),
			[](const ClipboardClip& a, const ClipboardClip& b)
			{
				return a.Clip.Start < b.Clip.Start;
			});
		return out;
	}

	std::vector<ClipId> PasteClips(
		EditProject& project, EditSequence& sequence, const std::vector<ClipboardClip>& clips, double at, std::string_view trackId)
	{
		RequireFinite(at, "time");

		if (clips.empty())
		{
			throw EditError("nothing to paste");
		}

		double earliest = clips.front().Clip.Start;

		for (const ClipboardClip& c : clips)
		{
			earliest = std::min(earliest, c.Clip.Start);
		}

		std::map<std::string, std::string> groups;
		std::vector<ClipId> ids;

		for (const ClipboardClip& c : clips)
		{
			EditTrack& track = RequireTrack(sequence, trackId.empty() ? std::string_view(c.Track) : trackId);
			EditClip clip = c.Clip;

			if (!Accepts(project, track, clip))
			{
				throw EditError("track " + track.Id + " cannot take clip " + std::to_string(c.Clip.Id));
			}

			clip.Id = project.NewClipId();
			clip.Start = std::max(0.0, at + (c.Clip.Start - earliest));

			if (!clip.Group.empty())
			{
				auto& renamed = groups[clip.Group];
				renamed = renamed.empty() ? project.NewId("group") : renamed;
				clip.Group = renamed;
			}

			ClearRange(project, track, clip.Start, clip.End());
			ids.push_back(clip.Id);
			Place(track, std::move(clip));
		}

		return ids;
	}

	std::vector<ClipId> DuplicateClips(EditProject& project, EditSequence& sequence, const std::vector<ClipId>& clips)
	{
		const auto copied = CopyClips(sequence, clips);
		double end = 0.0;

		for (const ClipboardClip& c : copied)
		{
			end = std::max(end, c.Clip.End());
		}

		return PasteClips(project, sequence, copied, end);
	}

	void DeleteClips(EditProject&, EditSequence& sequence, const std::vector<ClipId>& clips, bool ripple, bool allTracks)
	{
		struct Removed
		{
			EditTrack* Track;
			double Start;
			double Duration;
		};

		std::vector<Removed> removed;

		for (const ClipId id : clips)
		{
			EditTrack* track = nullptr;
			const EditClip& clip = RequireClip(sequence, id, track);
			removed.push_back({ track, clip.Start, clip.Duration });
			std::erase_if(track->Clips,
				[&](const EditClip& c)
				{
					return c.Id == id;
				});
		}

		if (!ripple)
		{
			return;
		}

		// Latest first, so earlier gaps close after later ones.
		std::sort(removed.begin(), removed.end(),
			[](const Removed& a, const Removed& b)
			{
				return a.Start > b.Start;
			});

		for (const Removed& r : removed)
		{
			for (EditTrack& t : sequence.Tracks)
			{
				if (&t == r.Track || (allTracks && !t.Locked))
				{
					ShiftAfter(t, r.Start + r.Duration, -r.Duration);
				}
			}
		}
	}

	void SlipClip(EditProject& project, EditSequence& sequence, ClipId id, double delta)
	{
		RequireFinite(delta, "delta");
		EditTrack* track = nullptr;
		EditClip& clip = RequireClip(sequence, id, track);

		if (clip.Source.empty())
		{
			throw EditError("adjustment clips have no source to slip");
		}

		const double length = SourceLength(project, clip);
		const double low = clip.SourceLow();
		const double high = clip.SourceHigh();
		delta = std::max(delta, -low);

		if (length > 0.0)
		{
			delta = std::min(delta, length - high);
		}

		clip.SourceIn += delta;
	}

	void SlideClip(EditProject& project, EditSequence& sequence, ClipId id, double delta)
	{
		RequireFinite(delta, "delta");
		EditTrack* track = nullptr;
		EditClip& clip = RequireClip(sequence, id, track);
		EditClip* prev = const_cast<EditClip*>(Previous(*track, clip));
		EditClip* next = const_cast<EditClip*>(Next(*track, clip));
		const bool prevTouches = prev && std::abs(prev->End() - clip.Start) < 1.0e-4;
		const bool nextTouches = next && std::abs(next->Start - clip.End()) < 1.0e-4;
		double low = -clip.Start;
		double high = Unbounded;

		if (prev)
		{
			low = std::max(low, prevTouches ? -(prev->Duration - MinDuration) : prev->End() - clip.Start);

			if (prevTouches)
			{
				high = std::min(high, RoomAfter(project, *prev));
			}
		}

		if (next)
		{
			high = std::min(high, nextTouches ? next->Duration - MinDuration : next->Start - clip.End());

			if (nextTouches)
			{
				low = std::max(low, -RoomBefore(project, *next));
			}
		}

		delta = std::clamp(delta, std::min(low, 0.0), std::max(high, 0.0));
		clip.Start += delta;

		if (prevTouches)
		{
			prev->Duration += delta;
		}

		if (nextTouches)
		{
			if (!next->Freeze)
			{
				next->SourceIn += delta * next->Speed;
			}

			next->Start += delta;
			next->Duration -= delta;
		}

		track->Sort();
	}

	void SetClipSpeed(EditProject& project, EditSequence& sequence, ClipId id, double speed, bool ripple)
	{
		RequireFinite(speed, "speed");
		EditTrack* track = nullptr;
		EditClip& clip = RequireClip(sequence, id, track);

		if (std::abs(speed) < 0.01 || std::abs(speed) > 100.0)
		{
			throw EditError("speed must be 0.01..100 (below 0 reverses)");
		}

		if (track->Kind == TrackKind::Audio && speed != 1.0)
		{
			throw EditError("audio clips play at speed 1 (reverse and speed changes are video only)");
		}

		if (clip.Freeze)
		{
			throw EditError("a freeze frame has no speed");
		}

		const double low = clip.SourceLow();
		const double span = clip.SourceHigh() - low;
		double duration = span / std::abs(speed);
		const EditClip* next = Next(*track, clip);

		if (!ripple && next)
		{
			duration = std::min(duration, next->Start - clip.Start); // The source span shortens to fit.
		}

		const double oldEnd = clip.End();
		const double delta = duration - clip.Duration;
		clip.SourceIn = speed > 0.0 ? low : low + std::min(span, duration * std::abs(speed));
		clip.Speed = speed;
		clip.Duration = duration;

		if (ripple)
		{
			ShiftAfter(*track, oldEnd, delta, clip.Id);
		}
	}

	void FreezeClip(EditProject& project, EditSequence& sequence, ClipId id, double at, double duration)
	{
		RequireFinite(at, "time");
		EditTrack* track = nullptr;
		EditClip* clip = &RequireClip(sequence, id, track);

		if (track->Kind != TrackKind::Video)
		{
			throw EditError("freeze frames are for video clips");
		}

		if (at > clip->Start + MinDuration && at < clip->End() - MinDuration)
		{
			clip = sequence.FindClip(SplitClip(project, sequence, id, at), &track);
		}

		clip->SourceIn = clip->SourceAt(std::clamp(at, clip->Start, clip->End()));
		clip->Freeze = true;

		if (duration > MinDuration)
		{
			const EditClip* next = Next(*track, *clip);
			clip->Duration = next ? std::min(duration, next->Start - clip->Start) : duration;
		}
	}

	void SetClipTimeScale(EditProject& project, EditSequence& sequence, ClipId id, const Track<float>& scale)
	{
		EditTrack* track = nullptr;
		EditClip& clip = RequireClip(sequence, id, track);
		const BinItem* item = project.FindBin(clip.Source);

		if (!item || item->Kind != BinKind::Recording)
		{
			throw EditError("time remap is for recording clips");
		}

		clip.Project.TimeScale = scale;
		clip.Project.BakeTimeScale(item->Duration > 0.0 ? item->Duration : 3600.0);
	}

	void SetClipTransition(EditSequence& sequence, ClipId id, const Transition& transition)
	{
		EditTrack* track = nullptr;
		EditClip& clip = RequireClip(sequence, id, track);
		Transition t = transition;
		t.Duration = std::clamp(std::isfinite(t.Duration) ? t.Duration : 0.0, 0.0, clip.Duration);
		clip.Enter = t;
	}

	std::string NestClips(EditProject& project, EditSequence& sequence, const std::vector<ClipId>& clips, std::string name)
	{
		if (clips.empty())
		{
			throw EditError("nothing to nest");
		}

		double from = Unbounded;
		double to = -Unbounded;
		int top = -1;

		for (const ClipId id : clips)
		{
			EditTrack* track = nullptr;
			const EditClip& clip = RequireClip(sequence, id, track);

			if (track->Kind != TrackKind::Video && track->Kind != TrackKind::Adjustment)
			{
				throw EditError("only video and adjustment clips nest");
			}

			from = std::min(from, clip.Start);
			to = std::max(to, clip.End());

			if (track->Kind == TrackKind::Video)
			{
				top = std::max(top, static_cast<int>(track - sequence.Tracks.data()));
			}
		}

		if (top < 0)
		{
			throw EditError("nesting needs at least one video clip");
		}

		EditSequence nested;
		nested.Id = project.NewId("nest");
		nested.Name = name.empty() ? nested.Id : std::move(name);
		nested.Fps = sequence.Fps;
		nested.Grid = sequence.Grid;
		nested.Grid.Offset -= from;

		for (EditTrack& track : sequence.Tracks)
		{
			EditTrack copy;
			copy.Id = track.Id;
			copy.Kind = track.Kind;
			copy.Name = track.Name;

			for (auto it = track.Clips.begin(); it != track.Clips.end();)
			{
				if (std::find(clips.begin(), clips.end(), it->Id) != clips.end())
				{
					EditClip moved = std::move(*it);
					moved.Start -= from;
					copy.Clips.push_back(std::move(moved));
					it = track.Clips.erase(it);
				}
				else
				{
					++it;
				}
			}

			if (!copy.Clips.empty())
			{
				copy.Sort();
				nested.Tracks.push_back(std::move(copy));
			}
		}

		EditClip placed;
		placed.Id = project.NewClipId();
		placed.Name = nested.Name;
		placed.Source = "seq:" + nested.Id;
		placed.Start = from;
		placed.Duration = to - from;
		EditTrack& target = sequence.Tracks[static_cast<std::size_t>(top)];
		ClearRange(project, target, placed.Start, placed.End());
		Place(target, std::move(placed));
		const std::string id = nested.Id;
		project.Sequences.push_back(std::move(nested)); // May move sequence: nothing touches it after.
		return id;
	}

	void AddMarker(EditSequence& sequence, EditMarker marker)
	{
		RequireFinite(marker.Time, "time");
		marker.Time = std::max(marker.Time, 0.0);
		const auto at = std::upper_bound(sequence.Markers.begin(), sequence.Markers.end(), marker.Time,
			[](double t, const EditMarker& m)
			{
				return t < m.Time;
			});
		sequence.Markers.insert(at, std::move(marker));
	}

	std::size_t RemoveMarkers(EditSequence& sequence, double time, double tolerance, std::string_view kind)
	{
		return std::erase_if(sequence.Markers,
			[&](const EditMarker& m)
			{
				return std::abs(m.Time - time) <= tolerance && (kind.empty() || m.Kind == kind);
			});
	}

	std::size_t AddBeatMarkers(EditSequence& sequence, double from, double to, bool barsOnly)
	{
		if (sequence.Grid.Bpm <= 0.0)
		{
			throw EditError("the sequence has no beat grid (set its bpm)");
		}

		const std::string kind = barsOnly ? "bar" : "beat";
		std::erase_if(sequence.Markers,
			[&](const EditMarker& m)
			{
				return m.Kind == kind && m.Time >= from - Epsilon && m.Time <= to + Epsilon;
			});
		const auto beats = sequence.Grid.Beats(std::max(from, 0.0), to, barsOnly);
		const double bar = sequence.Grid.BeatLength() * sequence.Grid.BeatsPerBar;

		for (const double t : beats)
		{
			const auto index = static_cast<std::int64_t>(std::floor((t - sequence.Grid.Offset) / sequence.Grid.BeatLength() + 0.5));
			const std::int64_t barIndex = static_cast<std::int64_t>(std::floor((t - sequence.Grid.Offset) / bar + 1.0e-6)) + 1;
			const auto perBar = static_cast<std::int64_t>(sequence.Grid.BeatsPerBar);
			const std::int64_t beatInBar = ((index % perBar) + perBar) % perBar + 1;
			AddMarker(sequence,
				{ barsOnly ? "Bar " + std::to_string(barIndex) : std::to_string(barIndex) + "." + std::to_string(beatInBar), t, kind, {} });
		}

		return beats.size();
	}

	std::string GroupClips(EditProject& project, EditSequence& sequence, const std::vector<ClipId>& clips)
	{
		if (clips.size() < 2)
		{
			throw EditError("a group needs at least two clips");
		}

		const std::string group = project.NewId("group");

		for (const ClipId id : clips)
		{
			EditTrack* track = nullptr;
			RequireClip(sequence, id, track).Group = group;
		}

		return group;
	}

	void UngroupClips(EditSequence& sequence, const std::vector<ClipId>& clips)
	{
		for (const ClipId id : clips)
		{
			EditTrack* track = nullptr;
			RequireClip(sequence, id, track).Group.clear();
		}
	}

	std::string AddTrack(EditSequence& sequence, TrackKind kind, std::string name)
	{
		EditTrack track;
		track.Id = NextTrackId(sequence, kind);
		track.Kind = kind;
		track.Name = name.empty() ? track.Id : std::move(name);
		const std::string id = track.Id;
		auto at = sequence.Tracks.end();

		if (kind == TrackKind::Video)
		{
			// On top of the other video tracks.
			for (auto it = sequence.Tracks.begin(); it != sequence.Tracks.end(); ++it)
			{
				if (it->Kind == TrackKind::Video)
				{
					at = it + 1;
				}
			}
		}

		sequence.Tracks.insert(at, std::move(track));
		return id;
	}

	void RemoveTrack(EditSequence& sequence, std::string_view id)
	{
		RequireTrack(sequence, id);
		std::erase_if(sequence.Tracks,
			[&](const EditTrack& t)
			{
				return t.Id == id;
			});
	}

	void ClearRange(EditProject& project, EditTrack& track, double from, double to)
	{
		if (!(to > from))
		{
			return;
		}

		std::vector<EditClip> added;

		for (auto it = track.Clips.begin(); it != track.Clips.end();)
		{
			EditClip& c = *it;

			if (c.End() <= from + Epsilon || c.Start >= to - Epsilon)
			{
				++it;
				continue;
			}

			if (c.Start >= from - Epsilon && c.End() <= to + Epsilon)
			{
				it = track.Clips.erase(it); // Covered.
				continue;
			}

			if (c.Start < from && c.End() > to)
			{
				added.push_back(RightPart(project, c, to)); // Split around the range.
				c.Duration = from - c.Start;
				c.FadeOut = 0.0;
			}
			else if (c.Start < from)
			{
				c.Duration = from - c.Start;
			}
			else
			{
				const double delta = to - c.Start;

				if (!c.Freeze)
				{
					c.SourceIn += delta * c.Speed;
				}

				c.Start = to;
				c.Duration -= delta;
				c.Enter = {};
			}

			++it;
		}

		for (EditClip& c : added)
		{
			track.Clips.push_back(std::move(c));
		}

		track.Sort();
	}

	std::string ValidateSequence(const EditSequence& sequence)
	{
		std::set<std::string> ids;

		for (const EditTrack& track : sequence.Tracks)
		{
			if (!ids.insert(track.Id).second)
			{
				return "duplicate track " + track.Id;
			}

			for (std::size_t i = 0; i < track.Clips.size(); ++i)
			{
				const EditClip& c = track.Clips[i];

				if (!(c.Duration >= MinDuration * 0.5) || c.Start < -Epsilon)
				{
					return "clip " + std::to_string(c.Id) + " has a bad start or duration";
				}

				if (i > 0 && track.Clips[i - 1].End() > c.Start + 1.0e-4)
				{
					return "clips " + std::to_string(track.Clips[i - 1].Id) + " and " + std::to_string(c.Id) + " overlap on " + track.Id;
				}
			}
		}

		return {};
	}

} // namespace Swim::Replay

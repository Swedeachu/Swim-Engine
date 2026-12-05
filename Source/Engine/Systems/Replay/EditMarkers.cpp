#include "Engine/Systems/Replay/EditMarkers.h"

#include "Engine/Systems/Replay/ReplayFile.h"

#include <algorithm>
#include <cmath>
#include <mutex>
#include <unordered_map>

namespace Swim::Replay
{

	namespace
	{

		struct CachedMarkers
		{
			std::filesystem::file_time_type Written{};
			std::uintmax_t Size = 0;
			std::vector<RecordedMarker> Markers;
		};

	} // namespace

	std::vector<RecordedMarker> ReadRecordingMarkers(const std::filesystem::path& recording)
	{
		static std::mutex mutex;
		static std::unordered_map<std::string, CachedMarkers> cache;
		std::error_code ec;
		const auto written = std::filesystem::last_write_time(recording, ec);
		const auto size = ec ? 0 : std::filesystem::file_size(recording, ec);

		if (ec)
		{
			return {};
		}

		std::lock_guard lock(mutex);
		CachedMarkers& entry = cache[recording.lexically_normal().string()];

		if (entry.Written != written || entry.Size != size)
		{
			ReplayReader reader;
			entry = { written, size, {} };

			if (reader.Open(recording))
			{
				entry.Markers = reader.GetMarkers();

				for (RecordedMarker& m : entry.Markers)
				{
					m.Time -= reader.GetStartTime();
				}
			}
		}

		return entry.Markers;
	}

	double SourceTimeOfRecording(const ReplayProject& project, double recording)
	{
		if (project.TimeRemap.empty())
		{
			return recording;
		}

		// ToRecordingTime only moves forward: bisect for the time that plays it.
		double low = std::min(0.0, recording);
		double high = std::max(1.0, recording);

		for (int i = 0; i < 64 && project.ToRecordingTime(high) < recording; ++i)
		{
			high *= 2.0;
		}

		for (int i = 0; i < 80 && high - low > 1.0e-9; ++i)
		{
			const double mid = 0.5 * (low + high);
			(project.ToRecordingTime(mid) < recording ? low : high) = mid;
		}

		return 0.5 * (low + high);
	}

	bool MarkerFilter::Accepts(const RecordedMarker& m) const
	{
		if (!Kinds.empty() && std::find(Kinds.begin(), Kinds.end(), m.Kind) == Kinds.end())
		{
			return false;
		}

		if (Subject && m.Subject != *Subject && std::find(m.Others.begin(), m.Others.end(), *Subject) == m.Others.end())
		{
			return false;
		}

		for (const std::string& tag : Tags)
		{
			if (std::find(m.Tags.begin(), m.Tags.end(), tag) == m.Tags.end())
			{
				return false;
			}
		}

		return m.Value >= MinValue;
	}

	std::vector<ClipMarker> SequenceMarkers(const EditProject& project, const EditSequence& sequence, const MarkerFilter& filter)
	{
		std::vector<ClipMarker> out;

		for (const EditTrack& track : sequence.Tracks)
		{
			if (track.Kind != TrackKind::Video)
			{
				continue;
			}

			for (const EditClip& clip : track.Clips)
			{
				const BinItem* item = clip.Enabled && !clip.Freeze && clip.Speed != 0.0 ? project.FindBin(clip.Source) : nullptr;

				if (!item || item->Kind != BinKind::Recording || (filter.Clip != NoClip && clip.Id != filter.Clip))
				{
					continue;
				}

				for (const RecordedMarker& m : ReadRecordingMarkers(project.Resolve(item->Path)))
				{
					if (!filter.Accepts(m))
					{
						continue;
					}

					const double source = SourceTimeOfRecording(clip.Project, m.Time);
					const double time = clip.Start + (source - clip.SourceIn) / clip.Speed;

					if (time >= clip.Start && time < clip.End() && time >= filter.From && time <= filter.To)
					{
						out.push_back({ clip.Id, track.Id, time, source, m });
					}
				}
			}
		}

		std::stable_sort(out.begin(), out.end(),
			[](const ClipMarker& a, const ClipMarker& b)
			{
				return a.Time < b.Time;
			});
		return out;
	}

	std::vector<double> MarkerTimes(const std::vector<ClipMarker>& markers)
	{
		std::vector<double> times;
		times.reserve(markers.size());

		for (const ClipMarker& m : markers)
		{
			times.push_back(m.Time);
		}

		return times;
	}

	std::vector<AnchorSuggestion> SuggestAnchors(const std::vector<ClipMarker>& markers, const SuggestDesc& desc)
	{
		std::vector<AnchorSuggestion> ranked;

		for (const ClipMarker& m : markers)
		{
			float kind = 1.0f;

			if (!desc.KindWeights.empty())
			{
				const auto found = desc.KindWeights.find(m.Marker.Kind);
				kind = found != desc.KindWeights.end() ? found->second : 0.0f;
			}

			const float weight = kind * (m.Marker.Value != 0.0f ? m.Marker.Value : 1.0f);

			if (weight > 0.0f)
			{
				ranked.push_back({ m.Time, weight, m });
			}
		}

		std::stable_sort(ranked.begin(), ranked.end(),
			[](const AnchorSuggestion& a, const AnchorSuggestion& b)
			{
				return a.Weight > b.Weight;
			});
		std::vector<AnchorSuggestion> kept;

		for (AnchorSuggestion& s : ranked)
		{
			if (desc.Max > 0 && kept.size() >= desc.Max)
			{
				break;
			}

			const bool clear = std::none_of(kept.begin(), kept.end(),
				[&](const AnchorSuggestion& k)
				{
					return std::abs(k.Time - s.Time) < desc.MinGap;
				});

			if (clear)
			{
				kept.push_back(std::move(s));
			}
		}

		std::sort(kept.begin(), kept.end(),
			[](const AnchorSuggestion& a, const AnchorSuggestion& b)
			{
				return a.Time < b.Time;
			});
		return kept;
	}

} // namespace Swim::Replay

#pragma once

#include "Engine/Systems/Replay/EditProject.h"

#include <cstddef>
#include <filesystem>
#include <limits>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace Swim::Replay
{

	// Recorded markers (ReplayRecorder::RecordMarker) as an edit sees them: on the clips that
	// show them, through each clip's time remap, speed and trim.

	// A recording's markers, Time in recording seconds from its start (read once per file and
	// kept until the file changes). Empty when the file cannot be read.
	std::vector<RecordedMarker> ReadRecordingMarkers(const std::filesystem::path& recording);

	// The clip-scene (source) time that plays a recording time (the inverse of
	// ReplayProject::ToRecordingTime).
	double SourceTimeOfRecording(const ReplayProject& project, double recording);

	struct ClipMarker
	{
		ClipId Clip = NoClip;
		std::string Track;
		double Time = 0.0;	 // Sequence seconds.
		double Source = 0.0; // The clip's source seconds.
		RecordedMarker Marker;
	};

	struct MarkerFilter
	{
		std::vector<std::string> Kinds; // Empty: any.
		std::optional<NodeId> Subject;	// The subject or one of the others.
		std::vector<std::string> Tags;	// Every one of these.
		float MinValue = -std::numeric_limits<float>::infinity();
		double From = -std::numeric_limits<double>::infinity(); // Sequence seconds.
		double To = std::numeric_limits<double>::infinity();
		ClipId Clip = NoClip; // One clip only.

		bool Accepts(const RecordedMarker& marker) const;
	};

	// The markers of every enabled recording clip on the sequence's video tracks (top level),
	// inside each clip's shown range, sorted by sequence time.
	std::vector<ClipMarker> SequenceMarkers(const EditProject& project, const EditSequence& sequence, const MarkerFilter& filter = {});

	// Their sequence times (snap targets).
	std::vector<double> MarkerTimes(const std::vector<ClipMarker>& markers);

	struct AnchorSuggestion
	{
		double Time = 0.0; // Sequence seconds.
		float Weight = 0.0f;
		ClipMarker Marker;
	};

	struct SuggestDesc
	{
		std::map<std::string, float> KindWeights; // By kind; empty: every kind weighs 1, else only these.
		double MinGap = 0.5;					  // Seconds between suggestions.
		std::size_t Max = 0;					  // 0: no limit.
	};

	// Where keys or cuts could go: the strongest markers (kind weight times value, a value of 0
	// counting as 1) kept at least MinGap apart, sorted by time.
	std::vector<AnchorSuggestion> SuggestAnchors(const std::vector<ClipMarker>& markers, const SuggestDesc& desc = {});

} // namespace Swim::Replay

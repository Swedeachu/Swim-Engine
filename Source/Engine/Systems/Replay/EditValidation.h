#pragma once

#include "Engine/Systems/Replay/EditCameraLint.h"
#include "Engine/Systems/Replay/EditProject.h"

#include <cstdint>
#include <map>
#include <string>
#include <utility>
#include <vector>

namespace Swim::Replay
{

	enum class EditSeverity : std::uint8_t
	{
		Warning,
		Error,
	};

	const char* ToString(EditSeverity severity);

	// One problem over a range of frames. Adjacent frames with the same check and clip are one
	// issue, so a broken stretch reads as one line, never as a line per frame.
	struct EditIssue
	{
		// Camera lint: speed_floor, edge_speed, multi_move, tracking, subject_invalid (teleports),
		// pov_subject_gone, empty_world, cut_mismatch. Sequence: duplicate_events, handles,
		// fx_unreachable.
		std::string Check;
		EditSeverity Severity = EditSeverity::Warning;
		ClipId Clip = NoClip; // NoClip: the sequence (FX, markers).
		std::int64_t FirstFrame = 0;
		std::int64_t LastFrame = 0;
		double From = 0.0; // Timeline seconds.
		double To = 0.0;
		std::string Text; // One line.

		// "frames N-M (t a-b), clip X: <check>: <text>".
		std::string Format() const;
	};

	struct EditValidation
	{
		std::vector<EditIssue> Issues; // Errors first, then by time.
		double Fps = 30.0;

		std::size_t Errors() const;

		// The first error, else the first warning (nullptr when clean).
		const EditIssue* Worst() const;

		// "issues: n (worst: ...)", or "issues: 0".
		std::string Summary() const;

		// The summary and one line per issue.
		std::string Format() const;
	};

	struct EditValidateDesc
	{
		// The camera lint's players, callbacks and thresholds. Without Lint.Player the camera
		// checks (and the subject part of handles) are skipped.
		CameraLintDesc Lint;
		double HandleSeconds = 0.5; // handles: source ends (or a subject leaving) closer than this.
	};

	// Validates a sequence: the camera lint on every shot plus the sequence checks, coalesced
	// into ranges. Results are kept per clip and reused while a clip, its visible range and
	// the clip before it are unchanged, so running it after every edit re-lints only the
	// clips the edit touched.
	class EditValidator
	{

	  public:
		EditValidation Validate(const EditProject& project, const EditSequence& sequence, const EditValidateDesc& desc);

		// Forgets the cached results (the host's subject or world callbacks changed).
		void Invalidate() { clips.clear(); }

		// Clips checked again (not taken from the cache) by the last Validate.
		std::size_t GetRechecked() const { return rechecked; }

	  private:
		struct Cached
		{
			std::size_t Key = 0;
			std::vector<EditIssue> Issues;
		};

		std::map<std::pair<ClipId, std::int64_t>, Cached> clips; // By clip and first visible frame.
		std::size_t rechecked = 0;
	};

	// One pass without a cache.
	EditValidation ValidateEdit(const EditProject& project, const EditSequence& sequence, const EditValidateDesc& desc = {});

	// Merges issues with the same check and clip whose frame ranges touch or overlap.
	std::vector<EditIssue> CoalesceIssues(std::vector<EditIssue> issues);

} // namespace Swim::Replay

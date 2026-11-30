#pragma once

#include "Engine/Systems/Replay/EditProject.h"
#include "Engine/Systems/Replay/ReplayAssetStore.h"
#include "Engine/Systems/Replay/ReplaySequence.h"

#include <filesystem>
#include <functional>
#include <string>
#include <vector>

namespace Swim::Replay
{

	struct SequenceImportReport
	{
		std::size_t Items = 0; // Video clips placed.
		std::size_t Audio = 0; // Audio clips placed.
		std::vector<std::string> Warnings;
	};

	struct SequenceImportDesc
	{
		// Relative item, project, audio and LUT paths resolve against it (the sequence file's folder).
		std::filesystem::path Root;
		// Where the recordings' cached assets go (unset: they stay in the recordings).
		ReplayAssetStore* Store = nullptr;
		// An audio file's length (Engine::ProbeAudioDuration fits); unset or 0: clips that run to
		// the end of their file are kept at the length of the sequence.
		std::function<double(const std::filesystem::path& path)> ProbeAudio;
		// Copy the media into the project's media folder (needs a project folder).
		bool Copy = true;
	};

	// Brings a sequence of the older single-track format into the project's main sequence as one
	// undo step: items become clips on V1 back to back (their project's cameras, cuts and remap
	// carried in the clip, transitions kept), audio clips go on A1 (more audio tracks when clips
	// overlap or pan differs), the sequence's effect tracks and LUT become one adjustment clip on
	// X1 over the whole length, and its FX go on F1. Missing files are skipped with a warning;
	// the sequence file itself is untouched and still loads as before. Throws EditError (nothing
	// changed) when the main sequence already has clips.
	SequenceImportReport ImportSequence(EditProject& project, const ReplaySequence& sequence, const SequenceImportDesc& desc);

} // namespace Swim::Replay

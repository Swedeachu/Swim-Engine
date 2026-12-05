#pragma once

#include "Engine/Systems/Replay/EditAudio.h"
#include "Engine/Systems/Replay/EditBulletTime.h"
#include "Engine/Systems/Replay/EditCameraLint.h"
#include "Engine/Systems/Replay/EditPlayer.h"
#include "Engine/Systems/Replay/EditProject.h"
#include "Engine/Systems/Replay/ReplayAssetStore.h"
#include "Engine/Systems/Tooling/ToolServer.h"

#include <filesystem>
#include <functional>
#include <memory>
#include <string>

namespace Swim::Replay
{

	class ExportHost;

	struct EditToolsDesc
	{
		std::string Prefix; // Prepended to every tool name.
		// The project the tools edit (required; it must outlive the server's tools).
		EditProject* Project = nullptr;
		// playback.* (unset: those tools fail).
		EditPlayer* Player = nullptr;
		// audio.analyze runs here in the background; unset: it decodes with Decoder and
		// analyses before returning.
		AudioAnalyzer* Analyzer = nullptr;
		AudioAnalyzer::Decoder Decoder;
		// Where bin.import puts a recording's cached assets (unset: they stay in the recording).
		ReplayAssetStore* Store = nullptr;
		// An audio file's length for bin.import (Engine::ProbeAudioDuration fits).
		std::function<double(const std::filesystem::path& path)> ProbeAudio;
		// Relative paths given to the tools resolve against it.
		std::filesystem::path Root;
		// camera.lint, camera.match_cut and timeline.describe's lint: the host's subject and world
		// callbacks and thresholds. Without Lint.Player the clips' players come from Player.
		CameraLintDesc Lint;
		// shader.* (unset: those tools fail): the host's shader lab.
		ShaderLabHost* Shaders = nullptr;
		// shader.preview: capture the edit at a timeline time (NaN: the playhead) and call done once
		// with the image's path or an error, on the main thread.
		std::function<void(double time, std::function<void(std::string path, std::string error)> done)> Preview;
		// camera.bullet_time aims from the clip's camera through this when the host plays edits
		// through its own player (unset: Player's clip player, if any).
		BulletTimeCamera CameraAt;
		// export.* (unset: those tools fail): the host's video export.
		ExportHost* Export = nullptr;
	};

	// Registers the edit-project tools: project.*, bin.*, timeline.*, track.*, clip.*,
	// marker.*, transition.*, remap.*, camera.*, effect.*, grade.*, fx.*, audio.*, playback.* and export.*.
	// Clips keep stable ids and are given as "clip" (an id) or "track" plus "time". Every change
	// is one undo step of the project; failures change nothing. Times are timeline seconds.
	// Tool names are the same as some ReplayTools ones (camera.key, audio.*...): give one of the
	// two sets a Prefix when a host registers both.
	void RegisterEditTools(Tooling::ToolServer& server, EditToolsDesc desc);

	// A compact text dump of a sequence: its grid, every track with its clips (id, range,
	// source window, speed, transition, group), FX events and markers.
	std::string DescribeTimeline(const EditProject& project, const EditSequence& sequence);

} // namespace Swim::Replay

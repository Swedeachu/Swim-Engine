#pragma once

#include "Engine/Systems/Replay/EditProject.h"
#include "Engine/Systems/Replay/ReplayProject.h"

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace Swim::Replay
{

	// Camera paths inside a recording's project (ReplayProject): each a
	// rig named "path-N" shown by a shot of the same name. A path covers its first key to its
	// last (source seconds, frames N to M); one shows at a time: a later path cuts to itself
	// (the earlier one ends where it starts), and once a path ends the clip's own camera
	// (its cuts, or the recorded view) is back. Every op below re-derives the path shots.

	inline constexpr std::string_view CameraPathPrefix = "path-";

	bool IsCameraPath(std::string_view rig);

	struct CameraPathKey
	{
		std::optional<Vec3> Position;
		std::optional<Quat> Rotation; // Looks down -Z, +Y up; sets the rig's aim to rotations.
		std::optional<float> Fov;	  // Vertical degrees.
		std::optional<float> Roll;
	};

	struct CameraPathView
	{
		std::string Name;
		double First = 0.0; // Its keys' span (source seconds).
		double Last = 0.0;
		double Start = 0.0; // What shows (a later path may cut it short; Start == End: hidden).
		double End = 0.0;
		std::vector<double> Keys; // Every key time, any channel.
	};

	// Sorted by first key.
	std::vector<CameraPathView> ListCameraPaths(const ReplayProject& project);

	// A new empty path; returns its name.
	std::string AddCameraPath(ReplayProject& project);

	// Keys the channels given at source seconds (the path is created when new).
	void KeyCameraPath(
		ReplayProject& project, const std::string& path, double source, const CameraPathKey& key, EaseSpec ease = Ease::Smooth);

	// Removes every channel's key at a time. False when there was none.
	bool RemoveCameraPathKey(ReplayProject& project, const std::string& path, double source, double tolerance = 1.0e-3);

	// Moves a key (every channel's) to another time.
	bool MoveCameraPathKey(ReplayProject& project, const std::string& path, double from, double to, double tolerance = 1.0e-3);

	bool RemoveCameraPath(ReplayProject& project, const std::string& path);

	// Joins second onto first: its keys move into first (so the camera flies from first's last
	// key to second's first) and second is removed.
	void StitchCameraPaths(ReplayProject& project, const std::string& first, const std::string& second);

	// Turns director rigs (keyed cameras shown by cuts) into paths: each keyed rig a cut shows
	// becomes a path (its keys kept), and the cuts to it (and the cut back to the recorded view
	// right after each) go. Returns the number of paths made.
	std::size_t MigrateDirectorRigs(ReplayProject& project);

	// Rebuilds the path shots from the rigs' keys (called by the ops above).
	void SyncCameraPaths(ReplayProject& project);

	// Camera-path layers: clips on camera tracks (EditClip::Camera) that drive the camera of
	// the recording clips below them while they cover them (ResolveCameraLayer; the top-most
	// wins). Keys live in the layer clip's source seconds; the ops below take sequence seconds.
	// Make one with AddCameraLayerClip (EditOps.h) and wrap the ops in ApplyEdit for undo;
	// failures throw std::invalid_argument.

	struct CameraLayerKey
	{
		double Time = 0.0;	 // Sequence seconds.
		double Source = 0.0; // Layer source seconds.
		// The camera there (position and rotation keyed or evaluated; unset when the rig has no
		// such channel), for drawing the path and its keys in a viewport.
		std::optional<Vec3> Position;
		std::optional<Quat> Rotation;
	};

	// Every key of a layer, any channel, in time order.
	std::vector<CameraLayerKey> ListCameraLayerKeys(const EditClip& layer);

	// Keys the channels given at a sequence time.
	void KeyCameraLayer(EditClip& layer, double time, const CameraPathKey& key, EaseSpec ease = Ease::Smooth);

	// Removes every channel's key at a sequence time. False when there was none.
	bool RemoveCameraLayerKey(EditClip& layer, double time, double tolerance = 1.0e-3);

	// Moves a key (every channel's) from one sequence time to another.
	bool MoveCameraLayerKey(EditClip& layer, double from, double to, double tolerance = 1.0e-3);

	// Moves the camera paths kept inside recording clips (older projects) onto camera tracks:
	// each path, and each keyed or moving camera a cut shows, becomes a layer over the part of
	// the clip it showed in, on a camera track right above the clip's video track (the paths
	// over the cut cameras, as they won before). One that never showed becomes a disabled layer
	// over the clip. Static cameras (fixed or following, no keys to fly) stay in the clip.
	// Called by EditProject::Load (not FromJson: undo snapshots load as saved). Returns the
	// number of layers made.
	std::size_t MigrateCameraLayers(EditProject& project);

	// A layer's saved form: { "rig": <a camera as in a replay project>, "paths": { name: path } }.
	Tooling::Json ToJson(const CameraLayer& layer);

	CameraLayer CameraLayerFromJson(const Tooling::Json& json);

} // namespace Swim::Replay

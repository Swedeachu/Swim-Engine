#pragma once

#include "Engine/Systems/Replay/EditProject.h"
#include "Engine/Systems/Replay/ReplayPlayer.h"

#include <functional>
#include <string>
#include <vector>

namespace Swim::Replay
{

	// Checks the camera of every shot of a sequence against the one-move rules: sampled every
	// frame, headless (ResolveVideo for the clip at each time, the clip's player to evaluate its
	// camera). A shot is a run of frames with the same clip and the same camera.
	struct CameraLintDesc
	{
		// The clip's player, opened with the clip's project (EditPlayer::GetPlayer fits). Its
		// transport is not moved (Peek). Clips without one are skipped with a warning.
		std::function<ReplayPlayer*(const EditClip& clip)> Player;
		// The node a shot follows (a first-person or follow subject). Default: the rig's
		// RelativeTo, else LookAtNode, OrbitNode or FocusNode; the recorded camera has none.
		std::function<NodeId(const EditClip& clip, const std::string& camera)> Subject;
		// Why the subject is not in play at a source time ("dead", "spectator"...; empty: fine).
		// node is null when the subject is not in the view.
		std::function<std::string(const EditClip& clip, NodeId subject, const NodeState* node, double source)> SubjectState;
		// False when a camera position is in unloaded or empty world.
		std::function<bool(const EditClip& clip, const Vec3& position, double source)> WorldReady;

		// Only frames in [From, To) timeline seconds are sampled (To below From: to the end).
		double From = 0.0;
		double To = -1.0;
		double Fps = 0.0;		 // Sampling rate (0: the sequence's).
		float SpeedFloor = 0.3f; // Of the shot's peak speed.
		// edge_speed: the first and last frame move at least this much of the shot's peak (a shot
		// never starts or ends from rest). Into a whip, zoom blur or flash the last
		// EdgeDipFrames frames may dip.
		float EdgeSpeed = 0.45f;
		std::uint32_t EdgeDipFrames = 3;
		std::uint32_t EdgeFrames = 2;	  // Frames at each end left out of speed_floor.
		float TrackingCorrelation = 0.7f; // Look turn rate against the subject's angular motion.
		double TrackingWindow = 1.0;	  // Seconds.
		float TeleportDistance = 8.0f;	  // Units the subject may move in one frame.
		// Units per radian that make turning comparable with travel when choosing which carries
		// the move (a turn of 1 rad/s counts as ReferenceDistance units/s).
		float ReferenceDistance = 4.0f;
		float MatchSpeedRatio = 2.0f; // cut_mismatch: speeds further apart than this factor...
		float MatchAngle = 45.0f;	  // ...or directions further apart than this (degrees).
		// Motion checks on the recorded (first-person) camera too; off: only subject_invalid
		// and empty_world apply to it.
		bool LintRecordedMotion = false;
	};

	struct CameraLintIssue
	{
		// speed_floor, edge_speed, multi_move, tracking, subject_invalid, empty_world, cut_mismatch.
		std::string Check;
		double From = 0.0; // Timeline seconds.
		double To = 0.0;
		float Value = 0.0f; // Lowest speed fraction, sign changes, correlation, distance...
		std::string Detail;
	};

	struct CameraShotLint
	{
		ClipId Clip = NoClip;
		std::string Camera; // Empty: the recorded camera.
		double Start = 0.0; // Timeline seconds.
		double End = 0.0;
		float PeakSpeed = 0.0f; // Units per second.
		float PeakTurn = 0.0f;	// Degrees per second.
		std::string Carrier;	// "travel" or "turn": what carries the move.
		Vec3 StartVelocity{};	// Units per second over the first frames.
		Vec3 EndVelocity{};		// ...and the last.
		std::vector<CameraLintIssue> Issues;
	};

	struct CameraLintReport
	{
		std::vector<CameraShotLint> Shots;
		std::vector<std::string> Warnings;

		std::size_t IssueCount() const;
	};

	CameraLintReport LintCameras(const EditProject& project, const EditSequence& sequence, const CameraLintDesc& desc);

	// One line per shot with issues (time range, clip, camera, checks), for describe dumps.
	std::string FormatCameraLint(const CameraLintReport& report);

	// Authoring: one centripetal spline through 3 to 6 points across the whole clip with one
	// velocity profile (progress 0 to 1 from the clip's first frame to its last; the slowest
	// frames, at the cuts, run at minSpeed of the peak). lookAt: none (looks along the
	// rig's rotation), one fixed point, or one point per path point (a look path on the same
	// profile). The clip then shows that camera throughout (its other cuts inside it go).
	void SingleMove(EditProject& project, EditSequence& sequence, ClipId clip, const std::string& camera, const std::vector<Vec3>& points,
		const std::vector<Vec3>& lookAt = {}, float minSpeed = 0.45f);

	// Makes a clip's single-move camera start with the velocity (speed and direction) the
	// camera before the cut ends with: the previous clip's last frames, evaluated as LintCameras
	// does. The clip's camera must follow a path (SingleMove).
	void MatchCut(EditProject& project, EditSequence& sequence, ClipId clip, const CameraLintDesc& desc);

} // namespace Swim::Replay

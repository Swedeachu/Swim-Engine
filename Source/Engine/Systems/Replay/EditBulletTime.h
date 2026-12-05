#pragma once

#include "Engine/Systems/Replay/EditProject.h"
#include "Engine/Systems/Replay/ReplayPlayer.h"

#include <functional>
#include <optional>
#include <string>

namespace Swim::Replay
{

	// Bullet time on a recording clip: the world eases to a stop at a timeline time, holds while
	// the camera orbits the subject, then eases back to real time. The hold is a speed 0 stretch
	// of the clip's time remap (so everything after it moves later; trim to taste) and the move
	// is an orbit shot (CreateShot) over the hold.
	struct BulletTimeDesc
	{
		double At = 0.0;	// Timeline seconds where the world stops.
		double Hold = 2.0;	// Timeline seconds frozen.
		double Ramp = 0.2;	// Timeline seconds easing out of and back into real time (0: hard stop).
		std::string Name;	// Shot name (default "bullet time <n>").
		NodeId Target = NoNode; // The subject; Point when none.
		std::optional<Vec3> Point; // Without either: Radius in front of the clip's camera at At.
		Vec3 TargetOffset{ 0.0f, 1.0f, 0.0f };
		float Radius = 4.0f;
		float Height = 1.0f;
		std::optional<float> StartAngle; // Degrees around +Y (default: behind the camera's side of the subject).
		float Degrees = 180.0f;			 // Orbit sweep (negative: clockwise).
		float Fov = 0.0f;				 // 0: the recorded field of view.
	};

	// The clip's camera at a time, from whatever plays the edit (timeline and the clip's source
	// seconds; clip.Project is the clip's project before the change). nullopt: no camera there.
	using BulletTimeCamera = std::function<std::optional<CameraPose>(const EditClip& clip, double timeline, double source)>;

	// Applies it and returns the shot's name. cameraAt picks the subject point and start angle
	// from the clip's camera when the desc leaves them out; without one a Target or Point is required.
	std::string BulletTime(EditProject& project, EditSequence& sequence, ClipId clip, const BulletTimeDesc& desc,
		const BulletTimeCamera& cameraAt);

	// The same, aiming from player (the clip's, with its project, as
	// EditPlayer::GetPlayer gives) picks the subject point and start angle from the clip's camera
	// when the desc leaves them out; without one a Target or Point is required.
	std::string BulletTime(EditProject& project, EditSequence& sequence, ClipId clip, const BulletTimeDesc& desc, ReplayPlayer* player = nullptr);

} // namespace Swim::Replay

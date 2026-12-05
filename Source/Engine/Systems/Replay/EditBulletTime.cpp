#include "Engine/Systems/Replay/EditBulletTime.h"

#include "Engine/Systems/Animation/AnimationMath.h"
#include "Engine/Systems/Replay/EditOps.h"
#include "Engine/Systems/Replay/ReplayEditing.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace Swim::Replay
{

	std::string BulletTime(EditProject& project, EditSequence& sequence, ClipId id, const BulletTimeDesc& desc, ReplayPlayer* player)
	{
		BulletTimeCamera cameraAt;

		if (player)
		{
			cameraAt = [player](const EditClip& clip, double, double source) -> std::optional<CameraPose>
			{
				player->GetProject() = clip.Project;
				const ReplayView view = player->Peek(source);
				return view.Camera.Valid ? std::optional<CameraPose>(view.Camera) : std::nullopt;
			};
		}

		return BulletTime(project, sequence, id, desc, cameraAt);
	}

	std::string BulletTime(EditProject& project, EditSequence& sequence, ClipId id, const BulletTimeDesc& desc,
		const BulletTimeCamera& cameraAt)
	{
		EditTrack* track = nullptr;
		EditClip* clip = sequence.FindClip(id, &track);

		if (!clip)
		{
			throw EditError("no clip " + std::to_string(id));
		}

		if (clip->Freeze)
		{
			throw EditError("a frozen clip has no time to stop");
		}

		if (!(desc.Hold > 0.0) || desc.At < clip->Start || desc.At > clip->End())
		{
			throw EditError("bullet time needs a positive hold inside the clip");
		}

		// The remap and shots run on the clip's own timeline (source seconds).
		const double speed = std::max(std::abs(clip->Speed), 1.0e-3);
		const double s = clip->SourceAt(desc.At);
		const double hold = desc.Hold * speed;
		const double ramp = std::max(desc.Ramp, 0.0) * speed;

		ShotDesc shot;
		shot.Name = desc.Name.empty() ? "bullet time " + std::to_string(clip->Project.Shots.size() + 1) : desc.Name;
		shot.Preset = ShotPreset::Orbit;
		shot.Start = s;
		shot.End = s + hold;
		shot.Target = desc.Target;
		shot.TargetOffset = desc.TargetOffset;
		shot.Radius = desc.Radius;
		shot.Height = desc.Height;
		shot.Degrees = desc.Degrees;
		shot.Fov = desc.Fov;
		shot.Motion = Ease::SineInOut;

		std::optional<CameraPose> camera;

		if (cameraAt && (desc.Target == NoNode && !desc.Point || !desc.StartAngle))
		{
			camera = cameraAt(*clip, desc.At, s);

			if (camera && !camera->Valid)
			{
				camera.reset();
			}
		}

		if (desc.Target == NoNode)
		{
			if (desc.Point)
			{
				shot.Point = *desc.Point;
			}
			else if (camera)
			{
				const Vec3 forward = Animation::Rotate(camera->Rotation, Vec3{ 0.0f, 0.0f, -1.0f });
				shot.Point = Animation::Add(camera->Position, Animation::Scale(forward, desc.Radius));
				shot.TargetOffset = Vec3{ 0.0f, 0.0f, 0.0f };
			}
			else
			{
				throw EditError("bullet time needs a target node or point (or a camera to aim from)");
			}
		}

		if (desc.StartAngle)
		{
			shot.StartAngle = *desc.StartAngle;
		}
		else if (camera)
		{
			// Start on the camera's side of the subject so the orbit leaves from the cut.
			const Vec3 back = Animation::Rotate(camera->Rotation, Vec3{ 0.0f, 0.0f, 1.0f });
			shot.StartAngle = static_cast<float>(std::atan2(back[0], back[2]) * 180.0 / std::numbers::pi);
		}

		// Speed: 1 until the ramp, eased to 0 at At, 0 over the hold, eased back to 1.
		Track<float> scale = clip->Project.TimeScale;
		const double from = s - ramp;
		const double to = s + hold + ramp;
		std::erase_if(scale.Keys,
			[&](const TrackKey<float>& k)
			{
				return k.Time >= from - 1.0e-9 && k.Time <= to + 1.0e-9;
			});

		if (ramp > 0.0)
		{
			scale.Set(from, 1.0f, EaseSpec(Ease::SineInOut));
		}
		else
		{
			scale.Set(s - 1.0e-4, 1.0f, EaseSpec(Ease::Linear));
		}

		scale.Set(s, 0.0f, EaseSpec(Ease::Linear));
		scale.Set(s + hold, 0.0f, EaseSpec(Ease::SineInOut));
		scale.Set(ramp > 0.0 ? to : s + hold + 1.0e-4, 1.0f, EaseSpec(Ease::Linear));

		const std::string name = CreateShot(clip->Project, shot).Name;
		SetClipTimeScale(project, sequence, id, scale);
		return name;
	}

} // namespace Swim::Replay

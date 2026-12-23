#include "Game/Racing/RaceCamera.h"
#include "Game/Racing/RaceCommands.h"

#include "Engine/Systems/Camera/CameraSystem.h"
#include "Engine/Systems/Physics/PhysicsWorld.h"
#include "Engine/Systems/Renderer/Runtime/RenderServices.h"
#include "Engine/Systems/Renderer/Runtime/RenderSettings.h"
#include "Engine/Systems/Scene/Scene.h"
#include "Game/Racing/TrackScenery.h"

#include <glm/gtc/constants.hpp>

#include <algorithm>
#include <cmath>
#include <string>

namespace Game::Racing
{

	namespace
	{

		float Smooth(float t)
		{
			t = std::clamp(t, 0.0f, 1.0f);
			return t * t * (3.0f - 2.0f * t);
		}

		glm::vec3 Flat(const glm::vec3& v, const glm::vec3& fallback)
		{
			glm::vec3 f(v.x, 0.0f, v.z);
			const float l = glm::length(f);
			return l > 1e-3f ? f / l : fallback;
		}

		glm::vec3 Yaw(const glm::vec3& v, float angle)
		{
			const float c = std::cos(angle);
			const float s = std::sin(angle);
			return glm::vec3(v.x * c + v.z * s, v.y, -v.x * s + v.z * c);
		}

		glm::vec3 Shown(const RaceCar& car, float alpha)
		{
			return glm::mix(car.PrevPosition, car.Position, alpha);
		}

		// The heading at the same interpolated moment as Shown (mixing an interpolated position
		// with the latest physics heading makes the chase camera judder).
		glm::vec3 ShownForward(const RaceCar& car, float alpha)
		{
			return glm::slerp(car.PrevRotation, car.Rotation, alpha) * glm::vec3(0.0f, 0.0f, -1.0f);
		}

	} // namespace

	void RaceCamera::SetTimeScale(Engine::Scene& scene, float scale)
	{
		if (std::abs(scale - timeScale) < 0.01f)
		{
			return;
		}

		timeScale = scale;
		scene.DispatchCommand("timescale " + std::to_string(scale));
	}

	void RaceCamera::Cut(Shot next, float duration, int who, bool snap)
	{
		shot = next;
		shotTime = 0.0f;
		shotLength = duration;
		subject = who;
		cut = snap;

		if (!snap)
		{
			// Swing over from wherever the camera is, never a hard cut (crash and takedown cams,
			// and back to the chase after them).
			blendEye = shownEye;
			blendTarget = shownTarget;
			blendFov = shownFov;
			blendTime = 0.0f;
			blendLength = next == Shot::Chase ? 0.5f : 0.6f;
		}

		orbit = static_cast<float>((who * 97) % 360) * 0.0174533f;
	}

	void RaceCamera::Reset(Engine::Scene& scene, RaceDirector& race)
	{
		Cut(Shot::Intro, 5.0f, race.PlayerIndex(), true);
		blendLength = 0.0f;
		view = 0;
		look = glm::vec2(0.0f);
		slow = 0.0f;
		timeScale = 0.0f;
		SetTimeScale(scene, 1.0f);
		smoothForward = race.Player().Forward();
		flash = 0.0f;
		letterbox = 1.0f;
		kick = 0.0f;
		// The camera lives on between races (race time starts again at 0).
		lastTakedownCam = -100.0f;
		speedFeel = 0.0f;
		boostFeel = 0.0f;
		boostPunch = 0.0f;
		wasBoosting = false;
		lag = glm::vec3(0.0f);
		lean = 0.0f;
		race.SetPlayerAutopilot(false);
	}

	void RaceCamera::Release(Engine::Scene& scene)
	{
		SetTimeScale(scene, 1.0f);

		if (auto* render = scene.GetRenderServices(); render && render->Settings)
		{
			auto& effects = render->Settings->Effects;
			effects.ZoomBlur = 0.0f;
			effects.Letterbox = 0.0f;
			effects.Flash = 0.0f;
			render->Settings->MotionBlur.Enabled = false;
			render->Settings->Grade.RetroPixel = 1.0f;
			render->Settings->Grade.Scanlines = 0.0f;
			render->Settings->Grade.ColorLevels = 0;
			render->Settings->Grade.Downscale = 1.0f;
			render->Settings->Grade.Composite = 0.0f;
		}
	}

	void RaceCamera::OnEvent(Engine::Scene& scene, const RaceEvent& event, RaceDirector& race)
	{
		(void)scene;
		const int me = race.PlayerIndex();

		switch (event.Kind)
		{
		case RaceEventKind::Takedown:
			if (event.Car == me && event.Other >= 0 && (shot == Shot::Chase) && race.Time() - lastTakedownCam > 3.0f)
			{
				lastTakedownCam = race.Time();
				Cut(Shot::Takedown, 1.4f, event.Other);
				flash = 0.55f;
				race.SetPlayerAutopilot(true);
			}

			if (event.Car == me || event.Other == me)
			{
				kick = std::min(1.0f, kick + 0.8f);
			}

			break;
		case RaceEventKind::Wrecked:
			if (event.Car == me && shot != Shot::Finish)
			{
				Cut(Shot::Crash, 2.6f, me);
				flash = 0.35f;
				kick = 1.0f;
				crashPitch = 0.34f;
				crashSteered = false;
			}

			break;
		case RaceEventKind::CrashBreaker:
			flash = 0.9f;
			kick = 1.0f;

			break;
		case RaceEventKind::Impact:
			if (event.Car == me || event.Other == me)
			{
				kick = std::min(1.0f, kick + 0.3f + event.Value * 1.1f);
			}

			break;
		case RaceEventKind::TrafficCheck:
			if (event.Car == me)
			{
				// Harder the faster it was hit (the value is the closing speed, m/s).
				kick = 1.0f; // Smashing traffic aside always rattles the camera hard.
			}

			break;
		case RaceEventKind::Shunt:
			if (event.Car == me || event.Other == me)
			{
				kick = std::min(1.0f, kick + 0.45f + std::clamp(event.Value / 50.0f, 0.0f, 0.4f));
			}

			break;
		case RaceEventKind::Respawn:
			if (event.Car == me && shot == Shot::Crash)
			{
				Cut(Shot::Chase, 0.0f, me);
			}

			break;
		default:
			break;
		}
	}

	void RaceCamera::Update(Engine::Scene& scene, RaceDirector& race, float realDt, const CameraInput& input, float shake)
	{
		auto* cameras = scene.GetCameraSystem();
		const float alpha = static_cast<float>(scene.GetTime().Alpha);
		const RaceCar& me = race.Player();
		shotTime += realDt;
		clock += realDt;

		if (input.CycleView)
		{
			view = (view + 1) % ViewCount;
		}

		// The race ending wins over everything.
		if (race.Phase() == RacePhase::Finished && shot != Shot::Finish && shot != Shot::Crash && shot != Shot::Takedown)
		{
			Cut(Shot::Finish, 1e9f, race.PlayerIndex());
			race.SetPlayerAutopilot(true);
		}

		glm::vec3 wantEye = eye;
		glm::vec3 wantTarget = target;
		float wantFov = 70.0f;
		float wantSlow = 0.0f;
		float wantLetterbox = 0.0f;
		const glm::vec3 car = Shown(me, alpha);
		const glm::vec3 nose = Flat(ShownForward(me, alpha), smoothForward);
		// The chase cam looks down the direction of travel more than along the nose, so a drift
		// shows the car hung out sideways (with the nose locked to the camera it looked straight).
		glm::vec3 travel = nose;

		if (glm::length(glm::vec2(me.Velocity.x, me.Velocity.z)) > 6.0f && glm::dot(Flat(me.Velocity, nose), nose) > 0.0f)
		{
			travel = Flat(me.Velocity, nose);
		}

		const float slipShow = me.Drifting ? 0.7f : 0.4f;
		const glm::vec3 heading = Flat(glm::mix(nose, travel, slipShow), nose);
		smoothForward = Flat(glm::mix(smoothForward, heading, 1.0f - std::exp(-realDt * (me.Drifting ? 4.0f : 7.0f))), heading);

		switch (shot)
		{
		case Shot::Intro:
		{
			// Swoop from high ahead of the grid down behind the player.
			const float t = Smooth(shotTime / shotLength);
			const TrackFrame frame = race.GetTrack().Sample(0, me.MainDistance);
			const glm::vec3 start = car + frame.Forward * 45.0f + glm::vec3(0.0f, 22.0f, 0.0f) - frame.Right * 18.0f;
			const glm::vec3 mid = car + frame.Right * 16.0f + glm::vec3(0.0f, 6.0f, 0.0f);
			const glm::vec3 end = car - heading * 7.2f + glm::vec3(0.0f, 2.3f, 0.0f);
			wantEye = t < 0.5f ? glm::mix(start, mid, Smooth(t * 2.0f)) : glm::mix(mid, end, Smooth(t * 2.0f - 1.0f));
			wantTarget = car + frame.Forward * glm::mix(-12.0f, 5.0f, t) + glm::vec3(0.0f, 0.8f, 0.0f);
			wantFov = glm::mix(55.0f, 70.0f, t);
			wantLetterbox = 1.0f - Smooth((t - 0.8f) * 5.0f);
			eye = wantEye;
			target = wantTarget;

			if (shotTime >= shotLength)
			{
				race.BeginCountdown();
				Cut(Shot::Chase, 0.0f, race.PlayerIndex());
				cut = false; // The sweep ends exactly where the chase starts.
			}

			break;
		}
		case Shot::Chase:
		case Shot::Finish:
		{
			look += (input.Look - look) * (1.0f - std::exp(-realDt * 10.0f));
			const float speed = me.Speed();
			const float boosting = boostFeel;

			if (shot == Shot::Finish)
			{
				// Circle the car slowly as it cruises on.
				orbit += realDt * 0.35f;
				wantEye = car + Yaw(heading, orbit) * 9.5f + glm::vec3(0.0f, 2.6f, 0.0f);
				wantTarget = car + glm::vec3(0.0f, 0.7f, 0.0f);
				wantFov = 55.0f;
				wantLetterbox = 1.0f;

				// Never through a wall or into the building behind it.
				if (auto* world = scene.GetPhysicsWorld())
				{
					const glm::vec3 from = car + glm::vec3(0.0f, 1.2f, 0.0f);
					const glm::vec3 to = wantEye - from;
					const float length = glm::length(to);
					Engine::RaycastHit hit;
					Engine::CollisionLayer filter;
					filter.Layer = RaceLayers::Car;
					filter.Mask = RaceLayers::Wall;

					if (length > 0.1f && world->Raycast(from, to / length, length, hit, filter))
					{
						wantEye = from + to / length * std::max(hit.Distance - 0.7f, 1.0f);
					}
				}

				// Around the car, not across it: the straight way to the other side passes through a wall.
				eye = glm::mix(eye, wantEye, 1.0f - std::exp(-realDt * 9.0f));
				target = wantTarget;
				break;
			}

			const float yaw = (input.LookBack ? glm::pi<float>() : 0.0f) + look.x * 2.6f;
			const glm::vec3 back = Yaw(heading, yaw);

			if (view == 2)
			{
				// Bumper: low and fast.
				const glm::vec3 forward = input.LookBack ? -me.Forward() : me.Forward();
				wantEye = car + me.Up() * (me.Tuning.HalfExtents.y * 0.6f + 0.25f) + me.Forward() * (input.LookBack ? -me.Tuning.HalfExtents.z : me.Tuning.HalfExtents.z * 0.5f);
				wantTarget = wantEye + Yaw(forward, look.x * 2.6f) * 20.0f + glm::vec3(0.0f, look.y * 6.0f, 0.0f);
				eye = wantEye;
				target = wantTarget;
				wantFov = 78.0f + speedFeel * 16.0f + boosting * 10.0f + boostPunch * 6.0f;
			}
			else
			{
				// Burnout framing: low and close, the car's tail in the lower middle of the screen with
				// the horizon just under half way. Flat out it homes in (tighter and lower, a wider
				// lens), and boost tucks it in further.
				const float hone = speedFeel * speedFeel;
				const float distance = (view == 0 ? 4.6f : 3.6f) + me.Tuning.HalfExtents.z * 0.85f - hone * 0.9f - boosting * 0.6f;
				const float height = (view == 0 ? 1.35f : 1.05f) + me.Tuning.HalfExtents.y * 0.55f - hone * 0.34f - boosting * 0.12f + look.y * 3.0f;
				wantEye = car - back * distance + glm::vec3(0.0f, height, 0.0f);
				wantTarget = car + back * 7.0f + glm::vec3(0.0f, 0.75f, 0.0f);

				// Keep walls between the camera and the car out of the way.
				if (auto* world = scene.GetPhysicsWorld())
				{
					const glm::vec3 from = car + glm::vec3(0.0f, 1.0f, 0.0f);
					const glm::vec3 to = wantEye - from;
					const float length = glm::length(to);
					Engine::RaycastHit hit;
					Engine::CollisionLayer filter;
					filter.Layer = RaceLayers::Car;
					filter.Mask = RaceLayers::Wall;

					if (length > 0.1f && world->Raycast(from, to / length, length, hit, filter))
					{
						wantEye = from + to / length * std::max(hit.Distance - 0.4f, 1.0f);
					}
				}

				// Trail a little sideways (swinging out wide in a turn, so the car's flank shows)
				// and in height; never along the road, so the car stays the same size on screen.
				const glm::vec3 side = glm::normalize(glm::cross(back, glm::vec3(0.0f, 1.0f, 0.0f)));

				if (cut)
				{
					lag = glm::vec3(0.0f);
					lean = 0.0f;
					eye = wantEye;
				}
				else
				{
					const glm::vec3 moved = eye - wantEye;
					float sideways = glm::dot(moved, side) * std::exp(-realDt * 5.0f);
					sideways = std::clamp(sideways, -1.6f, 1.6f);
					const float y = glm::mix(eye.y, wantEye.y, 1.0f - std::exp(-realDt * 8.0f));
					eye = wantEye + side * sideways;
					eye.y = y;
				}

				// Look a touch into the turn (and into a drift).
				const float yawRate = -glm::dot(me.AngularVelocity, glm::vec3(0.0f, 1.0f, 0.0f));
				const float leanNow = std::clamp(yawRate * 0.9f + (me.Drifting ? me.DriftDirection * 0.8f : 0.0f), -1.5f, 1.5f);
				lean += (leanNow - lean) * (1.0f - std::exp(-realDt * 3.0f));
				target = wantTarget + side * lean;
				wantFov = 66.0f + speedFeel * 20.0f + hone * 8.0f + boosting * 8.0f + boostPunch * 7.0f;
				(void)speed;
			}

			break;
		}
		case Shot::Crash:
		{
			// Circle the wreck. In a crash breaker the whole thing plays in slow motion and the
			// player turns the camera (right mouse drag or the right stick); untouched, it circles.
			const RaceCar& wreck = race.Cars()[static_cast<std::size_t>(subject)];
			const glm::vec3 at = Shown(wreck, alpha);
			const bool breaker = subject == race.PlayerIndex() && race.BreakerOn();
			const glm::vec2 turn = input.Drag * 0.006f + input.Look * realDt * glm::vec2(2.4f, 1.6f);

			if (glm::length(turn) > 1e-4f)
			{
				crashSteered = true;
			}

			orbit += turn.x + (crashSteered ? 0.0f : realDt * 0.55f);
			crashPitch = std::clamp(crashPitch + turn.y, 0.06f, 1.25f);
			const float range = breaker ? 10.5f : 9.0f;
			wantEye = at + glm::vec3(std::cos(orbit) * std::cos(crashPitch), std::sin(crashPitch), std::sin(orbit) * std::cos(crashPitch)) * range +
					  glm::vec3(0.0f, 0.4f, 0.0f);
			wantTarget = at;
			// Dragged by hand it follows tightly; circling on its own it eases.
			eye = cut ? wantEye : glm::mix(eye, wantEye, 1.0f - std::exp(-realDt * (crashSteered ? 14.0f : 6.0f)));
			target = glm::mix(target, wantTarget, 1.0f - std::exp(-realDt * 12.0f));
			wantFov = breaker ? 56.0f : 50.0f;
			wantSlow = breaker || shotTime < 0.8f ? 1.0f : 0.0f;
			wantLetterbox = 1.0f;

			// The car is back on the road about 3 s (real time) after the crash; a crash breaker
			// waits for the blast, the fuse or a respawn.
			if ((shotTime > shotLength && !wreck.Wrecked) || (!breaker && shotTime > 3.2f))
			{
				Cut(Shot::Chase, 0.0f, race.PlayerIndex());
			}

			break;
		}
		case Shot::Takedown:
		{
			// Alongside the victim as it goes, in slow motion; the player drives itself meanwhile.
			const RaceCar& victim = race.Cars()[static_cast<std::size_t>(subject)];
			const glm::vec3 at = Shown(victim, alpha);
			const glm::vec3 travel = Flat(victim.Velocity, heading);
			const glm::vec3 side = glm::normalize(glm::cross(travel, glm::vec3(0.0f, 1.0f, 0.0f)));


			wantEye = at + side * 7.0f + glm::vec3(0.0f, 2.0f, 0.0f) + travel * (4.0f - shotTime * 4.0f);
			eye = glm::mix(eye, wantEye, 1.0f - std::exp(-realDt * 5.0f));
			target = glm::mix(target, at, cut ? 1.0f : 1.0f - std::exp(-realDt * 14.0f));
			wantFov = 46.0f;
			wantSlow = 1.0f;
			wantLetterbox = 1.0f;

			if (shotTime > shotLength)
			{
				race.SetPlayerAutopilot(false);
				Cut(Shot::Chase, 0.0f, race.PlayerIndex());
			}

			break;
		}
		}

		// Time: slow motion eases in and out.
		slow += (wantSlow - slow) * (1.0f - std::exp(-realDt * (wantSlow > slow ? 10.0f : 4.0f)));
		SetTimeScale(scene, glm::mix(1.0f, 0.28f, slow));

		// Shake.
		// Trauma 1.5 power and a ~0.6 s fade: a traffic hit is felt, not a blink (squared, a
		// half-strength knock barely moved the view).
		kick = std::max(0.0f, kick - realDt * 1.6f);
		const float trauma = std::min(1.0f, kick * std::sqrt(kick) + shake);
		const float t = clock;
		// Shake turns the view (the whole picture moves together, so it reads as the camera
		// shaking); moving the camera instead shifted the near car more than the far scenery
		// and made the car itself look like it was shaking. A crash adds a little push too.
		glm::vec3 jitter = glm::vec3(std::sin(t * 61.0f) + std::sin(t * 23.0f), std::sin(t * 53.0f + 1.0f), std::sin(t * 47.0f + 2.0f)) * 0.14f * trauma;
		glm::vec2 turn = glm::vec2(std::sin(t * 31.0f) + 0.6f * std::sin(t * 13.0f + 0.4f), std::sin(t * 27.0f + 1.1f) + 0.6f * std::sin(t * 17.0f)) * 0.042f * trauma;

		// Speed: the smoothed feel that drives FOV, distance, vibration and blur.
		{
			// Comes in early: 100 km/h is already half way, flat out (~180) is all of it.
			const float speedNow = shot == Shot::Chase ? std::clamp((me.Speed() - 8.0f) / 42.0f, 0.0f, 1.0f) : 0.0f;
			speedFeel += (speedNow - speedFeel) * (1.0f - std::exp(-realDt * 2.5f));
			const float boostNow = me.Boosting && shot == Shot::Chase ? 1.0f : 0.0f;
			boostFeel += (boostNow - boostFeel) * (1.0f - std::exp(-realDt * (boostNow > boostFeel ? 5.0f : 2.0f)));

			if (me.Boosting && !wasBoosting && shot == Shot::Chase)
			{
				boostPunch = 1.0f;
			}

			wasBoosting = me.Boosting;
			boostPunch = std::max(0.0f, boostPunch - realDt * 2.5f);
		}

		// Road vibration at speed: small, quick, mostly vertical (the camera rig rattling), not
		// a wobble. Off in the air and in the cinematics.
		if (shot == Shot::Chase && view != 2 && me.Grounded)
		{
			// A fine, quick rattle of the view (fractions of a degree), mostly vertical; boost
			// adds a lower thrum.
			const float amount = speedFeel * speedFeel * 0.0045f + boostFeel * 0.0022f;
			turn += glm::vec2(std::sin(t * 67.0f) * 0.35f + std::sin(t * 41.0f + 0.7f) * 0.3f,
						std::sin(t * 73.0f + 1.3f) * 0.6f + std::sin(t * 47.0f) * 0.4f + boostFeel * std::sin(t * 23.0f) * 0.5f) *
				amount;
		}

		// Tunnels and covered alleys: how enclosed the player is.
		float enclosedNow = 0.0f;

		if (me.Location.Valid)
		{
			const TrackPath& path = race.GetTrack().GetPath(me.Location.Path);
			const auto& sample = path.Samples[static_cast<std::size_t>(me.Location.Index)];
			enclosedNow = (sample.Flags & TrackTunnel) ? 1.0f : 0.0f;
		}

		enclosure += (enclosedNow - enclosure) * (1.0f - std::exp(-realDt * 3.0f));
		fov += (wantFov - fov) * (cut ? 1.0f : 1.0f - std::exp(-realDt * 5.0f));
		letterbox += (wantLetterbox - letterbox) * (1.0f - std::exp(-realDt * 6.0f));
		flash = std::max(0.0f, flash - realDt * 2.5f);

		if (cameras)
		{
			auto& camera = cameras->GetCamera();
			camera.SetClipPlanes(0.15f, 3000.0f);
			// Blend from the previous shot's view.
			glm::vec3 showEye = eye + jitter;
			glm::vec3 showTarget = target + jitter;
			{
				const glm::vec3 look = showTarget - showEye;
				const float reach = glm::length(look);

				if (reach > 0.01f)
				{
					const glm::vec3 forward = look / reach;
					const glm::vec3 right = glm::normalize(glm::cross(forward, glm::vec3(0.0f, 1.0f, 0.0f)) + glm::vec3(1.0e-5f));
					const glm::vec3 up = glm::cross(right, forward);
					showTarget += (right * turn.x + up * turn.y) * reach;
				}
			}
			float showFov = fov;

			if (blendTime < blendLength)
			{
				blendTime += realDt;
				const float s = Smooth(std::clamp(blendTime / blendLength, 0.0f, 1.0f));
				showEye = glm::mix(blendEye, showEye, s);
				showTarget = glm::mix(blendTarget, showTarget, s);
				showFov = glm::mix(blendFov, showFov, s);
			}

			shownEye = showEye;
			shownTarget = showTarget;
			shownFov = showFov;
			camera.SetFieldOfView(showFov);
			camera.LookAt(showEye, showTarget);

			if (cut)
			{
				cameras->RequestCameraCut();
			}
		}

		cut = false;

		if (auto* render = scene.GetRenderServices(); render && render->Settings)
		{
			auto& effects = render->Settings->Effects;
			// Per-pixel motion blur streaks the world a little while the car stays sharp; the
			// speed itself is sold by a radial blur that grows with speed: the middle of the
			// frame (where the car is) stays crisp and the edges streak toward it.
			auto& blur = render->Settings->MotionBlur;
			blur.Enabled = shot == Shot::Chase || shot == Shot::Takedown || shot == Shot::Crash;
			// World-space blur: anything moving fast relative to the world (traffic flashing past,
			// rivals, flying wrecks and debris) streaks by its own motion; the chase camera's own
			// motion only adds a light share, so the road and the player's car stay readable.
			blur.Mode = Swim::Render::MotionBlurMode::Objects;
			blur.Exposure = 0.5f;
			blur.CameraShare = shot == Shot::Chase ? 0.08f + 0.26f * speedFeel + 0.12f * boostFeel : 0.6f;
			blur.Strength = shot == Shot::Chase ? 0.9f : 0.8f;
			blur.MaxBlur = 40.0f;
			blur.Samples = 8;
			// The shader keeps the middle third of the screen sharp (the road ahead and the car), so
			// the corners can streak hard at speed.
			const float edgeSpeed = std::clamp((speedFeel - 0.12f) / 0.88f, 0.0f, 1.0f);
			effects.ZoomBlur = shot == Shot::Chase ? std::pow(edgeSpeed, 1.4f) * 0.085f + boostFeel * 0.07f + boostPunch * 0.05f : 0.0f;
			effects.ZoomCenter = { 0.5f, 0.56f };
			effects.ChromaticAberration = 0.0004f + speedFeel * 0.0008f + boostFeel * 0.0012f; // Light: strong fringing softened the scenery.
			effects.Letterbox = letterbox;
			effects.Flash = flash;
			effects.Vignette = (RaceLookStyle() == 0 ? 0.3f : 0.42f) + 0.12f * boostFeel + 0.2f * slow;
			render->Settings->Grade.Saturation = 1.0f - 0.45f * slow;
			render->Settings->Grade.GrainSeed = static_cast<std::uint32_t>(clock * 30.0f); // Moving grain, like film, not dirt on the lens.
			// The picture (racing_look). 0, the default: a PS2/PS3 console image at full resolution,
			// crisp, with the glow and grade doing the work. 1: the PS2 on a TV, about 380 soft lines
			// rebuilt smooth with composite colour bleed. 2: blocky PS2 pixels, scanlines and dither.
			const float lines = cameras && cameras->GetSurfaceHeight() > 0 ? static_cast<float>(cameras->GetSurfaceHeight()) : 1080.0f;
			auto& grade = render->Settings->Grade;
			const int style = RaceLookStyle();
			grade.RetroPixel = style == 2 ? std::max(1.0f, lines / 448.0f) : 1.0f;
			grade.Scanlines = style == 2 ? 0.3f : 0.0f;
			grade.ColorLevels = style == 2 ? 32u : 0u;
			grade.Downscale = style == 1 ? std::max(1.0f, lines / 380.0f) : 1.0f;
			grade.Composite = style == 1 ? 0.5f : 0.0f;
		}
	}

} // namespace Game::Racing

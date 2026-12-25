#include "Racing/RaceCar.h"

#include "Engine/Components/Light.h"
#include "Engine/Components/MeshRenderer.h"
#include "Engine/Components/ReflectionProbe.h"
#include "Engine/Components/Transform.h"
#include "Engine/Systems/Physics/PhysicsWorld.h"
#include "Engine/Systems/Renderer/Runtime/RenderServices.h"
#include "Engine/Systems/Scene/Scene.h"
#include "Racing/RaceCommands.h"
#include "Racing/RaceFiles.h"
#include "Racing/RacingContent.h"
#include "Racing/TrackScenery.h"

#include <glm/gtc/constants.hpp>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <iostream>

namespace TakedownRush
{

	namespace
	{

		constexpr float Gravity = 9.81f;

		float Approach(float value, float target, float rate)
		{
			return value + (target - value) * (1.0f - std::exp(-rate));
		}

		glm::vec3 Flat(glm::vec3 v)
		{
			v.y = 0.0f;
			return v;
		}

	} // namespace

	glm::quat FrameRotation(const glm::vec3& forward, const glm::vec3& up)
	{
		const glm::vec3 f = glm::normalize(forward);
		const glm::vec3 r = glm::normalize(glm::cross(f, up));
		const glm::vec3 u = glm::cross(r, f);
		return glm::quat_cast(glm::mat3(r, u, -f));
	}

	void RaceCar::Retune(const CarStats& stats)
	{
		const CarTuning before = Tuning;
		Setup.Stats = stats;
		Tuning = MakeTuning(stats, Setup.Style, Setup.CarType);
		Tuning.HalfExtents = before.HalfExtents;
		Tuning.WheelRadius = before.WheelRadius;
		Tuning.RideHeight = before.RideHeight;
		Tuning.Mass = before.Mass;
		Tuning.BoostCapacity = before.BoostCapacity;
	}

	void RaceCar::Create(Engine::Scene& scene, const CarSetup& setup, const TrackFrame& frame, float lateral, float speed)
	{
		Setup = setup;
		Tuning = MakeTuning(setup.Stats, setup.Style, setup.CarType);
		auto* world = scene.GetPhysicsWorld();
		const glm::vec3 he = Tuning.HalfExtents;
		const auto wheels = WheelPositions(setup.Style);

		for (int i = 0; i < 4; ++i)
		{
			wheelLocal[static_cast<std::size_t>(i)] = wheels[static_cast<std::size_t>(i)];
		}

		// Springs: the rays start inside the box; at rest they reach the ground at
		// restLength and can droop `travel` further.
		// The spring's free length includes its static sag, so a car at rest sits at
		// RideHeight (box floor well clear of the road). It used to sag below it and leave
		// the box 4 cm off the asphalt: at speed the body rode on the road and caught seams.
		rayTop = -he.y * 0.3f;
		const float sag = setup.Style == BodyStyle::Monster ? 0.16f : 0.075f;
		restLength = Tuning.RideHeight + rayTop + sag;
		travel = setup.Style == BodyStyle::Monster ? 0.7f : 0.38f;
		springK = Tuning.Mass * Gravity * 0.25f / sag;
		damperC = 2.0f * 0.55f * std::sqrt(springK * Tuning.Mass * 0.25f);

		const glm::vec3 position = frame.Position + frame.Right * lateral + frame.Up * (Tuning.RideHeight + 0.05f);
		Rotation = FrameRotation(frame.Forward, frame.Up);
		Position = PrevPosition = position;
		PrevRotation = Rotation;
		Velocity = frame.Forward * speed;

		if (world)
		{
			material = world->CreateMaterial({ 0.25f, 0.2f, 0.15f });
			Engine::ShapeDesc desc;
			desc.Type = Engine::ShapeType::Box;
			desc.Box.HalfExtents = he * glm::vec3(0.97f, 1.0f, 0.98f);
			shape = world->CreateShape(desc, material);
			Engine::BodyDesc body;
			body.Motion = Engine::MotionType::Dynamic;
			body.Shape = shape;
			body.Pose.Position = position;
			body.Pose.Rotation = Rotation;
			body.Mass = Tuning.Mass;
			body.LinearDamping = 0.0f;
			body.AngularDamping = 0.6f;
			body.Collision.Layer = RaceLayers::Car;
			body.InitialLinearVelocity = Velocity;
			body.HasInitialLinearVelocity = true;
			body.UserData = RaceTags::Car | static_cast<std::uint64_t>(Index);
			Body = world->CreateBody(body);
		}

		if (auto* render = scene.GetRenderServices(); render && render->HasRenderer())
		{
			const CarModel& model = GetCarModel(scene, setup.Style);
			paint = GetCarPaint(scene, setup.Look);
			const auto flags = Swim::Render::RenderObjectFlags::Visible | Swim::Render::RenderObjectFlags::CastShadows;
			BodyEntity = scene.CreateEntity(setup.Name);
			scene.AddComponent<Engine::Transform>(BodyEntity, Engine::Transform(position, glm::vec3(1.0f), Rotation));
			Engine::MeshRenderer renderer;
			renderer.Parts = Dress(model.Body, paint);
			renderer.Flags = flags;
			scene.AddComponent<Engine::MeshRenderer>(BodyEntity, std::move(renderer));
			// Its own reflections: a small probe captured from inside the car (the car itself left
			// out), used only by its pixels; the player's refreshes first.
			Engine::ReflectionProbe probe;
			probe.ObjectProbe = true;
			probe.Dynamic = true;
			probe.CaptureNear = 0.3f;
			probe.Priority = 4.0f;
			probe.Offset = glm::vec3(0.0f, 0.4f, 0.0f);
			// The player's only: every probe is cube faces rendered each frame and a parallax march on
			// its pixels (six cars cost about 1.3 ms of composite at 1080p); rivals take SSR and the sky.
			if (setup.Player)
			{
				scene.AddComponent<Engine::ReflectionProbe>(BodyEntity, probe);
			}
			// Both lamps as one beam, that lights the road well ahead of the car.
			HeadlightEntity = scene.CreateEntity(setup.Name + " headlights");
			scene.AddComponent<Engine::Transform>(HeadlightEntity, Engine::Transform(position, glm::vec3(1.0f), Rotation));
			Engine::Light beam;
			beam.Kind = Engine::LightKind::Spot;
			beam.Color = { 1.0f, 0.93f, 0.8f };
			beam.Intensity = setup.Player ? 5200.0f : 2600.0f;
			beam.Range = setup.Player ? 130.0f : 70.0f;
			beam.InnerCone = 0.16f;
			beam.OuterCone = 0.62f;
			beam.Enabled = false;
			scene.AddComponent<Engine::Light>(HeadlightEntity, beam);
			Damage3d.Begin(scene, setup.Style, std::to_string(Index));

			for (int i = 0; i < 4; ++i)
			{
				const entt::entity wheel = scene.CreateEntity(setup.Name + " wheel");
				scene.AddComponent<Engine::Transform>(wheel, Engine::Transform(position, glm::vec3(1.0f), Rotation));
				Engine::MeshRenderer wheelRenderer;
				wheelRenderer.Parts = Dress(i < 2 ? model.WheelFront : model.WheelRear, paint);
				wheelRenderer.Flags = flags;
				scene.AddComponent<Engine::MeshRenderer>(wheel, std::move(wheelRenderer));
				WheelEntities[static_cast<std::size_t>(i)] = wheel;
			}
		}

		ShowingWreck = false;
		ShowingBrake = false;
	}

	void RaceCar::Destroy(Engine::Scene& scene)
	{
		auto& registry = scene.GetRegistry();

		if (registry.valid(BodyEntity))
		{
			scene.DestroyEntity(BodyEntity);
		}

		if (registry.valid(HeadlightEntity))
		{
			scene.DestroyEntity(HeadlightEntity);
		}

		HeadlightEntity = entt::null;

		for (auto& wheel : WheelEntities)
		{
			if (registry.valid(wheel))
			{
				scene.DestroyEntity(wheel);
			}

			wheel = entt::null;
		}

		BodyEntity = entt::null;

		if (auto* world = scene.GetPhysicsWorld())
		{
			if (Body)
			{
				world->DestroyBody(Body);
			}

			if (shape)
			{
				world->DestroyShape(shape);
			}

			if (material)
			{
				world->DestroyMaterial(material);
			}
		}

		Body = {};
		shape = {};
		material = {};
	}

	float RaceCar::LateralGrip() const
	{
		// Cornering is limited by grip so the car feels planted at 250 km/h instead of darting
		// (it used to allow ~7 g). About 3.2 g, more with Handling: well above the 2.4 g the
		// tracks' corners are laid out for, so there is always room to correct the line.
		// Raised to ~3.9 g: arcade cornering with real margin over the 2.4 g layouts, so a corner
		// taken flat out holds the line instead of feeding the outside wall.
		return 37.0f + std::clamp(Tuning.Grip - 5.0f, 0.0f, 9.0f) * 1.0f;
	}

	float RaceCar::FullLockYaw() const
	{
		const float s = std::abs(ForwardSpeed);
		const float speedFactor = std::clamp(s / 9.0f, 0.0f, 1.0f) * (1.0f - 0.3f * std::clamp(s / Tuning.TopSpeed, 0.0f, 1.0f));
		return std::min(Tuning.TurnRate * speedFactor, LateralGrip() / std::max(s, 1.0f));
	}

	void RaceCar::AddBoost(float amount)
	{
		Boost = std::clamp(Boost + amount * Tuning.BoostFill, 0.0f, 1.0f);
		BurnEarned += Boosting ? amount * Tuning.BoostFill : 0.0f;
	}

	void RaceCar::Suspension(Engine::PhysicsWorld& world, float dt)
	{
		const glm::vec3 up = Up();
		WheelsDown = 0;
		glm::vec3 normals(0.0f);
		Engine::CollisionLayer filter;
		filter.Layer = RaceLayers::Car;
		filter.Mask = RaceLayers::Road | RaceLayers::Floor;

		for (int i = 0; i < 4; ++i)
		{
			const glm::vec3 local(wheelLocal[static_cast<std::size_t>(i)].x, rayTop, wheelLocal[static_cast<std::size_t>(i)].z);
			const glm::vec3 origin = Position + Rotation * local;
			Engine::RaycastHit hit;
			const float maxLength = restLength + travel;
			float& compression = Compression[static_cast<std::size_t>(i)];

			if (world.Raycast(origin, -up, maxLength, hit, filter))
			{
				const float x = restLength - hit.Distance; // Positive: compressed.
				// Damper from the body's own speed at the wheel along the road normal, not from the
				// change in ray length: a ray that crosses a seam or lands after a jump jumps in
				// length in one step, and that spike used to throw the car into the air.
				const glm::vec3 arm = origin - Position;
				const glm::vec3 pointVelocity = Velocity + glm::cross(AngularVelocity, arm);
				const float speed = std::clamp(-glm::dot(pointVelocity, hit.Normal), -4.0f, 4.0f); // Compressing: positive.
				lastHit[static_cast<std::size_t>(i)] = hit.Distance;
				float force = Tuning.Mass * Gravity * 0.25f + springK * x + damperC * speed;
				// Bump stop: never let the body bottom out hard.
				const float stop = Tuning.HalfExtents.y + rayTop + 0.06f; // Just above the box floor.

				if (hit.Distance < stop)
				{
					force += springK * 4.0f * (stop - hit.Distance);
				}

				force = std::clamp(force, 0.0f, Tuning.Mass * Gravity * 1.6f);
				WheelForce[static_cast<std::size_t>(i)] = force;
				world.AddForceAtPosition(Body, up * force, origin, Engine::ForceMode::Force);
				compression = std::clamp(x, -travel, restLength * 0.8f);
				normals += hit.Normal;
				++WheelsDown;
			}
			else
			{
				lastHit[static_cast<std::size_t>(i)] = maxLength;
				WheelForce[static_cast<std::size_t>(i)] = 0.0f;
				compression =Approach(compression, -travel, dt * 10.0f);
			}
		}

		GroundNormal = WheelsDown > 0 ? glm::normalize(normals) : glm::vec3(0, 1, 0);
	}

	float RaceCar::AssistedDriftTurn(const Track& track, const glm::vec3& v, const glm::vec3& n, float into, float speed, float raw, float strength) const
	{
		const auto flat = [&](const glm::vec3& d)
		{
			const glm::vec3 p = d - n * glm::dot(d, n);
			const float l = glm::length(p);
			return l > 1e-4f ? p / l : glm::vec3(0.0f);
		};

		// How fast the road ahead turns at this speed (rad/s, + right).
		const float look = std::clamp(speed * 0.45f, 12.0f, 45.0f);
		const TrackFrame here = track.Sample(Location.Path, Location.Along);
		const TrackFrame ahead = track.Sample(Location.Path, Location.Along + look * 0.5f);
		const TrackFrame further = track.Sample(Location.Path, Location.Along + look);
		const glm::vec3 t0 = flat(here.Forward);
		const glm::vec3 t1 = flat(further.Forward);
		const float bend = std::atan2(glm::dot(glm::cross(t0, t1), n), glm::dot(t0, t1)); // + left.
		const float roadTurn = -bend * std::max(speed, 1.0f) / look;

		// Only a corner earns help: the road ahead has to bend the way the car is drifting, and
		// the help grows with how sharp the bend is (full from ~20 degrees over the look-ahead).
		// A drift on a straight, or flicked against the bend, is the plain drift.
		const float corner = roadTurn * DriftDirection > 0.0f ? glm::smoothstep(0.06f, 0.35f, std::abs(bend)) : 0.0f;
		const float share = std::clamp(strength, 0.0f, 1.0f) * corner;

		if (share <= 0.0f)
		{
			return raw;
		}

		// Held in the lanes: aim the line at a band clear of both barriers, looking ~0.6 s ahead.
		const glm::vec3 side = flat(here.Right);
		const float lateralSpeed = glm::dot(v, side);
		const float room = std::max(0.5f, std::min(here.HalfWidth, ahead.HalfWidth) - Tuning.HalfExtents.x - 2.0f);
		const float predicted = Location.Lateral + lateralSpeed * 0.6f;
		float wantSpeed = 0.0f;

		if (std::abs(predicted) > room)
		{
			wantSpeed = std::clamp((std::copysign(room, predicted) - predicted) * 1.6f, -12.0f, 12.0f);
		}
		else
		{
			wantSpeed = lateralSpeed * 0.6f; // Free to drift across the lanes, gently damped.
		}

		const float correct = std::clamp((wantSpeed - lateralSpeed) / std::max(speed, 10.0f) * 3.0f, -0.9f, 0.9f);
		// The driver's steer tightens (into the drift) or opens (counter-steer) the line by a quarter.
		return glm::mix(raw, roadTurn * (1.0f + 0.25f * into) + correct, share);
	}

	void RaceCar::Drive(Engine::PhysicsWorld& world, float dt, const DriveInput& input, const Track& track)
	{
		const glm::vec3 n = Grounded ? GroundNormal : glm::vec3(0, 1, 0);
		glm::vec3 forward = Forward();
		forward = glm::normalize(forward - n * glm::dot(forward, n));
		const glm::vec3 right = glm::normalize(glm::cross(forward, n));
		glm::vec3 v = Velocity;
		ForwardSpeed = glm::dot(v, forward);
		const float speed = glm::length(v);
		Throttle = input.Throttle;
		Braking = false;
		// Steering winds on over ~0.2 s and unwinds a touch quicker, so the car carves into a
			// turn instead of snapping to a yaw rate.
			// Keyboard steering is all or nothing, so the lock winds on gradually (slower at
			// speed): a tap is a small correction, a hold is a full turn.
			{
				// Linear ramps (an exponential one barely moved on a tap, then kept creeping after
				// the key came up, so every correction overshot): full lock in ~0.15 s slow and
				// ~0.3 s flat out, and back to centre in ~0.1 s.
				const float speedFraction = std::clamp(std::abs(ForwardSpeed) / std::max(Tuning.TopSpeed, 1.0f), 0.0f, 1.0f);
				const float target = std::clamp(input.Steer, -1.0f, 1.0f);
				const bool windingOn = std::abs(target) > std::abs(Steer) && target * Steer >= 0.0f;
				const float windRate = Setup.Player ? glm::mix(7.0f, 3.4f, speedFraction) : 8.0f;
				const float rate = (windingOn ? windRate : 10.0f) * dt;
				Steer += std::clamp(target - Steer, -rate, rate);
				HandsOff = std::abs(input.Steer) < 0.05f ? HandsOff + dt : 0.0f;
			}

		// Boost burns while held and there is any left. Once it runs dry it needs a little in
		// the tank to light again: trickling in while held used to flicker it on and off every
		// frame (a stuttering roar, flame and camera).
		Boosting = input.Boost && !Wrecked && Boost > (Boosting ? 0.0f : 0.06f);

		if (Boosting)
		{
			if (BoostTime <= 0.0f)
			{
				BurnFromFull = Boost > 0.9f;
				BurnEarned = 0.0f;
			}

			Boost = std::max(0.0f, Boost - Tuning.BoostDrain * dt);
			BoostTime += dt;

			// A whole bar burnt in one go, driving dangerously enough to earn half of it back on the
			// way: it lights again from there.
			if (Boost <= 0.0f && BurnFromFull && BurnEarned > 0.5f)
			{
				Boost = 0.5f;
				BurnEarned = 0.0f;
				++BoostChain;
				BoostChained = true;
			}
		}
		else
		{
			BoostTime = 0.0f;
			BoostChain = 0;
		}

		const float top = (Boosting ? Tuning.BoostSpeed : Tuning.TopSpeed) * pace;

		if (Grounded)
		{
			// --- Engine and brakes along the heading ---
			float accel = 0.0f;
			const float throttle = Boosting ? 1.0f : input.Throttle;

			if (throttle > 0.01f && ForwardSpeed > -1.0f)
			{
				// Strong low down, tapering toward the top speed.
				const float ratio = std::clamp(ForwardSpeed / top, 0.0f, 1.2f);
				accel = throttle * (Tuning.Accel * pace) * (1.35f - 0.95f * ratio * ratio); // Punchy off the line and back up to speed after a knock.

				if (Boosting)
				{
					accel += Tuning.BoostAccel * (1.0f - 0.5f * ratio);
				}

				if (ForwardSpeed > top)
				{
					accel = -std::min(8.0f, (ForwardSpeed - top) * 2.0f);
				}
			}

			if (input.Brake > 0.05f)
			{
				if (ForwardSpeed > 1.5f)
				{
					accel -= 30.0f * input.Brake;
					Braking = true;
				}
				else if (throttle < 0.05f)
				{
					// Reverse.
					accel = ForwardSpeed > -14.0f ? -9.0f * input.Brake : 0.0f;
				}
			}

			// Rolling resistance and air drag.
			accel -= (0.35f + 0.00042f * ForwardSpeed * ForwardSpeed) * (ForwardSpeed > 0.0f ? 1.0f : -1.0f) * (std::abs(ForwardSpeed) > 0.2f ? 1.0f : 0.0f);

			if (throttle < 0.05f && input.Brake < 0.05f)
			{
				// Engine braking.
				accel -= 1.6f * glm::clamp(ForwardSpeed / 10.0f, -1.0f, 1.0f);
			}

			// The run-up to a stunt: whoever takes it gets across, however slowly they came.
			if (Location.Valid && !Wrecked && ForwardSpeed > 5.0f && ForwardSpeed < 62.0f && track.GapAhead(Location.Path, Location.Along, 110.0f) >= 0.0f)
			{
				accel = std::max(accel, 42.0f);
			}

			v += forward * accel * dt;

			// --- Drift: start with the button (or a brake stab) while steering at speed ---
			const bool wantsDrift = (input.Drift || (input.Brake > 0.5f && ForwardSpeed > 24.0f)) && std::abs(input.Steer) > 0.3f && ForwardSpeed > 16.0f;

			if (!Drifting && wantsDrift)
			{
				Drifting = true;
				DriftDirection = input.Steer > 0.0f ? 1.0f : -1.0f;
				DriftTime = 0.0f;
			}

			if (Drifting)
			{
				DriftTime += dt;
				const bool holding = input.Drift || (input.Steer * DriftDirection > 0.2f);

				if (!holding || ForwardSpeed < 12.0f || std::abs(SlipAngle) > 1.0f)
				{
					Drifting = false;
					// Grip comes back smoothly, not a snap or a long skate (assisted: quicker, so the
					// exit does not slide on into the outside wall).
					gripRecovery = Setup.Player ? glm::mix(0.45f, 0.75f, DriftAssistStrength()) : 0.45f;
				}
			}

			gripRecovery = std::min(1.0f, gripRecovery + dt * 2.2f);

			// --- Steering: yaw rate around the ground normal ---
			float yawTarget = 0.0f;

			const float gripYaw = LateralGrip() / std::max(std::abs(ForwardSpeed), 1.0f);
			float travelTurn = 0.0f; // Drift: how fast the direction of travel swings (rad/s, + right).

			if (Drifting)
			{
				// Held into the corner at a slip angle: more steer tightens the line and the
				// angle, counter-steer opens both. The travel direction swings at a drift rate
				// a little above grip, and the nose is steered to hold the angle.
				// A smooth, controllable slide: the angle eases in over ~0.4 s to ~18 degrees,
				// ~26 with full steer, ~9 with counter-steer; the line bends only a touch tighter
				// than grip would (it used to throw the car side-on into the wall).
				const float into = std::clamp(Steer * DriftDirection, -1.0f, 1.0f);
				// The drift is a turning tool: the line bends well past what grip allows (half as
				// tight again, nearly double with full steer), while the angle stays moderate
				// (~22-32 degrees) so the car points round the corner rather than side-on.
				// A held drift builds: after ~0.6 s it keeps tightening for another ~1.5 s (up to
				// half as tight again), so a long slide carries round hairpins.
				const float build = 1.0f + 0.5f * std::clamp((DriftTime - 0.6f) / 1.5f, 0.0f, 1.0f);
				travelTurn = DriftDirection * std::min(Tuning.TurnRate * 1.3f * build, gripYaw * (1.45f + 0.5f * into) * build);
				const float ease = std::clamp(DriftTime / 0.35f, 0.0f, 1.0f);
				const float slipTarget = -DriftDirection * (0.38f + 0.18f * into) * (0.9f + 0.1f * build) * ease * ease * (3.0f - 2.0f * ease);

				// Drift assist (the player; Low by default, up to Strong): through a corner the line
				// leans toward the bend ahead and is held off the barriers, so a drift thrown into
				// the corner comes out clean instead of shunting the wall. Straights get none. The
				// driver still tightens or opens it with the steering, and sets the angle.
				const float assist = Setup.Player ? DriftAssistStrength() : 0.0f;

				if (assist > 0.0f && Location.Valid && !Junction && !OwnWay && ForwardSpeed > 12.0f)
				{
					travelTurn = AssistedDriftTurn(track, v, n, into, speed, travelTurn, assist);
				}

				yawTarget = travelTurn + 3.6f * (SlipAngle - slipTarget);
			}
			else
			{
				yawTarget = Steer * FullLockYaw() * (ForwardSpeed < -0.5f ? -1.0f : 1.0f);
			}

			// Positive steer turns right: a negative yaw rate about +Y.
			yawTarget = -yawTarget;

			// Heading assist: hands off the steering, the nose eases back along the road, and
			// for a second after a knock it does so firmly, so a bump never sends the car
			// straight across into the other barrier.
			// (Coming up to a fork there are two roads to be eased along: none of that then.)
			if (!Drifting && Location.Valid && ForwardSpeed > 12.0f && (!OwnWay || BumpTimer > 0.0f))
			{
				glm::vec3 tangent = RoadForward - n * glm::dot(RoadForward, n);
				const float tangentLength = glm::length(tangent);

				if (tangentLength > 1e-3f)
				{
					tangent /= tangentLength;
					const float along = glm::dot(forward, tangent);

					// Only once the steering has been let go for a moment: it used to pull against
					// every small steer (anything under a third of lock), so taps felt dead and
					// then bit all at once.
					if (along > 0.75f)
					{
						const float angle = std::atan2(glm::dot(glm::cross(forward, tangent), n), along);
						const float hands = std::clamp((HandsOff - 0.15f) / 0.35f, 0.0f, 1.0f);
						yawTarget += angle * (BumpTimer > 0.0f ? 3.0f : Junction ? 0.3f : 0.7f) * hands;
					}
				}
			}

			// Wall look-ahead: heading for a barrier within ~0.7 s without steering into it, the
			// nose is eased back along the road and a little away from the wall (every driver).
			if (!Drifting && Location.Valid && ForwardSpeed > 20.0f && !OwnWay)
			{
				const TrackSample& sample = track.GetPath(Location.Path).Samples[static_cast<std::size_t>(Location.Index)];
				glm::vec3 side = sample.Right - n * glm::dot(sample.Right, n);
				glm::vec3 tangent = sample.Forward - n * glm::dot(sample.Forward, n);

				if (glm::length(side) > 1e-3f && glm::length(tangent) > 1e-3f)
				{
					side = glm::normalize(side);
					tangent = glm::normalize(tangent);
					const float lateralSpeed = glm::dot(v, side);
					const float predicted = Location.Lateral + lateralSpeed * 0.7f;
					const bool rightSide = predicted >= 0.0f;
					const bool wall = !(sample.Flags & (rightSide ? TrackNoWallRight : TrackNoWallLeft));
					const float limit = sample.HalfWidth - Tuning.HalfExtents.x - 0.6f;
					const float danger = std::clamp((std::abs(predicted) - limit) / 2.5f, 0.0f, 1.0f);
					const float steerInto = input.Steer * (rightSide ? 1.0f : -1.0f);
					const float along = glm::dot(forward, tangent);

					if (wall && danger > 0.0f && steerInto < 0.3f && along > 0.6f && lateralSpeed * (rightSide ? 1.0f : -1.0f) > 0.0f)
					{
						const float angle = std::atan2(glm::dot(glm::cross(forward, tangent), n), along);
						const float pointing = angle * (rightSide ? 1.0f : -1.0f); // > 0: nose toward the wall.
						yawTarget += (pointing > 0.0f ? angle * 2.5f : 0.0f) * danger + (rightSide ? 0.3f : -0.3f) * danger;
					}
				}
			}

			glm::vec3 w = AngularVelocity;
			float wn = glm::dot(w, n);
			// Spin the drive model did not ask for came from a knock: keep only a third of it.
			const float kick = wn - LastYawSet;

			if (std::abs(kick) > 0.2f)
			{
				BumpTimer = 1.2f;
				BumpKick = kick;
			}

			wn = LastYawSet + kick * 0.35f;
			BumpTimer = std::max(0.0f, BumpTimer - dt);
			glm::vec3 rest = w - n * wn;
			rest *= std::exp(-dt * 6.0f); // Settle pitch and roll.
			const float tumble = glm::length(rest);

			if (tumble > 1.2f)
			{
				rest *= 1.2f / tumble; // Hits jolt the car, they do not flip a driving one.
			}
			// Quick to answer the wheel (the old 5-6.5 rate lagged ~0.2 s behind the steer and
			// made the driver over-correct); a knock still only gets a third of its spin through.
			float newYaw = Approach(wn, yawTarget, dt * (Drifting ? 4.5f : glm::mix(11.0f, 8.5f, std::clamp(speed / Tuning.TopSpeed, 0.0f, 1.0f))));

			// Held against a barrier the car slides along it: nose parallel to the wall and the gap
			// it touched at, both steered smoothly. Left to the contacts, the wheel turned the nose in,
			// the wall threw it out and it was straightened again some fifteen times a second.
			glm::vec3 wallOut(0.0f);
			float wallGap = 0.0f;

			if (WallSide != 0)
			{
				const TrackSample& sample = track.GetPath(Location.Path).Samples[static_cast<std::size_t>(Location.Index)];
				const float side = static_cast<float>(WallSide);
				const glm::vec3 out = (sample.Right - n * glm::dot(sample.Right, n)) * side;
				const glm::vec3 along = sample.Forward - n * glm::dot(sample.Forward, n);
				wallGap = sample.HalfWidth - Location.Lateral * side - WallEdge;
				const bool open = (sample.Flags & (WallSide > 0 ? TrackNoWallRight : TrackNoWallLeft)) != 0;

				if (Drifting && DriftDirection * side > 0.0f)
				{
					Drifting = false; // Nowhere left to swing to.
				}

				if (!Location.Valid || open || Drifting || input.Steer * side < 0.12f || speed < 8.0f || std::abs(wallGap) > 0.45f || glm::length(out) < 1e-3f ||
					glm::length(along) < 1e-3f || glm::dot(forward, along) < 0.3f)
				{
					WallSide = 0; // Steered off it, or the wall ended.
				}
				else
				{
					wallOut = glm::normalize(out);
					const glm::vec3 tangent = glm::normalize(along);
					const float angle = std::atan2(glm::dot(glm::cross(forward, tangent), n), glm::dot(forward, tangent));
					// From what was asked for last, not from what the contact made of it.
					newYaw = Approach(LastYawSet, std::clamp(angle * 7.0f, -2.6f, 2.6f), dt * 14.0f);
					BumpTimer = 0.0f;
					Scrape = std::max(Scrape, 0.55f);
				}
			}

			world.SetAngularVelocity(Body, rest + n * newYaw);
			LastYawSet = newYaw;

			// --- Grip: turn the travel direction toward the heading ---
			glm::vec3 planar = v - n * glm::dot(v, n);
			const float planarSpeed = glm::length(planar);

			if (planarSpeed > 0.5f)
			{
				const glm::vec3 dir = planar / planarSpeed;
				// Driving backwards: align with the tail instead.
				const glm::vec3 heading = glm::dot(dir, forward) >= -0.2f ? forward : -forward;
				SlipAngle = std::atan2(glm::dot(dir, right), std::max(glm::dot(dir, heading), 1e-3f)) * (heading == forward ? 1.0f : -1.0f);
				const float angle = std::acos(std::clamp(glm::dot(dir, heading), -1.0f, 1.0f));
				const float gripRate = glm::mix(1.8f, Tuning.Grip * 0.9f, gripRecovery);
				const float turn = std::min(angle, gripRate * dt);

				if (Drifting)
				{
					// Swing the travel direction round the corner (right turn: negative about n).
					planar = glm::angleAxis(-travelTurn * dt, n) * planar * (1.0f - 0.04f * dt);
				}
				else if (angle > 1e-4f)
				{
					const glm::vec3 axis = glm::cross(dir, heading);
					const float axisLength = glm::length(axis);

					if (axisLength > 1e-5f)
					{
						const glm::vec3 newDir = glm::angleAxis(turn, axis / axisLength) * dir;
						// Scrub: sliding costs a little speed (less while drifting, which should feel fast).
						const float scrub = 1.0f - std::min(0.5f, std::abs(std::sin(angle)) * (Drifting ? 0.25f : 0.9f) * dt);
						planar = newDir * planarSpeed * scrub;
					}
				}

				// Lateral bite at low speed so the car never ice-skates.
				const float lateral = glm::dot(planar, right);
				if (!Drifting)
				{
					planar -= right * lateral * (1.0f - std::exp(-dt * Tuning.Grip * 0.6f));
				}
			}

			if (WallSide != 0)
			{
				const float drag = 1.0f - 0.05f * dt * input.Steer * static_cast<float>(WallSide);
				planar -= wallOut * glm::dot(planar, wallOut);
				planar = planar * drag + wallOut * std::clamp((wallGap - 0.02f) * 5.0f, -0.8f, 0.5f);
			}

			// Barrier assist: near a wall, bleed off the velocity heading into it and turn the
			// car along it, so glancing a barrier costs a little speed instead of the race.
			if (Location.Valid && planarSpeed > 8.0f && WallSide == 0)
			{
				const TrackSample& sample = track.GetPath(Location.Path).Samples[static_cast<std::size_t>(Location.Index)];
				const bool rightSide = Location.Lateral >= 0.0f;
				const bool wall = !(sample.Flags & (rightSide ? TrackNoWallRight : TrackNoWallLeft));
				const float edge = sample.HalfWidth - std::abs(Location.Lateral);

				if (wall && edge < (OwnWay ? 1.4f : 3.0f))
				{
					const glm::vec3 outward = glm::normalize(sample.Right - n * glm::dot(sample.Right, n)) * (rightSide ? 1.0f : -1.0f);
					const float into = glm::dot(planar, outward);
					const float strength = std::clamp(1.0f - edge / 3.0f, 0.0f, 1.0f);

					if (into > 0.0f)
					{
						const float speedBefore = glm::length(planar);
						planar -= outward * into * strength * (1.0f - std::exp(-dt * 7.0f));
						const float l = glm::length(planar);
						planar = l > 1e-3f ? planar / l * speedBefore * (1.0f - 0.02f * strength * dt) : planar;
					}

					// Swing the nose parallel so the next frame does not drive straight back in.
					const float noseIn = glm::dot(forward, outward);

					// In proportion to the angle, and not remembered as drive yaw (LastYawSet), so it
					// fades as the nose comes parallel instead of carrying on across the road.
					if (noseIn > 0.05f && !Drifting && !OwnWay)
					{
						const float swing = std::min(std::asin(std::min(noseIn, 1.0f)) * strength * 3.5f, 1.6f) * (rightSide ? 1.0f : -1.0f);
						world.SetAngularVelocity(Body, rest + n * (newYaw + swing));
						LastYawSet = newYaw + swing; // Ours, not a knock.
					}
				}
			}

			// Riding a wall on a straight with no steer into it: drift gently back off it, the way
			// a good driver would, so a barrier never becomes a groove the car is stuck in.
			if (Location.Valid && planarSpeed > 10.0f && WallSide == 0 && !OwnWay)
			{
				const TrackSample& sample = track.GetPath(Location.Path).Samples[static_cast<std::size_t>(Location.Index)];
				const bool rightSide = Location.Lateral >= 0.0f;
				const bool wall = !(sample.Flags & (rightSide ? TrackNoWallRight : TrackNoWallLeft));
				const float edge = sample.HalfWidth - std::abs(Location.Lateral) - Tuning.HalfExtents.x;
				const float steerOut = input.Steer * (rightSide ? 1.0f : -1.0f);
				const glm::vec3 ahead = track.Sample(Location.Path, Location.Along + 40.0f).Forward;

				// Everywhere (fully on straights, half in bends), for every driver.
				const float straight = glm::dot(ahead, sample.Forward) > 0.99f ? 1.0f : 0.5f;

				// A nudge you barely notice: about a metre a second off the wall, eased in.
				if (wall && edge < 2.0f && steerOut < 0.3f && !Drifting)
				{
					const glm::vec3 inward = glm::normalize(sample.Right - n * glm::dot(sample.Right, n)) * (rightSide ? -1.0f : 1.0f);
					const float away = glm::dot(planar, inward);
					const float closeness = std::clamp((2.0f - edge) / 2.0f, 0.0f, 1.0f);
					const float want = 1.2f * (straight > 0.9f ? 1.0f : 0.4f) * closeness * closeness;

					if (away < want)
					{
						planar += inward * (want - away) * (1.0f - std::exp(-dt * 1.5f));
					}
				}
			}

			float normalSpeed = glm::dot(v, n);
			const bool onJump = Location.Valid && (track.GetPath(Location.Path).Samples[static_cast<std::size_t>(Location.Index)].Flags & TrackJump);

			// Glued down: speed away from the road bleeds off fast (except off a jump's lip), so
			// a seam, a kerb or a shunt never pops the car into the air.
			if (normalSpeed > 0.0f && !onJump)
			{
				normalSpeed *= std::exp(-dt * 12.0f);
			}

			v = planar + n * normalSpeed;

			// Downforce keeps the car planted over crests and gives it weight at speed.
			world.AddForce(Body, -n * Tuning.Mass * std::min(speed * speed * 0.0012f, 5.0f), Engine::ForceMode::Force);
		}
		else
		{
			// --- In the air: a little yaw control and auto-levelling toward the road's up ---
			SlipAngle *= std::exp(-dt * 2.0f);
			const TrackFrame frame = track.Sample(Location.Path, Location.Along);
			const glm::vec3 targetUp = glm::normalize(frame.Up * 0.7f + glm::vec3(0, 0.3f, 0));
			const glm::vec3 up = Up();
			const glm::vec3 correction = glm::cross(up, targetUp) * 2.6f;
			glm::vec3 w = AngularVelocity;
			w = w * std::exp(-dt * 1.2f) + correction * dt * 6.0f;
			w += glm::vec3(0, -Steer * 1.2f * dt * 3.0f, 0);
			world.SetAngularVelocity(Body, w);
			LastYawSet = glm::dot(w, Up());

			if (Boosting)
			{
				v += Forward() * Tuning.BoostAccel * 0.4f * dt;
			}

			// Skimming a crest (no jump here, road just below): extra gravity so the car
			// settles back on instead of floating off like a paper dart.
			bool jumpNear = (frame.Flags & TrackJump) != 0;

			for (float back = 10.0f; back <= 60.0f && !jumpNear; back += 10.0f)
			{
				jumpNear = (track.Sample(Location.Path, Location.Along - back).Flags & TrackJump) != 0;
			}
			if (!jumpNear && Location.Valid && Location.Height < 2.5f && AirTime < 0.6f)
			{
				v.y -= Gravity * 1.5f * dt;
			}

			// Off a lip at full boost it would fly a quarter of a kilometre, over the landing, through
			// whatever spans the road and into the next bend: no higher than comes down in time.
			if (jumpNear && !FlightSet && Location.Valid && AirTime < 0.25f)
			{
				const TrackPath& road = track.GetPath(Location.Path);

				for (float back = 0.0f; back <= 24.0f && !FlightSet; back += road.Spacing)
				{
					const float lip = road.Closed ? std::fmod(Location.Along - back + road.Length, road.Length) : std::max(Location.Along - back, 0.0f);

					if (track.Sample(Location.Path, lip).Flags & TrackJump)
					{
						FlightSet = true;
						v.y = track.LimitRise(Location.Path, lip, glm::length(Flat(v)), v.y);
					}
				}
			}
		}

		world.SetLinearVelocity(Body, v);
		Velocity = v;

		// A fake gearbox for the engine note: rpm climbs through each gear.
		// Shifts have a little slack, so a speed sitting on a shift point (or a knock across it)
		// does not flip the note between gears every frame.
		const float gears[] = { 0.0f, 14.0f, 26.0f, 38.0f, 50.0f, 62.0f, 100.0f };
		const float s = std::abs(ForwardSpeed);
		gear = std::clamp(gear, 0, 5);

		while (gear < 5 && s > gears[gear + 1])
		{
			++gear;
		}

		while (gear > 0 && s < gears[gear] - 3.0f)
		{
			--gear;
		}

		const float within = std::clamp((s - gears[gear]) / (gears[gear + 1] - gears[gear]), 0.0f, 1.0f);
		const float target = Grounded ? std::clamp(0.25f + 0.75f * within, 0.0f, 1.0f) : std::max(EngineRpm, 0.85f * input.Throttle + 0.1f);
		EngineRpm = Approach(EngineRpm, input.Throttle > 0.05f || Boosting ? target : target * 0.7f, dt * 8.0f);
	}

	void RaceCar::UpdateTrack(const Track& track)
	{
		// Follow the path the car is on; switch when another path fits clearly better.
		TrackLocation location = Location.Valid ? track.LocateOnPath(FollowPath, Position, Location.Index - 12, 28) : TrackLocation{};

		if (!location.Valid || std::abs(location.Lateral) > track.GetPath(FollowPath).Samples[static_cast<std::size_t>(location.Index)].HalfWidth + 6.0f)
		{
			location = track.Locate(Position, Location.Valid ? &Location : nullptr);
		}

		if (location.Valid)
		{
			if (location.Path != FollowPath)
			{
				// A branch that ended back on the main loop, or a branch entered.
				FollowPath = location.Path;
			}

			// Where another road runs under the car too: it belongs to the one it is further inside of,
			// at once. (It used to stay with the old one until it was 6 m off its edge, and all that way
			// the steering help pulled it back.)
			Junction = false;
			OwnWay = Setup.Player && track.NearFork(location);
			const TrackLocation other = track.OtherRoad(location, Position);
			const auto sampleOf = [&](const TrackLocation& on) -> const TrackSample& { return track.GetPath(on.Path).Samples[static_cast<std::size_t>(on.Index)]; };

			if (other.Valid)
			{
				const float outside = std::max(std::abs(location.Lateral) - sampleOf(location).HalfWidth, 0.0f);
				const float otherOutside = std::max(std::abs(other.Lateral) - sampleOf(other).HalfWidth, 0.0f);
				Junction = otherOutside < 4.0f;

				if (otherOutside + 0.2f < outside)
				{
					location = other;
					FollowPath = other.Path;
				}
			}

			RoadForward = sampleOf(location).Forward;

			if (Junction && other.Valid && glm::dot(Forward(), sampleOf(other).Forward) > glm::dot(Forward(), RoadForward))
			{
				RoadForward = sampleOf(other).Forward;
			}

			// On a branch, near its end: hand back to the main loop.
			if (FollowPath > 0)
			{
				const auto& branch = track.GetPath(FollowPath);

				if (location.Along > branch.Length - 4.0f)
				{
					const auto main = track.Locate(Position, nullptr);

					if (main.Valid && main.Path == 0)
					{
						location = main;
						FollowPath = 0;
					}
				}
			}

			Location = location;
			MainDistance = location.MainDistance;
		}
	}

	void RaceCar::FixedStep(Engine::Scene& scene, const Track& track, float dt, const DriveInput& input, float time)
	{
		auto* world = scene.GetPhysicsWorld();

		if (!world || !Body)
		{
			return;
		}

		PrevPosition = Position;
		PrevRotation = Rotation;
		PreStepVelocity = Velocity;
		Engine::PhysicsPose pose;
		world->GetBodyPose(Body, pose);
		Position = pose.Position;
		Rotation = glm::normalize(pose.Rotation);
		world->GetLinearVelocity(Body, Velocity);
		world->GetAngularVelocity(Body, AngularVelocity);
		ImpactDelta = Velocity - PreStepVelocity;
		const float liftDelta = Velocity.y - PreStepVelocity.y;
		ImpactDelta.y = 0.0f;
		UpdateTrack(track);

		// A real knock dents the body where it landed; a hard one breaks the glass on that side.
		if (const float knock = glm::length(ImpactDelta); knock > 4.5f && !Wrecked && time - LastDent > 0.2f)
		{
			LastDent = time;
			const glm::vec3 shove = glm::inverse(Rotation) * (ImpactDelta / knock);
			const glm::vec3 half = (Damage3d.Max() - Damage3d.Min()) * 0.5f;
			const glm::vec3 centre = (Damage3d.Max() + Damage3d.Min()) * 0.5f;
			const glm::vec3 a = glm::abs(shove) / glm::max(half, glm::vec3(0.05f));
			const glm::vec3 struck = centre - shove / std::max({ a.x, a.y, a.z, 1e-4f });
			const float depth = std::clamp((knock - 4.5f) * 0.012f, 0.03f, 0.2f);
			Damage3d.Hit(struck + glm::vec3(0.0f, half.y * 0.25f, 0.0f), shove * depth, knock > 12.0f, static_cast<std::uint32_t>(Index * 977 + Wrecks * 31 + static_cast<int>(time * 10.0f)));
		}

		// Debug (racing_log 2): knocks that spun the car, and where it was pointing on the road.
		if (RaceLogLevel() >= 2 && !Wrecked && BumpTimer > 1.15f && time - BumpLogged > 0.25f && Location.Valid)
		{
			BumpLogged = time;
			const TrackSample& sample = track.GetPath(Location.Path).Samples[static_cast<std::size_t>(Location.Index)];
			const glm::vec3 f = Forward();
			const float heading = std::atan2(glm::dot(glm::cross(f, sample.Forward), glm::vec3(0, 1, 0)), glm::dot(f, sample.Forward));
			std::cout << "[Racing] bump " << Setup.Name << " t " << time << " kick " << BumpKick << " heading " << glm::degrees(heading) << " lateral "
					  << Location.Lateral << " half " << sample.HalfWidth << " speed " << glm::length(Velocity) << " steer " << Steer << std::endl;
		}

		// Debug (racing_log 2): a sudden stop (a snag), with where it happened and what was touched.
		if (RaceLogLevel() >= 2 && !Wrecked && glm::length(Flat(PreStepVelocity)) - glm::length(Flat(Velocity)) > 10.0f && time - LaunchLogged > 0.25f)
		{
			LaunchLogged = time;
			Engine::ShapeDesc probe;
			probe.Type = Engine::ShapeType::Box;
			probe.Box.HalfExtents = Tuning.HalfExtents + glm::vec3(0.3f);
			std::array<Engine::OverlapHit, 16> hits{};
			Engine::CollisionLayer all;
			all.Layer = RaceLayers::Car;
			all.Mask = 0xffffffffu;
			const std::size_t count = world->Overlap(probe, { Position, Rotation }, hits, all);
			std::cout << "[Racing] stop " << Setup.Name << " t " << time << " from " << glm::length(Flat(PreStepVelocity)) << " to " << glm::length(Flat(Velocity))
					  << " path " << Location.Path << " along " << Location.Along << " main " << Location.MainDistance << " lateral " << Location.Lateral << " height "
					  << Location.Height << " pos " << Position.x << ',' << Position.y << ',' << Position.z << " touching";

			for (std::size_t h = 0; h < count && h < hits.size(); ++h)
			{
				const std::uint64_t tag = hits[h].UserData;
				std::cout << ' ' << ((tag & RaceTags::Mask) >> 40) << ':' << (tag & 0xffffffffull);
			}

			std::cout << std::endl;
		}

		// Debug (racing_log 2): report any step that throws the car upward, with what pushed it.
		if (RaceLogLevel() >= 2 && !Wrecked && liftDelta > 2.0f && time - LaunchLogged > 0.25f)
		{
			LaunchLogged = time;
			const TrackSample* sample = Location.Valid ? &track.GetPath(Location.Path).Samples[static_cast<std::size_t>(Location.Index)] : nullptr;
			std::cout << "[Racing] launch " << Setup.Name << " t " << time << " dvy " << liftDelta << " vy " << Velocity.y << " speed " << glm::length(PreStepVelocity)
					  << " hdelta " << glm::length(ImpactDelta) << " wheels " << WheelsDown << " air " << AirTime << " drift " << Drifting << " springs " << WheelForce[0]
					  << ',' << WheelForce[1] << ',' << WheelForce[2] << ',' << WheelForce[3] << " path " << Location.Path << " along " << Location.Along << " lateral "
					  << Location.Lateral << " height " << Location.Height << " flags " << (sample ? static_cast<int>(sample->Flags) : -1) << '\n';

			// What is touching the car: tag kind (1 road, 2 wall, 3 car, 4 traffic, 5 debris, 6 floor) and index.
			Engine::ShapeDesc probe;
			probe.Type = Engine::ShapeType::Box;
			probe.Box.HalfExtents = Tuning.HalfExtents + glm::vec3(0.3f);
			std::array<Engine::OverlapHit, 16> hits{};
			Engine::CollisionLayer all;
			all.Layer = RaceLayers::Car;
			all.Mask = 0xffffffffu;
			const std::size_t count = world->Overlap(probe, { PrevPosition, PrevRotation }, hits, all);
			std::cout << "[Racing]   touching";

			for (std::size_t h = 0; h < count && h < hits.size(); ++h)
			{
				const std::uint64_t tag = hits[h].UserData;
				std::cout << ' ' << ((tag & RaceTags::Mask) >> 40) << ':' << (tag & 0xffffffffull);
			}

			std::cout << '\n';
		}
		RespawnShield = std::max(0.0f, RespawnShield - dt);

		// A bump from a car, traffic or a kerb can throw the box upward; a driving car keeps
		// its wheels on the road (only a wreck or a jump's lip sends it flying).
		if (!Wrecked && Grounded && liftDelta > 1.5f)
		{
			const bool onJump = Location.Valid && (track.GetPath(Location.Path).Samples[static_cast<std::size_t>(Location.Index)].Flags & TrackJump);

			if (!onJump)
			{
				Velocity.y = PreStepVelocity.y + 1.5f;
				world->SetLinearVelocity(Body, Velocity);
			}
		}

		// Wall grind: a glancing hit on a barrier slides the car along it instead of bouncing it
		// off toward the far side. The rebound is taken out, most of the lost speed is given back
		// along the road, and the nose is turned parallel by rotating the body (not by a spin,
		// which carried on past parallel). Near head-on hits are left to the wreck rules.
		if (!Wrecked && Location.Valid && glm::length(Flat(PreStepVelocity)) > 8.0f)
		{
			const TrackSample& sample = track.GetPath(Location.Path).Samples[static_cast<std::size_t>(Location.Index)];
			const bool rightSide = Location.Lateral >= 0.0f;
			const bool wall = !(sample.Flags & (rightSide ? TrackNoWallRight : TrackNoWallLeft));
			const float edge = sample.HalfWidth - std::abs(Location.Lateral);
			glm::vec3 inward = Flat(sample.Right) * (rightSide ? -1.0f : 1.0f);
			glm::vec3 tangent = Flat(sample.Forward);

			if (wall && edge < Tuning.HalfExtents.z + 1.2f && glm::length(inward) > 1e-3f && glm::length(tangent) > 1e-3f)
			{
				inward = glm::normalize(inward);
				tangent = glm::normalize(tangent);
				const glm::vec3 before = Flat(PreStepVelocity);
				const float intoBefore = -glm::dot(before, inward);
				const float alongBefore = glm::dot(before, tangent);
				const bool hit = glm::dot(ImpactDelta, inward) > 0.4f;

				if (hit && alongBefore > 0.0f && intoBefore < alongBefore * 1.1f)
				{
					glm::vec3 flat = Flat(Velocity);
					const float along = std::max(glm::dot(flat, tangent), alongBefore * 0.94f);
					const float away = std::min(glm::dot(flat, inward), 1.0f);
					Velocity = tangent * along + inward * away + glm::vec3(0, Velocity.y, 0);
					world->SetLinearVelocity(Body, Velocity);

					const glm::vec3 f = Flat(Forward());

					if (WallSide != 0)
					{
						WallEdge = std::min(WallEdge + 0.02f, edge + 0.05f); // Still rubbing: a touch further off.
					}
					else if (glm::length(f) > 1e-3f)
					{
						const glm::vec3 fn = glm::normalize(f);
						const float angle = std::atan2(glm::dot(glm::cross(fn, tangent), glm::vec3(0, 1, 0)), glm::dot(fn, tangent));

						if (std::abs(angle) < 1.2f)
						{
							// Turned toward parallel over about a fifth of a second, not snapped there in
							// one step (that read as a teleport).
							const float yaw = std::clamp(angle * 5.0f, -3.0f, 3.0f);
							AngularVelocity.y = yaw;
							world->SetAngularVelocity(Body, AngularVelocity);
							LastYawSet = yaw;
							BumpTimer = 1.2f;
							Scrape = std::max(Scrape, 0.8f);
							const int touched = rightSide ? 1 : -1;
							WallSide = Grounded && (!Drifting || DriftDirection * static_cast<float>(touched) > 0.0f) ? touched : 0; // Drive takes it from here.
							WallEdge = edge;
						}
					}
				}
			}
		}

		if (Wrecked)
		{
			WreckTime += dt;
			Boosting = false;
			Drifting = false;

			// Held down to the road: extra weight, and no climbing faster than a hop (ramps,
			// kerbs and other cars kept launching wrecks over the buildings).
			world->AddForce(Body, glm::vec3(0.0f, -15.0f * Tuning.Mass, 0.0f), Engine::ForceMode::Force);

			if (Velocity.y > 3.5f)
			{
				world->SetLinearVelocity(Body, glm::vec3(Velocity.x, 3.5f, Velocity.z));
			}

			// Aftertouch: the driver nudges the tumbling wreck into rivals.
			// (Through the crash breaker's fuse; the blast and a respawn end it.)
			if (Setup.Player && std::abs(input.Steer) > 0.1f && WreckTime < 2.0f)
			{
				glm::vec3 side = glm::normalize(glm::cross(glm::length(Velocity) > 1.0f ? glm::normalize(Velocity) : Forward(), glm::vec3(0, 1, 0)));

				if (const glm::vec3 screen(input.WreckRight.x, 0.0f, input.WreckRight.z); glm::length(screen) > 0.1f)
				{
					side = glm::normalize(screen);
				}

				world->AddForce(Body, side * input.Steer * 13.0f * Tuning.Mass, Engine::ForceMode::Force);
			}

			EngineRpm = Approach(EngineRpm, 0.0f, dt * 2.0f);
			return;
		}

		Suspension(*world, dt);
		const bool wasGrounded = Grounded;
		Grounded = WheelsDown >= 2;
		JustLanded = false;

		if (Grounded)
		{
			if (!wasGrounded && AirTime > 0.2f)
			{
				LastAirTime = AirTime;
				JustLanded = true;
			}

			AirTime = 0.0f;
			FlightSet = false;
		}
		else
		{
			AirTime += dt;
		}

		const float forwardBefore = ForwardSpeed;
		Drive(*world, dt, input, track);

		// Facing the wrong way while trying to drive on (spun by a hit, a botched drift): after
		// a moment, swing round to face the race, keeping any speed along the road.
		if (Grounded && Location.Valid && input.Brake < 0.3f)
		{
			const glm::vec3 tangent = Flat(track.GetPath(Location.Path).Samples[static_cast<std::size_t>(Location.Index)].Forward);
			const glm::vec3 nose = Flat(Forward());

			if (glm::length(tangent) > 1e-3f && glm::length(nose) > 1e-3f)
			{
				const glm::vec3 t = glm::normalize(tangent);
				const glm::vec3 f = glm::normalize(nose);
				const float angle = std::atan2(glm::dot(glm::cross(f, t), glm::vec3(0, 1, 0)), glm::dot(f, t));
				WrongWay = std::abs(angle) > 1.75f ? WrongWay + dt : (std::abs(angle) < 0.35f ? 0.0f : WrongWay);

				if (WrongWay > 0.5f)
				{
					// Eased: quick from far round, slowing as it lines up.
					const float rate = std::min(2.6f, 0.8f + std::abs(angle) * 1.0f);
					const float step = std::copysign(std::min(std::abs(angle), rate * dt), angle == 0.0f ? 1.0f : angle);
					const glm::quat turn = glm::angleAxis(step, glm::vec3(0, 1, 0));
					Rotation = glm::normalize(turn * Rotation);
					world->SetBodyPose(Body, { Position, Rotation });
					// Speed going backwards along the road is dropped; speed along it is kept.
					glm::vec3 flat = Flat(Velocity);
					const float along = std::max(glm::dot(flat, t), 0.0f);
					Velocity = t * along + (flat - t * glm::dot(flat, t)) * 0.5f + glm::vec3(0, Velocity.y, 0);
					world->SetLinearVelocity(Body, Velocity);
					AngularVelocity = glm::vec3(0.0f);
					world->SetAngularVelocity(Body, AngularVelocity);
					LastYawSet = 0.0f;
					Drifting = false;
				}
			}
		}
		LongAccel = Approach(LongAccel, (ForwardSpeed - forwardBefore) / std::max(dt, 1e-4f), dt * 6.0f);

		// Tipped over: give it a moment, then call it a wreck.
		if (glm::dot(Up(), glm::vec3(0, 1, 0)) < 0.25f && Grounded == false && Speed() < 10.0f)
		{
			UpsideDown += dt;
		}
		else if (glm::dot(Up(), glm::vec3(0, 1, 0)) < 0.1f)
		{
			UpsideDown += dt;
		}
		else
		{
			UpsideDown = 0.0f;
		}

		if (UpsideDown > 1.4f)
		{
			Wreck(scene, WreckCause::Rolled, glm::vec3(0.0f), time);
		}

		// Off the road (through a gap, over a barrier) or fallen.
		if (Location.Valid)
		{
			const float halfWidth = track.GetPath(Location.Path).Samples[static_cast<std::size_t>(Location.Index)].HalfWidth;

			if (std::abs(Location.Lateral) > halfWidth + 14.0f || Location.Height < -12.0f)
			{
				Wreck(scene, WreckCause::OffTrack, glm::vec3(0.0f), time);
			}
		}

		// Stuck against something while trying to drive.
		if ((input.Throttle > 0.3f || input.Brake > 0.3f) && Speed() < 1.5f)
		{
			StuckTime += dt;
		}
		else
		{
			StuckTime = std::max(0.0f, StuckTime - dt * 2.0f);
		}
	}

	void RaceCar::Wreck(Engine::Scene& scene, WreckCause cause, const glm::vec3& push, float time)
	{
		if (Wrecked || (Invulnerable && cause != WreckCause::Eliminated))
		{
			return;
		}

		Wrecked = true;
		WreckTime = 0.0f;
		Cause = cause;
		++Wrecks;
		Drifting = false;
		Boosting = false;
		Scrape = 0.0f;
		(void)time;

		if (auto* world = scene.GetPhysicsWorld(); world && Body)
		{
			// Throw it: a hop, along the push, spinning. Kept low, so the wreck tumbles down the
			// road among the traffic instead of sailing over it.
			const float speed = Speed();
			glm::vec3 impulse = push + glm::vec3(0, std::min(1.5f + speed * 0.04f, 3.5f), 0);
			world->AddForce(Body, impulse, Engine::ForceMode::VelocityChange);
			const glm::vec3 spin = glm::vec3(0.5f - static_cast<float>((Index * 37 + Wrecks * 11) % 10) / 10.0f, 0.6f, 0.3f) * (3.0f + speed * 0.08f);
			world->SetAngularVelocity(Body, AngularVelocity + Rotation * spin);
		}

		// Crumple it where it was hit, every window out.
		if (Damage3d.Max().x > Damage3d.Min().x)
		{
			const glm::vec3 shoved = glm::length(Flat(ImpactDelta)) > 1.0f ? ImpactDelta : (glm::length(push) > 0.1f ? push : -Velocity);
			const float strength = std::clamp(glm::length(PreStepVelocity) / 40.0f, 0.3f, 1.0f);
			Damage3d.Wreck(glm::inverse(Rotation) * shoved, strength, static_cast<std::uint32_t>(Index * 131 + Wrecks * 7));
		}

		SetVisual(scene, true, false);
	}

	void RaceCar::AddGlass(const std::vector<GlassBit>& bits)
	{
		for (const GlassBit& bit : bits)
		{
			if (GlassBits.size() >= 160)
			{
				break;
			}

			GlassBit world;
			world.Position = Position + Rotation * bit.Position;
			world.Velocity = PreStepVelocity * 0.8f + Rotation * bit.Velocity;
			world.Size = bit.Size;
			GlassBits.push_back(world);
		}
	}

	void RaceCar::Launch(Engine::Scene& scene, float speed)
	{
		Velocity = Forward() * speed;
		PreStepVelocity = Velocity;
		ForwardSpeed = speed;

		if (auto* world = scene.GetPhysicsWorld(); world && Body)
		{
			world->SetLinearVelocity(Body, Velocity);
		}
	}

	void RaceCar::Respawn(Engine::Scene& scene, const Track& track, float time, std::span<const glm::vec3> avoid, float lead, float step)
	{
		(void)time;
		auto* world = scene.GetPhysicsWorld();
		// Like the arcade crash racers: back on the road a little past the crash, facing the
		// race, in a lane going our way (never the oncoming side), the one with the most open
		// road ahead, already rolling.
		const int path = Location.Valid ? Location.Path : 0;
		float along = Location.Valid ? Location.Along + lead : 0.0f;
		TrackFrame frame = track.Sample(path, along);
		float lateral = 0.0f;

		for (int attempt = 0; attempt < 6; ++attempt)
		{
			// Never inside a jump's flight path: walk on (or back, for a warp from behind) a bit.
			for (int k = 0; k < 60 && (frame.Flags & (TrackJump | TrackGap)); ++k)
			{
				along += step < 0.0f ? -10.0f : 10.0f;
				frame = track.Sample(path, along);
			}

			std::vector<float> lanes;

			if (path == 0)
			{
				for (int lane = 0; lane < track.GetLanesPerSide(); ++lane)
				{
					lanes.push_back(std::min(track.LaneOffset(lane), frame.HalfWidth - Tuning.HalfExtents.x - 1.0f));
				}
			}

			if (lanes.empty())
			{
				lanes.push_back(0.0f);
			}

			// How far ahead each lane is clear of traffic.
			float bestRoom = -1.0f;

			for (const float offset : lanes)
			{
				float room = 60.0f;

				for (const glm::vec3& p : avoid)
				{
					const glm::vec3 rel = p - (frame.Position + frame.Right * offset);
					const float ahead = glm::dot(rel, frame.Forward);
					const float across = glm::dot(rel, frame.Right);

					if (std::abs(across) < 3.0f && std::abs(rel.y) < 6.0f && ahead > -12.0f && ahead < room)
					{
						room = std::max(ahead, 0.0f);
					}
				}

				if (room > bestRoom)
				{
					bestRoom = room;
					lateral = offset;
				}
			}

			if (bestRoom >= 30.0f)
			{
				break;
			}

			along += step;
			frame = track.Sample(path, along);
		}

		const glm::vec3 position = frame.Position + frame.Right * lateral + frame.Up * (Tuning.RideHeight + 0.15f);
		const glm::quat rotation = FrameRotation(frame.Forward, frame.Up);
		const float speed = std::clamp(frame.MaxSpeed * 0.6f, 22.0f, 40.0f);

		if (world && Body)
		{
			world->SetBodyPose(Body, { position, rotation });
			world->SetLinearVelocity(Body, frame.Forward * speed);
			world->SetAngularVelocity(Body, glm::vec3(0.0f));
		}

		LastYawSet = 0.0f;
		BumpTimer = 0.0f;

		Position = PrevPosition = position;
		Rotation = PrevRotation = rotation;
		Velocity = frame.Forward * speed;
		Wrecked = false;
		WreckTime = 0.0f;
		UpsideDown = 0.0f;
		StuckTime = 0.0f;
		RespawnShield = 2.5f;
		Steer = 0.0f;
		FollowPath = path;
		// Search around where we landed (the lane hunt can move us well away from the old index).
		const auto& route = track.GetPath(path);
		const float routeLength = std::max(route.Length, 1.0f);
		const float landed = route.Closed ? std::fmod(std::fmod(along, routeLength) + routeLength, routeLength) : std::clamp(along, 0.0f, routeLength);
		Location = track.LocateOnPath(path, position, static_cast<int>(landed / std::max(route.Spacing, 0.1f)) - 6, 16);
		lastHit.fill(restLength);

		if (Damage3d.Knocked())
		{
			Damage3d.Reset();
			DamageChanged = true;
		}

		// A fresh car: the burnt shell goes with the old one.
		if (Charred)
		{
			Charred = false;
			DamageChanged = true;
			DressWheels(scene);
		}

		SetVisual(scene, false, false);
	}

	void RaceCar::Char(Engine::Scene& scene)
	{
		if (Charred)
		{
			return;
		}

		Charred = true;
		// Crushed down from above, on top of the crash's own crumple.
		if (Damage3d.Max().x > Damage3d.Min().x)
		{
			Damage3d.Wreck(glm::inverse(Rotation) * glm::vec3(0.0f, -20.0f, 0.0f), 1.0f, static_cast<std::uint32_t>(Index * 977 + Wrecks * 13));
		}

		DamageChanged = true;
		DressWheels(scene);
		SetVisual(scene, true, false);
	}

	void RaceCar::DressWheels(Engine::Scene& scene)
	{
		auto& registry = scene.GetRegistry();

		for (std::size_t i = 0; i < WheelEntities.size(); ++i)
		{
			if (registry.valid(WheelEntities[i]) && registry.all_of<Engine::MeshRenderer>(WheelEntities[i]))
			{
				const CarModel& model = GetCarModel(scene, Setup.Style);
				registry.patch<Engine::MeshRenderer>(WheelEntities[i],
					[&](Engine::MeshRenderer& renderer) { renderer.Parts = Dress(i < 2 ? model.WheelFront : model.WheelRear, Charred ? GetBurntPaint(scene) : paint); });
			}
		}
	}

	void RaceCar::SetVisual(Engine::Scene& scene, bool wreck, bool brake)
	{
		if (wreck == ShowingWreck && brake == ShowingBrake && !DamageChanged)
		{
			return;
		}

		auto* render = scene.GetRenderServices();
		auto& registry = scene.GetRegistry();

		if (!render || !render->HasRenderer() || !registry.valid(BodyEntity))
		{
			return;
		}

		const CarModel& model = GetCarModel(scene, Setup.Style);
		// A dented body replaces both the clean one and the stock wreck. While its first dents are
		// still being worked in, the car stays as it is.
		const CarParts& body = !Damage3d.Body().empty() ? Damage3d.Body() : (wreck && !Damage3d.Knocked() ? model.Wreck : model.Body);
		DamageChanged = false;
		registry.patch<Engine::MeshRenderer>(BodyEntity,
			[&](Engine::MeshRenderer& renderer) { renderer.Parts = Dress(body, Charred ? GetBurntPaint(scene) : paint, brake); });
		ShowingWreck = wreck;
		ShowingBrake = brake;
	}

	void RaceCar::Present(Engine::Scene& scene, float alpha, float dt)
	{
		auto& registry = scene.GetRegistry();

		if (!registry.valid(BodyEntity))
		{
			return;
		}

		// Dents worked in by the helper thread since last frame.
		std::vector<GlassBit> bits;

		if (Damage3d.Update(scene.GetRenderServices(), bits))
		{
			AddGlass(bits);
			DamageChanged = true;
			SetVisual(scene, ShowingWreck, ShowingBrake);
		}

		glm::vec3 position = glm::mix(PrevPosition, Position, alpha);
		glm::quat rotation = glm::slerp(PrevRotation, Rotation, alpha);

		// Body lean on its springs (visual only): rolls out of a turn, squats under power,
		// dives under brakes. Driven by a damped spring so it sways and settles.
		float rollTarget = 0.0f;
		float pitchTarget = 0.0f;
		float yawTarget = 0.0f;

		if (Grounded && !Wrecked)
		{
			const float yawRate = glm::dot(AngularVelocity, Up());
			const float lateral = -yawRate * ForwardSpeed; // m/s^2, positive pushes the body left.
			const float maxRoll = Setup.Style == BodyStyle::Monster ? 0.18f : 0.12f;
			rollTarget = std::clamp(lateral * 0.0105f + (Drifting ? DriftDirection * 0.04f : 0.0f), -maxRoll, maxRoll);
			// The tail swims out a touch into a turn and back on the way out (visual only).
			yawTarget = std::clamp(yawRate * 0.03f + (Drifting ? -DriftDirection * 0.02f : 0.0f), -0.05f, 0.05f);
			pitchTarget = std::clamp(LongAccel * 0.0035f, -0.06f, 0.035f);
		}

		if (dt > 0.0f)
		{
			const float k = 90.0f;
			// Under-damped so the body sways over and settles back with a little overshoot.
			const float c = 2.0f * 0.4f * std::sqrt(k);
			const float ky = 45.0f;
			// In short steps: one long frame (a stall, a slow start) in a single step threw the body
			// right off its wheels.
			const float whole = std::min(dt, 0.1f);
			const int steps = std::max(1, static_cast<int>(std::ceil(whole * 120.0f)));
			const float step = whole / static_cast<float>(steps);

			for (int i = 0; i < steps; ++i)
			{
				rollVelocity += (k * (rollTarget - bodyRoll) - c * rollVelocity) * step;
				pitchVelocity += (k * (pitchTarget - bodyPitch) - c * pitchVelocity) * step;
				bodyRoll += rollVelocity * step;
				bodyPitch += pitchVelocity * step;
				yawVelocity += (ky * (yawTarget - bodyYaw) - 2.0f * 0.35f * std::sqrt(ky) * yawVelocity) * step;
				bodyYaw += yawVelocity * step;
			}
		}

		// The swim: the whole visible car (wheels too) turns a touch about its front axle.
		if (std::abs(bodyYaw) > 1e-5f)
		{
			const glm::vec3 pivot(0.0f, 0.0f, -Tuning.HalfExtents.z * 0.6f);
			const glm::quat swum = rotation * glm::angleAxis(bodyYaw, glm::vec3(0, 1, 0));
			position += rotation * pivot - swum * pivot;
			rotation = swum;
		}

		const glm::quat lean = glm::angleAxis(bodyPitch, glm::vec3(1, 0, 0)) * glm::angleAxis(bodyRoll, glm::vec3(0, 0, 1));
		registry.patch<Engine::Transform>(BodyEntity,
			[&](Engine::Transform& transform)
			{
				transform.SetPosition(position);
				transform.SetRotation(rotation * lean);
			});
		SetVisual(scene, Wrecked, Braking && !Wrecked);

		if (auto* beam = registry.valid(HeadlightEntity) ? registry.try_get<Engine::Light>(HeadlightEntity) : nullptr)
		{
			const bool on = Dark && !Wrecked;

			if (beam->Enabled != on)
			{
				registry.patch<Engine::Light>(HeadlightEntity, [&](Engine::Light& light) 
					{
						light.Enabled = on;
						light.Intensity = (Setup.Player ? 5200.0f : 2600.0f) * Beam;
					});
			}

			if (on)
			{
				registry.patch<Engine::Transform>(HeadlightEntity,
					[&](Engine::Transform& transform)
					{
						transform.SetPosition(position + rotation * glm::vec3(0.0f, 0.35f, -Tuning.HalfExtents.z - 0.1f));
						transform.SetRotation(rotation * glm::angleAxis(-0.035f, glm::vec3(1, 0, 0)));
					});
			}
		}

		if (!Wrecked || WreckTime < 0.05f)
		{
			// Shown, not simulated: at racing speed the true rate (30+ turns a second) strobes
			// against the frame rate and the wheels look parked, so the picture tops out at a
			// rate the eye reads as spinning hard (the motion blur does the rest).
			WheelSpin = SpinWheel(WheelSpin, ForwardSpeed, Tuning.WheelRadius, dt);
		}

		const float steerAngle = -Steer * 0.45f;

		for (int i = 0; i < 4; ++i)
		{
			const entt::entity wheel = WheelEntities[static_cast<std::size_t>(i)];

			if (!registry.valid(wheel))
			{
				continue;
			}

			glm::vec3 local = wheelLocal[static_cast<std::size_t>(i)];
			// Compression beyond the static sag moves the wheel up from where the model has it.
			const float sag = springK > 0.0f ? Tuning.Mass * Gravity * 0.25f / springK : 0.0f;
			// Kept to a short visual travel: the full droop hung the tyres half a metre under
			// the car in the air, and hard landings pushed them up through the arches.
			const float droop = Setup.Style == BodyStyle::Monster ? 0.35f : 0.1f;
			local.y += Wrecked ? -0.06f : std::clamp(Compression[static_cast<std::size_t>(i)] - sag, -droop, 0.06f);
			const bool left = local.x < 0.0f;
			glm::quat wheelRotation = rotation;

			if (i < 2)
			{
				wheelRotation = wheelRotation * glm::angleAxis(steerAngle, glm::vec3(0, 1, 0));
			}

			// The wheel model's rim faces +X; the left ones turn around to face out.
			if (left)
			{
				wheelRotation = wheelRotation * glm::angleAxis(glm::pi<float>(), glm::vec3(0, 1, 0));
			}

			wheelRotation = wheelRotation * glm::angleAxis(left ? WheelSpin : -WheelSpin, glm::vec3(1, 0, 0));
			registry.patch<Engine::Transform>(wheel,
				[&](Engine::Transform& transform)
				{
					transform.SetPosition(position + rotation * local);
					transform.SetRotation(wheelRotation);
				});
		}
	}

	void FollowCarData(std::vector<RaceCar>& cars)
	{
		std::array<CarStats, CarTypeCount> before;

		for (int i = 0; i < CarTypeCount; ++i)
		{
			before[static_cast<std::size_t>(i)] = GetCarType(i).Stats;
		}

		if (!FollowCars())
		{
			return;
		}

		for (RaceCar& car : cars)
		{
			// Stats the player moved about in the garage stay.
			const bool standard = car.Setup.Stats == before[static_cast<std::size_t>(std::clamp(car.Setup.CarType, 0, CarTypeCount - 1))];
			car.Retune(standard ? GetCarType(car.Setup.CarType).Stats : car.Setup.Stats);
		}
	}

} // namespace TakedownRush

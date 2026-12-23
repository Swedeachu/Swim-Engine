#include "Game/Racing/Traffic.h"

#include "Engine/Components/MeshRenderer.h"
#include "Engine/Components/Transform.h"
#include "Engine/Systems/Physics/PhysicsWorld.h"
#include "Engine/Systems/Renderer/Runtime/RenderServices.h"
#include "Engine/Systems/Scene/Scene.h"
#include "Game/Racing/CarModel.h"
#include "Game/Racing/RaceCar.h"
#include "Game/Racing/RacingContent.h"
#include "Game/Racing/TrackScenery.h"

#include <glm/gtc/constants.hpp>

#include <algorithm>
#include <array>
#include <cmath>

namespace Game::Racing
{

	namespace
	{

		std::uint64_t Key(Engine::BodyHandle body)
		{
			return (static_cast<std::uint64_t>(body.Index) << 32) | body.Generation;
		}

		float Wrap(float value, float length)
		{
			value = std::fmod(value, length);
			return value < 0.0f ? value + length : value;
		}

		// Signed distance from a to b along the loop, in (-length/2, length/2].
		float Delta(float a, float b, float length)
		{
			float d = Wrap(b - a, length);
			return d > length * 0.5f ? d - length : d;
		}

	} // namespace

	float Traffic::Random()
	{
		rng ^= rng << 13;
		rng ^= rng >> 17;
		rng ^= rng << 5;
		return static_cast<float>(rng & 0xffffffu) / static_cast<float>(0x1000000u);
	}

	bool Traffic::Allowed(const TrafficCar& car, const Track& track, float along) const
	{
		if (track.InStunt(along))
		{
			return false;
		}

		return !car.Heavy || landing.empty() || !landing[static_cast<std::size_t>(Wrap(along, length) / LandingStep) % landing.size()];
	}

	void Traffic::Build(Engine::Scene& scene, const Track& track, float density, std::uint32_t seed, float clearFrom, float clearTo)
	{
		Destroy(scene);
		rng = seed * 747796405u + 2891336453u;
		rng = rng ? rng : 1u;
		length = std::max(track.GetLength(), 1.0f);

		if (density <= 0.01f)
		{
			return;
		}

		// From just before a lip to well past where the fastest car comes down.
		landing.assign(static_cast<std::size_t>(length / LandingStep) + 1, 0);

		for (std::size_t i = 0; i < landing.size(); ++i)
		{
			if (track.Sample(0, static_cast<float>(i) * LandingStep).Flags & (TrackJump | TrackGap))
			{
				for (int k = -6; k <= 36; ++k)
				{
					const int count = static_cast<int>(landing.size());
					landing[static_cast<std::size_t>(((static_cast<int>(i) + k) % count + count) % count)] = 1;
				}
			}
		}

		const int lanes = track.GetLanesPerSide();
		const Scenery kind = track.GetTheme().Kind;
		const bool freeway = kind == Scenery::Freeway;
		const bool city = kind == Scenery::City || kind == Scenery::Eastern;

		for (int lane = -lanes; lane < lanes; ++lane)
		{
			const int direction = lane >= 0 ? 1 : -1;
			const int fromCentre = lane >= 0 ? lane : -lane - 1;
			const float spacing = 210.0f / std::max(density, 0.05f) * (1.0f + 0.25f * static_cast<float>(fromCentre));
			float along = Random() * spacing;

			while (along < length - 20.0f)
			{
				const float main = Wrap(along, length);
				const bool onGrid = clearFrom <= clearTo ? (main >= clearFrom && main <= clearTo) : (main >= clearFrom || main <= clearTo);

				if (!onGrid && !track.InStunt(main))
				{
					TrafficCar car;
					const float pick = Random();

					if (pick < 0.42f)
					{
						car.Style = BodyStyle::Sedan;
					}
					else if (pick < 0.58f)
					{
						car.Style = BodyStyle::Hatch;
					}
					else if (pick < 0.68f)
					{
						car.Style = city ? BodyStyle::Taxi : BodyStyle::Pickup;
					}
					else if (pick < 0.8f)
					{
						car.Style = BodyStyle::Van;
					}
					else if (pick < 0.88f)
					{
						car.Style = BodyStyle::Pickup;
					}
					else if (pick < 0.94f)
					{
						car.Style = freeway ? BodyStyle::Truck : BodyStyle::Bus;
					}
					else
					{
						car.Style = BodyStyle::Truck;
					}

					car.Lane = lane;
					car.Direction = direction;
					car.Along = main;
					car.Heavy = car.Style == BodyStyle::Bus || car.Style == BodyStyle::Truck;
					const float base = freeway ? 27.0f : (city ? 15.0f : 20.0f);
					car.Cruise = base * (0.85f + 0.3f * Random()) * (car.Heavy ? 0.82f : 1.0f) * (1.0f - 0.06f * static_cast<float>(fromCentre));
					car.Speed = car.Cruise;
					car.HalfExtents = BodyHalfExtents(car.Style);
					car.RideHeight = car.HalfExtents.y + BodyClearance(car.Style);
					car.Mass = car.Heavy ? 9000.0f : (car.Style == BodyStyle::Van || car.Style == BodyStyle::Pickup ? 2100.0f : 1300.0f);
					car.Paint = static_cast<int>(Random() * 1000.0f);

					if (Allowed(car, track, main))
					{
						cars.push_back(car);
					}
				}

				along += spacing * (0.55f + 0.9f * Random());
			}
		}

		bodyKeys.assign(cars.size(), 0);

		if (auto* world = scene.GetPhysicsWorld())
		{
			material = world->CreateMaterial({ 0.3f, 0.25f, 0.1f });
		}

		auto* render = scene.GetRenderServices();

		for (std::size_t i = 0; i < cars.size(); ++i)
		{
			TrafficCar& car = cars[i];
			Place(car, track);
			car.PrevPosition = car.Position;
			car.PrevRotation = car.Rotation;
			car.Velocity = car.Forward() * car.Speed;
			MakeBody(scene, car, static_cast<int>(i), false, car.Velocity, glm::vec3(0.0f));

			if (render && render->HasRenderer())
			{
				car.Entity = scene.CreateEntity("Traffic");
				scene.AddComponent<Engine::Transform>(car.Entity, Engine::Transform(car.Position, glm::vec3(1.0f), car.Rotation));
				Engine::MeshRenderer renderer;
				const TrafficMeshes& meshes = GetTrafficMeshes(*render, car.Style);
				const std::uint32_t paint = GetTrafficMaterial(*render, car.Paint);
				renderer.Parts.push_back({ meshes.Bare, paint });
				renderer.Flags = Swim::Render::RenderObjectFlags::Visible | Swim::Render::RenderObjectFlags::CastShadows;
				scene.AddComponent<Engine::MeshRenderer>(car.Entity, std::move(renderer));

				// Separate wheels, so they turn.
				for (int w = 0; w < 4; ++w)
				{
					const entt::entity wheel = scene.CreateEntity("Traffic wheel");
					scene.AddComponent<Engine::Transform>(wheel, Engine::Transform(car.Position, glm::vec3(1.0f), car.Rotation));
					Engine::MeshRenderer wheelRenderer;
					wheelRenderer.Parts.push_back({ w < 2 ? meshes.WheelFront : meshes.WheelRear, paint });
					wheelRenderer.Flags = Swim::Render::RenderObjectFlags::Visible | Swim::Render::RenderObjectFlags::CastShadows;
					scene.AddComponent<Engine::MeshRenderer>(wheel, std::move(wheelRenderer));
					car.Wheels[static_cast<std::size_t>(w)] = wheel;
				}
			}
		}
	}

	void Traffic::Destroy(Engine::Scene& scene)
	{
		auto* world = scene.GetPhysicsWorld();
		auto& registry = scene.GetRegistry();

		for (TrafficCar& car : cars)
		{
			if (world && car.Body)
			{
				world->DestroyBody(car.Body);
			}

			if (registry.valid(car.Entity))
			{
				scene.DestroyEntity(car.Entity);
			}

			for (entt::entity& wheel : car.Wheels)
			{
				if (registry.valid(wheel))
				{
					scene.DestroyEntity(wheel);
				}

				wheel = entt::null;
			}
		}

		cars.clear();
		bodyKeys.clear();

		if (world)
		{
			for (auto& shape : shapes)
			{
				if (shape)
				{
					world->DestroyShape(shape);
				}

				shape = {};
			}

			if (material)
			{
				world->DestroyMaterial(material);
			}
		}

		material = {};
	}

	void Traffic::Place(TrafficCar& car, const Track& track) const
	{
		const TrackFrame frame = track.Sample(0, car.Along);
		const glm::vec3 forward = frame.Forward * static_cast<float>(car.Direction);
		car.Position = frame.Position + frame.Right * track.LaneOffset(car.Lane) + frame.Up * car.RideHeight;
		car.Rotation = FrameRotation(forward, frame.Up);
	}

	void Traffic::MakeBody(Engine::Scene& scene, TrafficCar& car, int index, bool loose, const glm::vec3& velocity, const glm::vec3& spin)
	{
		auto* world = scene.GetPhysicsWorld();

		if (!world)
		{
			return;
		}

		if (car.Body)
		{
			world->DestroyBody(car.Body);
			car.Body = {};
		}

		Engine::ShapeHandle& shape = shapes[static_cast<int>(car.Style)];

		if (!shape)
		{
			Engine::ShapeDesc desc;
			desc.Type = Engine::ShapeType::Box;
			desc.Box.HalfExtents = car.HalfExtents * glm::vec3(0.96f, 1.0f, 0.98f);
			shape = world->CreateShape(desc, material);
		}

		Engine::BodyDesc body;
		body.Motion = loose ? Engine::MotionType::Dynamic : Engine::MotionType::Kinematic;
		body.Shape = shape;
		body.Pose.Position = car.Position;
		body.Pose.Rotation = car.Rotation;
		body.Mass = car.Mass;
		body.LinearDamping = loose ? 0.05f : 0.0f;
		body.AngularDamping = loose ? 0.3f : 0.0f;
		body.Collision.Layer = RaceLayers::Traffic;
		// A wreck is weightless to the racers: they pass straight through its body and the director
		// flings it away on touch (RaceDirector::Unpin), so it can never stop or spin a car.
		body.Collision.Mask = loose ? ~RaceLayers::Car : body.Collision.Mask;
		body.UserData = RaceTags::Traffic | static_cast<std::uint64_t>(index);

		if (loose)
		{
			body.InitialLinearVelocity = velocity;
			body.HasInitialLinearVelocity = true;
			body.InitialAngularVelocity = spin;
			body.HasInitialAngularVelocity = true;
		}

		car.Body = world->CreateBody(body);
		bodyKeys[static_cast<std::size_t>(index)] = car.Body ? Key(car.Body) : 0;
	}

	void Traffic::SetVisual(Engine::Scene& scene, TrafficCar& car, bool wreck)
	{
		if (car.ShowingWreck == wreck)
		{
			return;
		}

		auto* render = scene.GetRenderServices();
		auto& registry = scene.GetRegistry();

		if (!render || !render->HasRenderer() || !registry.valid(car.Entity))
		{
			return;
		}

		const TrafficMeshes& meshes = GetTrafficMeshes(*render, car.Style);
		const std::uint32_t paint = GetTrafficMaterial(*render, car.Paint);
		registry.patch<Engine::MeshRenderer>(car.Entity,
			[&](Engine::MeshRenderer& renderer)
			{
				renderer.Parts.clear();
				renderer.Parts.push_back({ wreck ? meshes.Wreck : meshes.Bare, paint });
			});

		// The wreck has its wheels baked in (bent); the turning ones go while it shows.
		for (const entt::entity wheel : car.Wheels)
		{
			if (registry.valid(wheel))
			{
				registry.patch<Engine::MeshRenderer>(wheel,
					[&](Engine::MeshRenderer& renderer)
					{
						renderer.Flags = wreck ? Swim::Render::RenderObjectFlags::None
											   : Swim::Render::RenderObjectFlags::Visible | Swim::Render::RenderObjectFlags::CastShadows;
					});
			}
		}

		car.ShowingWreck = wreck;
	}

	int Traffic::Find(Engine::BodyHandle body) const
	{
		if (!body)
		{
			return -1;
		}

		const std::uint64_t key = Key(body);

		for (std::size_t i = 0; i < bodyKeys.size(); ++i)
		{
			if (bodyKeys[i] == key)
			{
				return static_cast<int>(i);
			}
		}

		return -1;
	}

	void Traffic::Knock(Engine::Scene& scene, int index, const glm::vec3& velocity, const glm::vec3& spin, int hitBy, float time)
	{
		if (index < 0 || index >= static_cast<int>(cars.size()))
		{
			return;
		}

		TrafficCar& car = cars[static_cast<std::size_t>(index)];
		car.HitBy = hitBy;
		car.HitTime = time;

		if (car.Loose)
		{
			if (auto* world = scene.GetPhysicsWorld(); world && car.Body)
			{
				world->SetLinearVelocity(car.Body, velocity);
				world->SetAngularVelocity(car.Body, spin);
			}

			return;
		}

		car.Loose = true;
		car.LooseTime = 0.0f;
		MakeBody(scene, car, index, true, velocity, spin);
		car.Velocity = velocity;
		SetVisual(scene, car, true);
	}

	void Traffic::FixedStep(Engine::Scene& scene, const Track& track, float dt, std::span<const glm::vec3> racers)
	{
		auto* world = scene.GetPhysicsWorld();

		for (std::size_t i = 0; i < cars.size(); ++i)
		{
			TrafficCar& car = cars[i];
			car.PrevPosition = car.Position;
			car.PrevRotation = car.Rotation;
			car.WheelSpin = SpinWheel(car.WheelSpin, glm::dot(car.Velocity, car.Forward()), BodyWheelRadius(car.Style), dt);

			if (car.Loose)
			{
				car.LooseTime += dt;

				if (world && car.Body)
				{
					Engine::PhysicsPose pose;
					world->GetBodyPose(car.Body, pose);
					car.Position = pose.Position;
					car.Rotation = glm::normalize(pose.Rotation);
					world->GetLinearVelocity(car.Body, car.Velocity);
				}

				const float fromViewer = glm::length(viewer - car.Position);
				const bool inView = viewerSees ? viewerSees(car.Position) : fromViewer < 150.0f;

				// Left in plain sight once it has settled: sink it into the road and clear it.
				if (car.Sink > 0.0f || (car.LooseTime > 9.0f && glm::length(car.Velocity) < 1.5f && inView))
				{
					if (car.Sink <= 0.0f && world)
					{
						MakeBody(scene, car, static_cast<int>(i), false, glm::vec3(0.0f), glm::vec3(0.0f)); // Kinematic while it goes.
					}

					car.Sink += dt * 0.7f;
					car.Velocity = glm::vec3(0.0f);
					car.Position.y -= dt * 0.7f;

					if (world && car.Body)
					{
						world->SetKinematicTarget(car.Body, { car.Position, car.Rotation });
					}
				}

				// Gone once out of view (whoever else is near), or once sunk out of sight.
				if ((car.LooseTime > 3.0f && !inView && fromViewer > 35.0f) || car.Sink > car.HalfExtents.y * 2.2f + 0.3f)
				{
					// Back into a lane, somewhere nobody is looking.
					for (int attempt = 0; attempt < 24; ++attempt)
					{
						car.Along = Random() * length;
						Place(car, track);
						float closest = 1e9f;

						for (const glm::vec3& racer : racers)
						{
							closest = std::min(closest, glm::length(racer - car.Position));
						}

						if (closest > 120.0f && Allowed(car, track, car.Along) && !(viewerSees && viewerSees(car.Position)))
						{
							break;
						}
					}

					car.Sink = 0.0f;
					car.Loose = false;
					car.Speed = car.Cruise;
					car.PrevPosition = car.Position;
					car.PrevRotation = car.Rotation;
					MakeBody(scene, car, static_cast<int>(i), false, glm::vec3(0.0f), glm::vec3(0.0f));
					SetVisual(scene, car, false);
				}

				continue;
			}

			// Keep a gap to whoever is ahead in the lane.
			float wanted = car.Cruise;

			for (const TrafficCar& other : cars)
			{
				// Wrecks are shoved aside by traffic (it is kinematic), never queued behind.
				if (&other == &car || other.Lane != car.Lane || other.Loose)
				{
					continue;
				}

				const float gap = Delta(car.Along, other.Along, length) * static_cast<float>(car.Direction);

				if (gap > 0.0f && gap < 40.0f)
				{
					// A wreck is crept past (nudged aside), not queued behind: stopped lanes jam the road.
					const float otherSpeed = other.Speed;
					wanted = std::min(wanted, std::max(0.0f, otherSpeed + (gap - 14.0f) * 0.6f));
				}
			}

			// Nobody but racers jumps a gap: out of sight it turns up somewhere else, in sight it waits.
			// (A bus nearing where a jump comes down goes the same way, but drives on while watched: it is
			// a long way off yet.)
			if (const float next = car.Along + 12.0f * static_cast<float>(car.Direction); !Allowed(car, track, next))
			{
				if (track.InStunt(next))
				{
					wanted = 0.0f;
					car.Speed = 0.0f;
				}

				if (!(viewerSees && viewerSees(car.Position)) && glm::length(viewer - car.Position) > 60.0f)
				{
					for (int attempt = 0; attempt < 12; ++attempt)
					{
						car.Along = Random() * length;
						Place(car, track);

						if (Allowed(car, track, car.Along) && glm::length(viewer - car.Position) > 150.0f && !(viewerSees && viewerSees(car.Position)))
						{
							break;
						}
					}

					car.PrevPosition = car.Position;
					car.PrevRotation = car.Rotation;
					car.Speed = car.Cruise;
					MakeBody(scene, car, static_cast<int>(i), false, glm::vec3(0.0f), glm::vec3(0.0f));
				}
			}

			// The grid before the start: wait at its edge.
			if (hold)
			{
				const float entry = car.Direction > 0 ? Delta(car.Along, holdFrom, length) : Delta(Wrap(holdFrom + holdSpan, length), car.Along, length);
				const float into = Delta(holdFrom, car.Along, length);

				if (into >= 0.0f && into <= holdSpan)
				{
					wanted = 0.0f;
					car.Speed = 0.0f;
				}
				else if (entry > 0.0f && entry < 45.0f)
				{
					wanted = std::min(wanted, std::max(0.0f, (entry - 10.0f) * 0.5f));
				}
			}

			const float rate = wanted < car.Speed ? 9.0f : 3.0f;
			car.Speed += std::clamp(wanted - car.Speed, -rate * dt, rate * dt);
			car.Along = Wrap(car.Along + car.Speed * static_cast<float>(car.Direction) * dt, length);
			Place(car, track);
			car.Velocity = (car.Position - car.PrevPosition) / std::max(dt, 1e-4f);

			if (world && car.Body)
			{
				world->SetKinematicTarget(car.Body, { car.Position, car.Rotation });
			}
		}
	}

	void Traffic::Present(Engine::Scene& scene, float alpha)
	{
		auto& registry = scene.GetRegistry();

		for (TrafficCar& car : cars)
		{
			if (!registry.valid(car.Entity))
			{
				continue;
			}

			// A lane change across the wrap (recycled) jumps; never smear it.
			const bool jump = glm::length(car.Position - car.PrevPosition) > 20.0f;
			const glm::vec3 position = jump ? car.Position : glm::mix(car.PrevPosition, car.Position, alpha);
			const glm::quat rotation = jump ? car.Rotation : glm::slerp(car.PrevRotation, car.Rotation, alpha);
			registry.patch<Engine::Transform>(car.Entity,
				[&](Engine::Transform& transform)
				{
					transform.SetPosition(position);
					transform.SetRotation(rotation);
				});

			if (car.ShowingWreck || !registry.valid(car.Wheels[0]))
			{
				continue;
			}

			// Wheel layouts per style, worked out once.
			static std::array<std::vector<glm::vec3>, static_cast<std::size_t>(BodyStyle::Count)> layouts;
			auto& local = layouts[static_cast<std::size_t>(car.Style)];

			if (local.empty())
			{
				local = WheelPositions(car.Style);
			}

			for (std::size_t w = 0; w < 4 && w < local.size(); ++w)
			{
				const bool left = local[w].x < 0.0f;
				glm::quat wheelRotation = rotation;

				if (left)
				{
					wheelRotation = wheelRotation * glm::angleAxis(glm::pi<float>(), glm::vec3(0, 1, 0));
				}

				wheelRotation = wheelRotation * glm::angleAxis(left ? car.WheelSpin : -car.WheelSpin, glm::vec3(1, 0, 0));
				registry.patch<Engine::Transform>(car.Wheels[w],
					[&](Engine::Transform& transform)
					{
						transform.SetPosition(position + rotation * local[w]);
						transform.SetRotation(wheelRotation);
					});
			}
		}
	}

	void Traffic::AppendObstacles(std::vector<RoadObstacle>& out, const glm::vec3& centre, float radius) const
	{
		const float r2 = radius * radius;

		for (const TrafficCar& car : cars)
		{
			const glm::vec3 d = car.Position - centre;

			if (glm::dot(d, d) > r2)
			{
				continue;
			}

			// Wrecks are weightless (racers pass through and fling them): nothing to steer round.
			if (car.Loose)
			{
				continue;
			}

			RoadObstacle obstacle;
			obstacle.Position = car.Position;
			obstacle.Velocity = car.Velocity;
			obstacle.Forward = car.Forward();
			obstacle.HalfWidth = car.HalfExtents.x;
			obstacle.HalfLength = car.HalfExtents.z;
			obstacle.Wrecked = car.Loose;
			obstacle.Heavy = car.Heavy;
			out.push_back(obstacle);
		}
	}

} // namespace Game::Racing

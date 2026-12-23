#include "Game/Racing/WreckFires.h"

#include "Engine/Components/Light.h"
#include "Engine/Components/Transform.h"
#include "Engine/Systems/Physics/PhysicsWorld.h"
#include "Engine/Systems/Scene/Scene.h"
#include "Game/Racing/RaceDirector.h"
#include "Game/Racing/RaceFx.h"
#include "Game/Racing/TrackScenery.h"

#include <algorithm>
#include <cmath>

namespace Game::Racing
{

	namespace
	{

		constexpr float Fuse = 0.16f; // From the hit to the tank.
		constexpr float InSight = 190.0f;
		constexpr float HuskLife = 22.0f;
		constexpr std::size_t MostHusks = 6;
		constexpr float Gravity = 16.0f;

		float Chance(std::uint32_t seed, std::uint32_t k)
		{
			std::uint32_t h = seed * 374761393u + k * 668265263u;
			h = (h ^ (h >> 13)) * 1274126177u;
			return static_cast<float>((h ^ (h >> 16)) & 0xffffu) / 65535.0f;
		}

		// The road (or whatever solid) under a point.
		bool Ground(Engine::Scene& scene, const glm::vec3& at, float& height)
		{
			Engine::RaycastHit hit;

			if (auto* world = scene.GetPhysicsWorld(); world && world->Raycast(at + glm::vec3(0.0f, 1.5f, 0.0f), glm::vec3(0.0f, -1.0f, 0.0f), 40.0f, hit, { ~0u, RaceLayers::Road | RaceLayers::Floor }))
			{
				height = hit.Position.y;
				return true;
			}

			return false;
		}

		void Place(Engine::Scene& scene, entt::entity entity, const glm::vec3& position, const glm::quat& rotation)
		{
			auto& registry = scene.GetRegistry();

			if (registry.valid(entity) && registry.all_of<Engine::Transform>(entity))
			{
				registry.patch<Engine::Transform>(entity,
					[&](Engine::Transform& transform)
					{
						transform.SetPosition(position);
						transform.SetRotation(rotation);
					});
			}
		}

		// Half as high as the box stands, however it lies.
		float Reach(const glm::quat& rotation, const glm::vec3& half)
		{
			return std::abs((rotation * glm::vec3(half.x, 0, 0)).y) + std::abs((rotation * glm::vec3(0, half.y, 0)).y) + std::abs((rotation * glm::vec3(0, 0, half.z)).y);
		}

		template <typename Wheel>
		void Roll(Engine::Scene& scene, Wheel& wheel, float radius, float dt)
		{
			wheel.Velocity.y -= Gravity * dt;
			wheel.Position += wheel.Velocity * dt;

			if (float ground = 0.0f; wheel.Velocity.y < 0.0f && Ground(scene, wheel.Position, ground) && wheel.Position.y < ground + radius)
			{
				wheel.Position.y = ground + radius;
				wheel.Velocity.y = wheel.Velocity.y < -1.6f ? -wheel.Velocity.y * 0.46f : 0.0f;
				wheel.Velocity.x *= std::exp(-dt * 0.9f);
				wheel.Velocity.z *= std::exp(-dt * 0.9f);
				wheel.Spin *= std::exp(-dt * 0.7f);
			}

			if (const float turn = glm::length(wheel.Spin) * dt; turn > 1e-5f)
			{
				wheel.Rotation = glm::normalize(glm::angleAxis(turn, glm::normalize(wheel.Spin)) * wheel.Rotation);
			}
		}

	} // namespace

	void WreckFires::Update(Engine::Scene& scene, RaceDirector& race, RaceFx& fx, const glm::vec3& eye, float dt)
	{
		auto& registry = scene.GetRegistry();
		clock += dt;
		glows.clear();
		cars.resize(race.Cars().size());

		for (std::size_t i = 0; i < cars.size(); ++i)
		{
			RaceCar& car = race.Cars()[i];
			Burning& fire = cars[i];
			const bool shown = registry.valid(car.BodyEntity);

			if (!car.Wrecked || !shown)
			{
				if (fire.On && fire.Blown)
				{
					Leave(scene, fire, static_cast<std::uint32_t>(i) * 131u + static_cast<std::uint32_t>(car.Wrecks) * 17u);
				}

				fire.On = false;
				continue;
			}

			const std::uint32_t seed = static_cast<std::uint32_t>(i) * 977u + static_cast<std::uint32_t>(car.Wrecks) * 13u;

			if (!fire.On)
			{
				fire = {};
				fire.On = true;
			}

			fire.Age += dt;
			fire.Half = car.Tuning.HalfExtents;
			fire.Velocity = car.Velocity;
			const auto& body = registry.get<Engine::Transform>(car.BodyEntity);
			const glm::vec3 position = body.GetPosition();
			const glm::quat rotation = body.GetRotation();
			const bool near = glm::distance(position, eye) < InSight;

			if (!fire.Blown && fire.Age > Fuse)
			{
				fire.Blown = true;
				car.Char(scene);

				if (near)
				{
					fx.Fireball(position, car.Velocity);
				}

				for (std::size_t k = 0; k < 4; ++k)
				{
					// One at least; the harder ones lose more.
					LooseWheel& wheel = fire.Wheels[k];
					wheel.Off = k == seed % 4u || Chance(seed, static_cast<std::uint32_t>(k)) < 0.38f;

					if (wheel.Off && registry.valid(car.WheelEntities[k]))
					{
						const auto& at = registry.get<Engine::Transform>(car.WheelEntities[k]);
						const float side = (k % 2 == 0) ? -1.0f : 1.0f;
						wheel.Position = at.GetPosition();
						wheel.Rotation = at.GetRotation();
						wheel.Velocity = car.Velocity * (0.7f + 0.5f * Chance(seed, 20u + static_cast<std::uint32_t>(k))) + rotation * glm::vec3(side * 4.0f, 0.0f, 0.0f) +
							glm::vec3(0.0f, 3.0f + 4.0f * Chance(seed, 30u + static_cast<std::uint32_t>(k)), 0.0f);
						wheel.Spin = rotation * glm::vec3(-18.0f, 2.0f * side, 3.0f * side);
					}
				}
			}

			for (std::size_t k = 0; k < 4; ++k)
			{
				if (fire.Wheels[k].Off)
				{
					Roll(scene, fire.Wheels[k], car.Tuning.WheelRadius, dt);
					Place(scene, car.WheelEntities[k], fire.Wheels[k].Position, fire.Wheels[k].Rotation);
				}
			}

			// As it is now, for the shell that is left when the car goes.
			for (std::size_t k = 0; k < fire.Pieces.size(); ++k)
			{
				const entt::entity entity = k == 0 ? car.BodyEntity : car.WheelEntities[k - 1];

				if (registry.valid(entity) && registry.all_of<Engine::MeshRenderer, Engine::Transform>(entity))
				{
					const auto& at = registry.get<Engine::Transform>(entity);
					fire.Pieces[k] = { registry.get<Engine::MeshRenderer>(entity), at.GetPosition(), at.GetRotation() };
				}
			}

			if (near)
			{
				const float power = glm::smoothstep(0.0f, 0.5f, fire.Age - Fuse * 0.5f);
				Flames(fx, position, rotation, fire.Half, car.Velocity, fire.Age, power, seed, eye);
				fx.FlameTrail(position, car.Velocity, power, fire.Trail, dt);
			}
		}

		for (Husk& husk : husks)
		{
			husk.Age += dt;
			float ground = 0.0f;
			husk.Velocity.y -= Gravity * dt;
			husk.Position += husk.Velocity * dt;

			if (!Ground(scene, husk.Position, ground))
			{
				husk.Age = husk.Position.y < -30.0f ? 1000.0f : husk.Age; // Over the edge.
			}
			else if (const float rest = ground + Reach(husk.Rotation, husk.Half * glm::vec3(0.9f, 0.7f, 0.9f)) - husk.Sunk; husk.Position.y < rest)
			{
				husk.Position.y = rest;
				husk.Velocity.y = 0.0f;
				const float slow = std::exp(-dt * 2.4f);
				husk.Velocity.x *= slow;
				husk.Velocity.z *= slow;
			}

			husk.Sunk += husk.Age > HuskLife ? dt * 0.6f : 0.0f;
			Place(scene, husk.Parts[0], husk.Position, husk.Rotation);

			for (std::size_t k = 0; k < 4; ++k)
			{
				LooseWheel& wheel = husk.Wheels[k];

				if (wheel.Off)
				{
					Roll(scene, wheel, husk.Radius, dt);
					Place(scene, husk.Parts[k + 1], wheel.Position - glm::vec3(0.0f, husk.Sunk, 0.0f), wheel.Rotation);
				}
				else
				{
					// Still on it: where it was on the car.
					Place(scene, husk.Parts[k + 1], husk.Position + husk.Rotation * wheel.Position, husk.Rotation * wheel.Rotation);
				}
			}

			if (glm::distance(husk.Position, eye) < InSight && husk.Age < HuskLife + 1.0f)
			{
				const float power = 1.0f - 0.75f * glm::smoothstep(HuskLife * 0.45f, HuskLife, husk.Age);
				Flames(fx, husk.Position, husk.Rotation, husk.Half, husk.Velocity, husk.Burnt + husk.Age, power, husk.Seed, eye);
			}

			// Nobody drives through one: it goes up under them.
			for (const RaceCar& car : race.Cars())
			{
				if (husk.Age > 0.4f && husk.Age < HuskLife && !car.Eliminated && glm::distance(car.Position, husk.Position) < 3.2f)
				{
					fx.Crash(husk.Position, car.Velocity, 0.7f, true);
					husk.Age = 1000.0f;
				}
			}
		}

		for (Husk& husk : husks)
		{
			if (husk.Sunk > 2.0f || husk.Age >= 1000.0f)
			{
				Remove(scene, husk);
				husk.Age = 1000.0f;
				husk.Sunk = 3.0f;
			}
		}

		std::erase_if(husks, [](const Husk& husk) { return husk.Sunk > 2.0f; });

		// Traffic knocked for six burns too, only not as much.
		for (std::size_t i = 0; i < race.GetTraffic().Cars().size(); ++i)
		{
			const TrafficCar& car = race.GetTraffic().Cars()[i];
			const std::uint32_t seed = static_cast<std::uint32_t>(i) * 71u + static_cast<std::uint32_t>(car.Paint);

			if (car.Loose && car.LooseTime > 0.3f && car.Sink <= 0.0f && Chance(seed, 5u) < 0.45f && glm::distance(car.Position, eye) < InSight * 0.6f)
			{
				Flames(fx, car.Position, car.Rotation, car.HalfExtents, car.Velocity, car.LooseTime, 0.45f, seed, eye);
			}
		}

		Lights(scene, eye);
	}

	void WreckFires::Flames(RaceFx& fx, const glm::vec3& position, const glm::quat& rotation, const glm::vec3& half, const glm::vec3& velocity, float age, float power,
		std::uint32_t seed, const glm::vec3& eye)
	{
		if (power <= 0.02f)
		{
			return;
		}

		const float speed = glm::length(velocity);
		const float still = 1.0f - glm::smoothstep(4.0f, 26.0f, speed); // The wind of its own speed lays the flames flat.
		const float grown = glm::smoothstep(0.0f, 1.4f, age);
		// The engine, and the cabin with the tank behind it.
		const glm::vec3 seats[] = { { 0.0f, 0.1f, -0.5f }, { 0.05f, 0.1f, 0.4f } };
		const float tall[] = { 3.7f, 4.6f };
		const int count = power < 0.5f ? 1 : 2;

		for (int k = 0; k < count; ++k)
		{
			const glm::vec3 at = position + rotation * (seats[k] * half) - velocity * 0.012f;
			const float sway = 0.85f + 0.15f * std::sin(clock * (5.0f + static_cast<float>(k)) + static_cast<float>(seed % 31u));
			fx.Flame(at - glm::vec3(0.0f, 0.25f, 0.0f), tall[k] * (0.62f + 0.38f * still) * (0.6f + 0.4f * grown) * power * sway, half.z * (0.5f + 0.1f * still) * std::sqrt(power),
				static_cast<float>(seed % 97u) + static_cast<float>(k) * 7.3f);
		}

		// The tank: a ball of it that swells, rolls up and is gone.
		constexpr float Blast = 0.85f;

		if (const float t = (age - Fuse) / Blast; t > 0.0f && t < 1.0f && power > 0.5f)
		{
			const float swell = 1.0f - std::exp(-t * 7.0f);
			fx.Flame(position + velocity * 0.03f + glm::vec3(0.0f, -0.6f + 2.4f * t * t, 0.0f), 2.2f + 4.6f * swell, (1.2f + 2.3f * swell) * (1.0f - 0.45f * t),
				static_cast<float>(seed % 61u) + 11.0f, 1.5f * (1.0f - t * t));
		}

		fx.BlackSmoke(position + glm::vec3(0.0f, half.y + 1.2f, 0.0f), (6.0f + 8.0f * grown) * (0.5f + 0.5f * power), 1.3f + 1.6f * grown, power, static_cast<float>(seed % 83u));
		fx.Heat(position + glm::vec3(0.0f, half.y + 1.6f, 0.0f), 1.5f, 0.3f * power);
		const float flash = 1.0f + 3.0f * std::exp(-std::max(age - Fuse, 0.0f) * 6.0f);
		glows.push_back({ position + glm::vec3(0.0f, half.y + 0.7f, 0.0f), flash * power * (0.8f + 0.2f * std::sin(clock * 17.0f + static_cast<float>(seed)) * std::sin(clock * 11.3f)) });
	}

	void WreckFires::Lights(Engine::Scene& scene, const glm::vec3& eye)
	{
		std::sort(glows.begin(), glows.end(), [&](const glm::vec4& a, const glm::vec4& b) { return glm::distance(glm::vec3(a), eye) < glm::distance(glm::vec3(b), eye); });
		auto& registry = scene.GetRegistry();

		for (std::size_t k = 0; k < lamps.size(); ++k)
		{
			const bool on = k < glows.size();

			if (!registry.valid(lamps[k]))
			{
				if (!on)
				{
					continue;
				}

				lamps[k] = scene.CreateEntity("Wreck fire");
				scene.AddComponent<Engine::Transform>(lamps[k], Engine::Transform());
				Engine::Light light;
				light.Kind = Engine::LightKind::Point;
				light.Color = { 1.0f, 0.42f, 0.1f };
				light.Range = 16.0f;
				scene.AddComponent<Engine::Light>(lamps[k], light);
			}

			registry.patch<Engine::Light>(lamps[k],
				[&](Engine::Light& light)
				{
					light.Enabled = on;
					light.Intensity = on ? 90.0f * glows[k].w : 0.0f;
				});

			if (on)
			{
				Place(scene, lamps[k], glm::vec3(glows[k]), glm::quat(1.0f, 0.0f, 0.0f, 0.0f));
			}
		}
	}

	void WreckFires::Leave(Engine::Scene& scene, const Burning& car, std::uint32_t seed)
	{
		if (car.Pieces[0].Look.Parts.empty())
		{
			return;
		}

		if (husks.size() >= MostHusks)
		{
			Remove(scene, husks.front());
			husks.erase(husks.begin());
		}

		Husk husk;
		husk.Position = car.Pieces[0].Position;
		husk.Rotation = car.Pieces[0].Rotation;
		husk.Velocity = car.Velocity;
		husk.Half = car.Half;
		husk.Wheels = car.Wheels;
		husk.Burnt = car.Age;
		husk.Seed = seed;

		for (std::size_t k = 0; k < husk.Parts.size(); ++k)
		{
			if (car.Pieces[k].Look.Parts.empty())
			{
				continue;
			}

			husk.Parts[k] = scene.CreateEntity("Burnt wreck");
			Engine::Transform transform;
			transform.SetPosition(car.Pieces[k].Position);
			transform.SetRotation(car.Pieces[k].Rotation);
			scene.AddComponent<Engine::Transform>(husk.Parts[k], transform);
			scene.AddComponent<Engine::MeshRenderer>(husk.Parts[k], car.Pieces[k].Look);

			if (k > 0 && !husk.Wheels[k - 1].Off)
			{
				husk.Wheels[k - 1].Position = glm::inverse(husk.Rotation) * (car.Pieces[k].Position - husk.Position);
				husk.Wheels[k - 1].Rotation = glm::inverse(husk.Rotation) * car.Pieces[k].Rotation;
			}
		}

		husks.push_back(std::move(husk));
	}

	void WreckFires::Remove(Engine::Scene& scene, Husk& husk)
	{
		for (entt::entity& part : husk.Parts)
		{
			if (scene.GetRegistry().valid(part))
			{
				scene.DestroyEntity(part);
			}

			part = entt::null;
		}
	}

	void WreckFires::Clear(Engine::Scene& scene)
	{
		for (Husk& husk : husks)
		{
			Remove(scene, husk);
		}

		for (entt::entity& lamp : lamps)
		{
			if (scene.GetRegistry().valid(lamp))
			{
				scene.DestroyEntity(lamp);
			}

			lamp = entt::null;
		}

		husks.clear();
		cars.clear();
		glows.clear();
	}

} // namespace Game::Racing

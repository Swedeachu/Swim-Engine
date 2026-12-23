#include "Game/Racing/RaceDirector.h"
#include "Game/Racing/Byways.h"

#include "Game/Racing/RaceCommands.h"

#include "Engine/Systems/Camera/CameraSystem.h"
#include "Engine/Systems/Physics/PhysicsWorld.h"
#include "Engine/Systems/Scene/Scene.h"
#include "Game/Racing/TrackScenery.h"

#include <algorithm>
#include <iostream>
#include <cmath>
#include <numeric>

namespace Game::Racing
{

	namespace
	{

		std::uint64_t Key(Engine::BodyHandle body)
		{
			return body ? ((static_cast<std::uint64_t>(body.Index) << 32) | body.Generation) : 0;
		}

		float Delta(float a, float b, float length)
		{
			float d = std::fmod(b - a, length);

			if (d < -length * 0.5f)
			{
				d += length;
			}
			else if (d > length * 0.5f)
			{
				d -= length;
			}

			return d;
		}

		glm::vec3 Flat(glm::vec3 v)
		{
			v.y = 0.0f;
			return v;
		}

		glm::vec3 SafeNormalize(const glm::vec3& v, const glm::vec3& fallback)
		{
			const float l = glm::length(v);
			return l > 1e-4f ? v / l : fallback;
		}

	} // namespace

	float RaceDirector::Random()
	{
		rng ^= rng << 13;
		rng ^= rng >> 17;
		rng ^= rng << 5;
		return static_cast<float>(rng & 0xffffffu) / static_cast<float>(0x1000000u);
	}

	void RaceDirector::Start(Engine::Scene& scene, const Session& value, const Track& value2)
	{
		StartGrid(scene, value, value2);
		StartTraffic(scene);
	}

	bool RaceDirector::StartGrid(Engine::Scene& scene, const Session& value, const Track& value2)
	{
		session = value;
		track = &value2;
		length = std::max(track->GetLength(), 1.0f);
		// A Grand Prix keeps its rivals: the same draw before every grid.
		rng = (session.Cup.On ? session.Cup.Seed : session.Seed) * 2246822519u + 3266489917u;
		rng = rng ? rng : 1u;
		phase = RacePhase::Intro;
		time = 0.0f;
		raceTime = 0.0f;
		countdown = 0.0f;
		lastCount = 4;
		leaderLap = 0;
		// The scene object lives on between races: the finish camera's autopilot must not carry
		// into the next event (it drove the player's car and ignored the keys).
		playerAutopilot = false;
		stuntFlying = -1;
		headline.clear();
		events.clear();
		eliminatedOrder.clear();
		oncomingTime = 0.0f;
		driftTime = 0.0f;
		boostWasFull = false;
		knockedAt = -100.0f;
		breakerImmune = -1;

		switch (session.Mode)
		{
		case GameMode::Race:
			laps = std::clamp(session.Laps, 1, 9);
			break;
		case GameMode::Eliminator:
			laps = std::max(1, session.Opponents);
			break;
		case GameMode::RoadRage:
			laps = 999;
			break;
		}

		SpawnGrid(scene);

		if (session.Cup.On)
		{
			rng = (session.Seed * 2246822519u + 3266489917u) | 1u;
		}

		resultsSettled = false;
		playerFinish = 0.0f;
		UpdatePlaces();
		return true;
	}

	void RaceDirector::StartTraffic(Engine::Scene& scene)
	{
		traffic.Build(scene, *track, session.TrafficDensity * (session.Mode == GameMode::RoadRage ? 1.5f : 1.0f), session.Seed + 17u, length - 160.0f, 90.0f);
		catchUpAt.assign(cars.size(), 0.0f);
		flockAt = 0.0f;
		nearMissCooldown.assign(traffic.Cars().size(), 0);
		unpinCooldown.assign(traffic.Cars().size(), -1.0f);
		trafficImpactAt.assign(cars.size(), -100.0f);
		godSpeed = 0.0f;
		godLinger = 0.0f;
		UpdatePlaces();
	}

	void RaceDirector::Stop(Engine::Scene& scene)
	{
		for (RaceCar& car : cars)
		{
			car.Destroy(scene);
		}

		cars.clear();
		drivers.clear();
		carKeys.clear();
		traffic.Destroy(scene);
	}

	void RaceDirector::SpawnGrid(Engine::Scene& scene)
	{
		// Road Rage is about takedowns: a full pack of ten rivals to hunt.
		const int count = (session.Mode == GameMode::RoadRage ? 10 : std::clamp(session.Opponents, 0, 7)) + 1;
		cars.clear();
		cars.reserve(static_cast<std::size_t>(count));
		drivers.assign(static_cast<std::size_t>(count), CpuDriver{});
		player = 0;

		// The player starts mid-pack, toward the back, like the games.
		const int playerSlot = std::min(count - 1, count > 3 ? count - 2 : count - 1);
		std::vector<int> types;
		std::vector<int> paints;

		for (int i = 0; i < CarTypeCount; ++i)
		{
			if (i != session.CarType)
			{
				types.push_back(i);
			}
		}

		for (int i = 0; i < PaintCount; ++i)
		{
			if (i != session.Look.Paint)
			{
				paints.push_back(i);
			}
		}

		// Shuffle so every race fields a different, balanced mix.
		for (int i = static_cast<int>(types.size()) - 1; i > 0; --i)
		{
			std::swap(types[static_cast<std::size_t>(i)], types[static_cast<std::size_t>(static_cast<int>(Random() * static_cast<float>(i + 1)) % (i + 1))]);
		}

		for (int i = static_cast<int>(paints.size()) - 1; i > 0; --i)
		{
			std::swap(paints[static_cast<std::size_t>(i)], paints[static_cast<std::size_t>(static_cast<int>(Random() * static_cast<float>(i + 1)) % (i + 1))]);
		}

		std::array<const char*, 14> names{ "BLAZE", "ROOK", "VIXEN", "DIESEL", "MACK", "NITRA", "JINX", "TORQUE", "HAVOC", "ECHO", "RASCAL", "COMET", "BRUNO", "ZARA" };

		for (int i = static_cast<int>(names.size()) - 1; i > 0; --i)
		{
			std::swap(names[static_cast<std::size_t>(i)], names[static_cast<std::size_t>(static_cast<int>(Random() * static_cast<float>(i + 1)) % (i + 1))]);
		}

		// In a Grand Prix the last race's finishing order is the grid.
		const std::vector<int>& grid = session.Cup.Grid;
		const bool placed = session.Cup.On && static_cast<int>(grid.size()) == count;
		const float laneWidth = track->GetLaneWidth();
		int cpu = 0;

		for (int i = 0; i < count; ++i)
		{
			int slot = i == 0 ? playerSlot : (cpu < playerSlot ? cpu : cpu + 1);

			if (placed)
			{
				slot = static_cast<int>(std::find(grid.begin(), grid.end(), i) - grid.begin()) % count;
			}

			const int row = slot / 2;
			const int column = slot % 2;
			const float distance = length - 16.0f - static_cast<float>(row) * 11.0f - static_cast<float>(column) * 3.0f;
			const TrackFrame frame = track->Sample(0, distance);
			const float lateral = (column == 0 ? -1.0f : 1.0f) * laneWidth * 0.8f;
			CarSetup setup;

			if (i == 0)
			{
				const CarType& type = GetCarType(session.CarType);
				setup.Name = "YOU";
				setup.CarType = session.CarType;
				setup.Style = type.Style;
				setup.Stats = session.Stats;
				setup.Look = session.Look;
				setup.Player = true;
			}
			else
			{
				const int typeIndex = types[static_cast<std::size_t>(cpu) % types.size()];
				const int paintIndex = paints[static_cast<std::size_t>(cpu) % paints.size()];
				const CarType& type = GetCarType(typeIndex);
				setup.Name = names[static_cast<std::size_t>(cpu) % names.size()];
				setup.CarType = typeIndex;
				setup.Style = type.Style;
				setup.Stats = type.Stats;
				setup.Look = CarLook{ paintIndex };
				++cpu;
			}

			cars.emplace_back();
			RaceCar& car = cars.back();
			car.Index = i;
			car.Create(scene, setup, frame, lateral, 0.0f);
			car.Progress = distance - length;
			car.ProgressMark = car.Progress;
			car.Lap = 0;
			car.Boost = 0.5f;

			DriverStyle style;

			if (i == 0)
			{
				style.Skill = 0.92f;
				style.Aggression = 0.0f;
				style.ShortcutChance = 0.5f;
				style.SafeAutopilot = true;
			}
			else
			{
				const float base = session.Level == Difficulty::Easy ? 0.62f : (session.Level == Difficulty::Hard ? 0.95f : 0.82f);
				style.Skill = std::clamp(base + (Random() - 0.5f) * 0.14f, 0.3f, 1.0f);
				style.Aggression = std::clamp((session.Level == Difficulty::Easy ? 0.4f : (session.Level == Difficulty::Hard ? 0.85f : 0.65f)) +
												  (Random() - 0.5f) * 0.4f + (session.Mode == GameMode::RoadRage ? 0.2f : 0.0f),
					0.0f, 1.0f);
				style.ShortcutChance = 0.3f + Random() * 0.4f;
			}

			drivers[static_cast<std::size_t>(i)].Reset(style, session.Seed * 31u + static_cast<std::uint32_t>(i) * 977u);
		}

		const std::size_t n = cars.size();
		carKeys.resize(n);

		for (std::size_t i = 0; i < n; ++i)
		{
			carKeys[i] = Key(cars[i].Body);
		}

		rivalOf.assign(n, -1);
		lastMain.assign(n, 0.0f);
		contactUntil.assign(n, -1.0f);
		pairCooldown.assign(n * n, -1.0f);
		wasWrecked.assign(n, false);

		for (std::size_t i = 0; i < n; ++i)
		{
			lastMain[i] = std::fmod(cars[i].Progress + length, length);
		}
	}

	void RaceDirector::BeginCountdown()
	{
		if (phase == RacePhase::Intro)
		{
			phase = RacePhase::Countdown;
			countdown = 3.0f;
			lastCount = 4;
		}
	}

	int RaceDirector::LapOf(const RaceCar& car) const
	{
		const int lap = static_cast<int>(std::floor(car.Progress / length)) + 1;
		return std::clamp(lap, 1, laps);
	}

	int RaceDirector::CarOf(Engine::BodyHandle body) const
	{
		const std::uint64_t key = Key(body);

		if (key == 0)
		{
			return -1;
		}

		for (std::size_t i = 0; i < carKeys.size(); ++i)
		{
			if (carKeys[i] == key)
			{
				return static_cast<int>(i);
			}
		}

		return -1;
	}

	void RaceDirector::Emit(RaceEventKind kind, int car, int other, float value, const glm::vec3& position)
	{
		RaceEvent event;
		event.Kind = kind;
		event.Car = car;
		event.Other = other;
		event.Value = value;
		event.Position = position;
		event.Time = time;

		if (car >= 0 && car < static_cast<int>(cars.size()))
		{
			event.Cause = cars[static_cast<std::size_t>(car)].Cause;
		}

		events.push_back(event);
	}

	std::vector<RaceEvent> RaceDirector::TakeEvents()
	{
		std::vector<RaceEvent> out;
		out.swap(events);
		return out;
	}

	void RaceDirector::FixedStep(Engine::Scene& scene, float dt, const DriveInput& playerInput)
	{
		if (!track || cars.empty())
		{
			return;
		}

		time += dt;
		auto* world = scene.GetPhysicsWorld();

		if (phase == RacePhase::Countdown)
		{
			countdown -= dt;
			const int shown = static_cast<int>(std::ceil(countdown));

			if (shown < lastCount && shown >= 1)
			{
				lastCount = shown;
				Emit(RaceEventKind::Countdown, player, -1, static_cast<float>(shown));
			}

			// A launch boost for flooring it in the last half second.
			if (countdown <= 0.0f)
			{
				phase = RacePhase::Racing;
				raceTime = 0.0f;
				Emit(RaceEventKind::Go, player);

				// The pack leaves the grid bunched up: no takedowns in the first seconds.
				for (RaceCar& car : cars)
				{
					car.RespawnShield = 4.0f;
				}
			}
		}
		else if (phase == RacePhase::Racing || phase == RacePhase::Finished)
		{
			raceTime += dt;
		}

		const bool racing = phase == RacePhase::Racing || phase == RacePhase::Finished;

		// What every driver sees.
		obstacles.clear();

		for (const RaceCar& car : cars)
		{
			if (!car.Body)
			{
				continue;
			}

			RoadObstacle obstacle;
			obstacle.Position = car.Position;
			obstacle.Velocity = car.Velocity;
			obstacle.Forward = car.Forward();
			obstacle.HalfWidth = car.Tuning.HalfExtents.x;
			obstacle.HalfLength = car.Tuning.HalfExtents.z;
			obstacle.Car = car.Index;
			obstacle.Wrecked = car.Wrecked;
			obstacles.push_back(obstacle);
		}

		traffic.AppendObstacles(obstacles, Player().Position, 100000.0f);

		for (std::size_t i = 0; i < cars.size(); ++i)
		{
			RaceCar& car = cars[i];

			if (!car.Body)
			{
				continue;
			}

			DriveInput input;
			const bool isPlayer = static_cast<int>(i) == player;

			if (racing && !car.Eliminated)
			{
				if (isPlayer && !IsPlayerAutopilot() && phase == RacePhase::Racing)
				{
					input = playerInput;
				}
				else
				{
					// The player is everyone's prey once they are close (Road Rage: always).
					const bool near = std::abs(car.Progress - Player().Progress) < 60.0f;
					const int target = session.Mode == GameMode::RoadRage || near ? player : -1;
					input = drivers[i].Think(car, *track, obstacles, time, dt, isPlayer ? -1 : target);

					if (isPlayer && session.Autopilot && RamTest() > 0 && phase == RacePhase::Racing && !car.Wrecked)
					{
						RamTraffic(car, input);
					}

					if (isPlayer && session.Autopilot && BoostTest() && phase == RacePhase::Racing)
					{
						car.Boost = 1.0f;
						input.Boost = true;
					}
				}
			}

			car.FixedStep(scene, *track, dt, input, time);

			if (isPlayer)
			{
				GodMode(scene, car, dt);
			}

			if (racing && !car.Wrecked && !car.Eliminated)
			{
				AvoidAssist(scene, car, dt);
			}

			if (!racing && world)
			{
				// Held on the line; the engine still revs.
				glm::vec3 v(0.0f);
				world->GetLinearVelocity(car.Body, v);
				world->SetLinearVelocity(car.Body, glm::vec3(0.0f, std::min(v.y, 0.0f), 0.0f));
				// No creeping or swinging round on the grid either.
				glm::vec3 w(0.0f);
				world->GetAngularVelocity(car.Body, w);
				world->SetAngularVelocity(car.Body, w - car.Up() * glm::dot(w, car.Up()));
				car.Velocity = glm::vec3(0.0f);
				const float rev = isPlayer ? std::max(playerInput.Throttle, playerInput.Boost ? 1.0f : 0.0f)
										   : 0.35f + 0.3f * std::sin(time * (3.0f + static_cast<float>(i)));
				car.EngineRpm += (std::clamp(rev, 0.1f, 1.0f) - car.EngineRpm) * std::min(1.0f, dt * 6.0f);

				if (isPlayer && phase == RacePhase::Countdown && countdown < 0.5f && playerInput.Throttle > 0.5f && car.Boost < 0.5f)
				{
					car.Boost = 0.5f; // Launch boost.
				}
			}
		}

		std::vector<glm::vec3> racers;
		racers.reserve(cars.size());

		for (const RaceCar& car : cars)
		{
			racers.push_back(car.Position);
		}

		traffic.SetHold(!racing, length - 160.0f, 250.0f); // The cleared stretch round the grid.
		traffic.SetViewer(Player().Position, [this, &scene](const glm::vec3& p) { return OnScreen(scene, p, 500.0f); });
		traffic.FixedStep(scene, *track, dt, racers);

		if (racing)
		{
			stepDt = dt;
			JudgeContacts(scene);
			Unpin(scene);
		}

		for (std::size_t i = 0; i < cars.size(); ++i)
		{
			RaceCar& car = cars[i];

			if (!car.Body)
			{
				continue;
			}

			// A hard stop against something that was not a car or traffic: a wall.
			// Only a near head-on hit wrecks; glancing blows are the barrier assist's job.
			const glm::vec3 before = Flat(car.PreStepVelocity);
			const float lost = glm::length(car.ImpactDelta);
			glm::vec3 wallNormal = lost > 1e-3f ? car.ImpactDelta / lost : glm::vec3(0.0f);

			// Against the barrier, measure the angle to the barrier itself: a nose corner digging
			// in at 30 degrees stops the car along its own velocity, which read as a head-on.
			if (lost > 1e-3f && car.Location.Valid)
			{
				const TrackSample& sample = track->GetPath(car.Location.Path).Samples[static_cast<std::size_t>(car.Location.Index)];
				const glm::vec3 inward = Flat(sample.Right) * (car.Location.Lateral >= 0.0f ? -1.0f : 1.0f);

				if (glm::length(inward) > 1e-3f && glm::dot(wallNormal, glm::normalize(inward)) > 0.3f)
				{
					wallNormal = glm::normalize(inward);
				}
			}

			float intoWall = -glm::dot(before, wallNormal);
			float squareness = glm::length(before) > 1.0f ? intoWall / glm::length(before) : 0.0f;
			const bool playerCar = i == static_cast<std::size_t>(player);
			// The end of a wall met nose first (the split where a shortcut leaves the road, a barrier
			// that steps in, a pillar): asked before the snag and scrape rules below, which would
			// otherwise hand the speed back and let the car drive on through it.
			const float speedInto = glm::length(before);
			const bool blunt = playerCar && racing && !car.Wrecked && !car.Invulnerable && car.RespawnShield <= 0.0f && contactUntil[i] < time &&
				speedInto > 19.0f && lost > std::max(7.0f, speedInto * 0.22f) && BluntWallAhead(scene, car, before, dt);

			if (playerCar && RamTest() == 3 && lost > 5.0f)
			{
				std::cout << "[Racing] ram: wall contact at " << speedInto << " m/s, lost " << lost << ", square " << squareness << ", blunt " << blunt << ", ahead "
						  << BluntWallAhead(scene, car, before, dt) << ", shield " << car.RespawnShield << ", wrecked " << car.Wrecked << std::endl;
			}

			// The player riding a wall is never wrecked by it: what the logs showed as 280 km/h
			// "square" hits while scraping along were the blunt ends of barriers (a gap at a
			// junction, a wall that steps in). Against the road's own inward direction, and only
			// with the nose actually pointed at the barrier, is it a crash. A blunt end met
			// travelling along the road gives the speed back instead.
			if (playerCar && car.Location.Valid && !car.Wrecked && !blunt)
			{
				const TrackSample& sample = track->GetPath(car.Location.Path).Samples[static_cast<std::size_t>(car.Location.Index)];
				glm::vec3 inward = Flat(sample.Right) * (car.Location.Lateral >= 0.0f ? -1.0f : 1.0f);
				glm::vec3 tangent = Flat(sample.Forward);

				if (glm::length(inward) > 1e-3f && glm::length(tangent) > 1e-3f)
				{
					inward = glm::normalize(inward);
					tangent = glm::normalize(tangent);
					const glm::vec3 nose = SafeNormalize(Flat(car.Forward()), tangent);
					const float roadInto = -glm::dot(before, inward);
					const float noseInto = -glm::dot(nose, inward);
					intoWall = std::min(intoWall, roadInto);
					squareness = std::min(squareness, noseInto);
					const float edge = sample.HalfWidth - std::abs(car.Location.Lateral);

					if (edge < car.Tuning.HalfExtents.z + 1.5f && contactUntil[i] < time && glm::dot(car.ImpactDelta, tangent) < -6.0f && noseInto < 0.45f &&
						glm::dot(before, tangent) > 10.0f)
					{
						if (auto* world = scene.GetPhysicsWorld())
						{
							const float along = glm::dot(before, tangent) * 0.93f;
							glm::vec3 v = tangent * along + inward * 2.5f;
							v.y = car.Velocity.y;
							world->SetLinearVelocity(car.Body, v);
							car.Velocity = v;
							car.ImpactDelta = glm::vec3(0.0f);
							car.Scrape = std::max(car.Scrape, 0.9f);
						}
					}
				}
			}
			// The player wrecks on a wall driving nose first into it (from about 90 km/h into the
			// wall), and sooner when a rival has just checked them into it; anything glancing or
			// scraping is let go.
			const bool isPlayer = i == static_cast<std::size_t>(player);
			const bool checked = car.LastHitBy >= 0 && time - car.LastHitTime < 1.5f;
			// A rival the player has just shunted goes into the wall easily (that is a takedown).
			const bool shuntedByPlayer = !isPlayer && car.LastHitBy == player && time - car.LastHitTime < 2.0f;
			const float wallLimit = isPlayer ? (checked ? (session.Level == Difficulty::Easy ? 26.0f : (session.Level == Difficulty::Hard ? 19.0f : 22.0f))
														: (session.Level == Difficulty::Easy ? 30.0f : (session.Level == Difficulty::Hard ? 22.0f : 25.0f)))
											 : (shuntedByPlayer ? 22.0f : 38.0f);
			const float squareLimit = isPlayer ? (checked ? 0.6f : 0.72f) : (shuntedByPlayer ? 0.45f : 0.75f);
			// Or simply very hard into it, nose well round toward it (37 degrees or more): the
			// strict head-on test alone let a 45-degree slam at full speed stop the car dead and
			// bounce it, instead of wrecking it.
			const float slamLimit = isPlayer ? (session.Level == Difficulty::Easy ? 36.0f : (session.Level == Difficulty::Hard ? 28.0f : 32.0f)) : 30.0f;

			// The road's collision is a chain of box slabs; the car's box can catch a slab edge on
			// a crest or a curve and stop dead in the middle of the road. The walls are only at
			// the edges, so a hard stop well inside the road with no car or traffic involved is a
			// snag: give the speed back instead of calling it a crash.
			bool nearEdge = true;

			if (car.Location.Valid)
			{
				const float halfWidth = track->GetPath(car.Location.Path).Samples[static_cast<std::size_t>(car.Location.Index)].HalfWidth;
				nearEdge = std::abs(car.Location.Lateral) > halfWidth - car.Tuning.HalfExtents.z - 1.0f;
			}

			car.SnagBudget = std::min(3.0f, car.SnagBudget + dt * 0.5f);

			if (!car.Wrecked && !blunt && !nearEdge && contactUntil[i] < time && lost > 5.0f && intoWall > 4.0f && car.SnagBudget >= 1.0f)
			{
				if (auto* world = scene.GetPhysicsWorld())
				{
					glm::vec3 v = car.PreStepVelocity;
					v.y = car.Velocity.y;
					world->SetLinearVelocity(car.Body, v);
					car.Velocity = v;
					car.ImpactDelta = glm::vec3(0.0f);
					car.SnagBudget -= 1.0f;
				}
			}

			// Getting nowhere (pinned against something while the wheels spin): put it back.
			if (racing && !car.Wrecked && !car.Finished)
			{
				if (car.Progress > car.ProgressMark + 8.0f)
				{
					car.ProgressMark = car.Progress;
					car.NoProgress = 0.0f;
				}
				else
				{
					car.NoProgress += dt;
				}

				if (car.NoProgress > 3.5f)
				{
					car.NoProgress = 0.0f;
					car.ProgressMark = car.Progress;
					car.StuckTime = 7.0f; // Respawns() takes it from here.
				}
			}

			if (racing && nearEdge && !car.Wrecked && contactUntil[i] < time && car.RespawnShield <= 0.0f && lost > (shuntedByPlayer ? 18.0f : (isPlayer ? 14.0f : 32.0f)) &&
				((intoWall > wallLimit && squareness > squareLimit) || (intoWall > slamLimit && squareness > 0.6f)))
			{
				car.WreckRule = 1;

				if (RaceLogLevel() >= 2)
				{
					const float halfWidth = car.Location.Valid ? track->GetPath(car.Location.Path).Samples[static_cast<std::size_t>(car.Location.Index)].HalfWidth : 0.0f;
					std::cout << "[Racing] wall " << car.Setup.Name << " speed " << glm::length(before) << " into " << intoWall << " square " << squareness << " path "
							  << car.Location.Path << " along " << car.Location.Along << " lateral " << car.Location.Lateral << " half " << halfWidth << " air "
							  << car.AirTime << '\n';
				}
				car.Wreck(scene, WreckCause::Wall, glm::vec3(0.0f), time);
				Emit(RaceEventKind::Impact, static_cast<int>(i), -1, 1.0f, car.Position + car.Forward() * car.Tuning.HalfExtents.z);
			}

			// A blunt wall end met head on (the split where a shortcut leaves the road, a wall that
			// steps in): the side-wall tests above read that as running along the road, so the
			// player neither wrecked nor got the speed back, and stopped dead against it. A big
			// stop with a wall right in front of the nose is a crash; with none it stays a snag.
			if (blunt && !car.Wrecked)
			{
				car.WreckRule = 6;

				if (RaceLogLevel() >= 2)
				{
					std::cout << "[Racing] blunt wall " << car.Setup.Name << " speed " << speedInto << " lost " << lost << " path " << car.Location.Path << " along "
							  << car.Location.Along << std::endl;
				}

				car.Wreck(scene, WreckCause::Wall, glm::vec3(0.0f), time);
				Emit(RaceEventKind::Impact, static_cast<int>(i), -1, 1.0f, car.Position + car.Forward() * car.Tuning.HalfExtents.z);
			}
			else if (racing && isPlayer && !car.Wrecked && !car.Invulnerable && contactUntil[i] < time && car.RespawnShield <= 0.0f)
			{
				const float speedBefore = glm::length(before);
				const float speedAfter = glm::length(Flat(car.Velocity));

				if (speedBefore > 22.0f && lost > 18.0f && speedAfter < speedBefore * 0.45f)
				{
					if (auto* world = scene.GetPhysicsWorld())
					{
						Engine::RaycastHit hit;
						Engine::CollisionLayer filter;
						filter.Layer = RaceLayers::Car;
						filter.Mask = RaceLayers::Wall;
						const glm::vec3 from = car.Position + glm::vec3(0.0f, 0.3f, 0.0f);

						if (world->Raycast(from, before / speedBefore, car.Tuning.HalfExtents.z + 2.0f, hit, filter))
						{
							car.WreckRule = 6;

							if (RaceLogLevel() >= 2)
							{
								std::cout << "[Racing] head-on wall " << car.Setup.Name << " speed " << speedBefore << " left " << speedAfter << " path " << car.Location.Path
										  << " along " << car.Location.Along << std::endl;
							}

							car.Wreck(scene, WreckCause::Wall, glm::vec3(0.0f), time);
							Emit(RaceEventKind::Impact, static_cast<int>(i), -1, 1.0f, car.Position + car.Forward() * car.Tuning.HalfExtents.z);
						}
					}
				}
			}

			// Thrown round by a hit until the car is travelling side-on (or backwards): it is over.
			if (racing && isPlayer && !car.Wrecked && !car.Invulnerable && car.RespawnShield <= 0.0f && time - knockedAt < 1.2f)
			{
				const glm::vec3 going = Flat(car.Velocity);
				const float speed = glm::length(going);

				if (speed > 14.0f && glm::dot(going / speed, SafeNormalize(Flat(car.Forward()), going / speed)) < (car.Drifting ? 0.2f : 0.55f))
				{
					car.WreckRule = 7;

					if (car.LastHitBy >= 0 && time - car.LastHitTime < 1.5f && !cars[static_cast<std::size_t>(car.LastHitBy)].Wrecked)
					{
						Takedown(scene, car.LastHitBy, player, 0, glm::vec3(0.0f));
					}
					else
					{
						car.Wreck(scene, WreckCause::Traffic, glm::vec3(0.0f), time);
					}

					Emit(RaceEventKind::Impact, player, -1, 1.0f, car.Position);
				}
			}

			if (car.Wrecked && !wasWrecked[i])
			{
				OnWrecked(scene, static_cast<int>(i));
			}

			wasWrecked[i] = car.Wrecked;

			if (racing)
			{
				UpdateProgress(car, dt);
				JudgeDanger(scene, car, dt);
			}
		}

		for (auto& cooldown : nearMissCooldown)
		{
			cooldown = std::max(0, cooldown - 1);
		}

		if (racing)
		{
			CrashBreaker(scene);
			Respawns(scene);
			UpdatePlaces();
			UpdatePace(dt);
			CatchUp(scene);
			CheckModeRules(scene);
		}
	}

	void RaceDirector::UpdateProgress(RaceCar& car, float dt)
	{
		(void)dt;
		const std::size_t i = static_cast<std::size_t>(car.Index);

		if (!car.Location.Valid || car.Eliminated)
		{
			return;
		}

		const float d = Delta(lastMain[i], car.MainDistance, length);

		if (std::abs(d) < 90.0f)
		{
			car.Progress += d;
		}

		lastMain[i] = car.MainDistance;
		const int lap = static_cast<int>(std::floor(car.Progress / length)) + 1;

		if (lap > car.Lap && !car.Finished)
		{
			car.Lap = lap;

			if (lap > 1 && lap <= laps)
			{
				Emit(RaceEventKind::Lap, car.Index, -1, static_cast<float>(lap));

				if (car.Index == player && lap == laps && session.Mode == GameMode::Race)
				{
					Emit(RaceEventKind::FinalLap, car.Index);
				}
			}
		}

		if (session.Mode == GameMode::Race && !car.Finished && car.Progress >= static_cast<float>(laps) * length)
		{
			car.Finished = true;
			car.FinishTime = raceTime;
			int place = 1;

			for (const RaceCar& other : cars)
			{
				if (&other != &car && other.Finished)
				{
					++place;
				}
			}

			car.Place = place;
			Emit(RaceEventKind::Finished, car.Index, -1, static_cast<float>(place));

			if (car.Index == player)
			{
				UpdatePlaces();
				FinishPlayer(place == 1 ? "WINNER" : Ordinal(place) + " PLACE");
			}
		}
	}

	void RaceDirector::AvoidAssist(Engine::Scene& scene, RaceCar& car, float dt)
	{
		auto* world = scene.GetPhysicsWorld();

		if (!world || !car.Body || !car.Grounded || car.ForwardSpeed < 12.0f)
		{
			return;
		}

		const glm::vec3 forward = SafeNormalize(Flat(car.Forward()), glm::vec3(0, 0, -1));
		const glm::vec3 right = glm::normalize(glm::cross(forward, glm::vec3(0, 1, 0)));
		// How much help: the player more so on easier settings; CPUs a little.
		float strength = 0.6f;

		if (car.Index == player)
		{
			strength = session.Level == Difficulty::Easy ? 1.3f : (session.Level == Difficulty::Hard ? 0.8f : 1.0f);
		}

		float push = 0.0f;

		for (const RoadObstacle& other : obstacles)
		{
			// Racers that are still driving are fair game for takedowns: no help there.
			if (other.Car == car.Index || (other.Car >= 0 && !other.Wrecked))
			{
				continue;
			}

			const glm::vec3 offset = Flat(other.Position - car.Position);
			const float ahead = glm::dot(offset, forward);

			if (ahead < 1.0f || ahead > 45.0f)
			{
				continue;
			}

			const glm::vec3 relative = Flat(other.Velocity - car.Velocity);
			const float closing = -glm::dot(relative, forward);

			if (closing < 6.0f)
			{
				continue;
			}

			const float t = (ahead - other.HalfLength - car.Tuning.HalfExtents.z) / closing;

			if (t < 0.05f || t > 0.9f)
			{
				continue;
			}

			// Where it will be beside us when we meet, and how much the two would overlap.
			const float lateral = glm::dot(offset + relative * t, right);
			const float clear = other.HalfWidth + car.Tuning.HalfExtents.x + 0.35f;
			const float overlap = clear - std::abs(lateral);

			if (overlap <= 0.0f)
			{
				continue;
			}

			// A clip off the corner becomes a near miss; dead centre gets only half the help
			// (toward the middle of the road), so you still have to steer.
			float side = lateral > 0.0f ? -1.0f : 1.0f;
			float share = 1.0f;

			if (std::abs(lateral) < clear * 0.3f)
			{
				side = car.Location.Valid && car.Location.Lateral > 0.0f ? -1.0f : 1.0f;
				share = 0.5f;
			}

			const float accel = std::min(overlap / std::max(t * t, 0.04f) * 1.4f, 28.0f) * strength * share;
			push += side * accel;
		}

		// Slide the body across directly (grip would eat a sideways velocity at once).
		if (std::abs(push) > 0.01f)
		{
			const float shift = std::clamp(push * dt * 0.35f, -0.09f, 0.09f);
			const glm::vec3 position = car.Position + right * shift;
			world->SetBodyPose(car.Body, { position, car.Rotation });
			car.Position = position;
		}
	}

	void RaceDirector::UpdatePlaces()
	{
		order.resize(cars.size());
		std::iota(order.begin(), order.end(), 0);
		const auto eliminatedRank = [&](int car)
		{
			const auto found = std::find(eliminatedOrder.begin(), eliminatedOrder.end(), car);
			return found == eliminatedOrder.end() ? -1 : static_cast<int>(found - eliminatedOrder.begin());
		};

		std::stable_sort(order.begin(), order.end(),
			[&](int a, int b)
			{
				const RaceCar& ca = cars[static_cast<std::size_t>(a)];
				const RaceCar& cb = cars[static_cast<std::size_t>(b)];

				if (ca.Eliminated != cb.Eliminated)
				{
					return !ca.Eliminated;
				}

				if (ca.Eliminated)
				{
					return eliminatedRank(a) > eliminatedRank(b); // Last out places highest.
				}

				if (ca.Finished != cb.Finished)
				{
					return ca.Finished;
				}

				if (ca.Finished)
				{
					return ca.FinishTime < cb.FinishTime;
				}

				return ca.Progress > cb.Progress;
			});

		for (std::size_t place = 0; place < order.size(); ++place)
		{
			cars[static_cast<std::size_t>(order[place])].Place = static_cast<int>(place) + 1;
		}
	}

	void RaceDirector::UpdatePace(float dt)
	{
		// The field races the player, not the clock. Every rival has a place it is trying to hold
		// round the player (some up the road, some on the bumper) and drives as fast as that takes,
		// boost and all; the places wander, so the order keeps changing. Over the last part of the
		// final lap that fades into plain racing speed, so the help never decides the finish.
		const RaceCar& me = Player();
		const float taper = LateTaper();
		const int level = session.Level == Difficulty::Easy ? 0 : session.Level == Difficulty::Hard ? 2 : 1;
		constexpr float nearest[] = { -55.0f, -32.0f, -18.0f }; // The last rival's place and the first one's, metres ahead of the player.
		constexpr float furthest[] = { 22.0f, 55.0f, 95.0f };
		constexpr float natural[] = { 0.9f, 0.98f, 1.05f };
		// What the player's car does over a lap: half of it on boost.
		const float typical = me.Tuning.TopSpeed * 0.5f + me.Tuning.BoostSpeed * 0.5f;
		const float now = me.Wrecked ? typical * 0.75f : std::max(me.Speed(), typical * 0.62f);
		playerPace = playerPace <= 0.0f ? typical * 0.8f : playerPace + (now - playerPace) * (1.0f - std::exp(-dt * 0.9f));
		const int rivals = std::max(static_cast<int>(cars.size()) - 1, 1);
		float leader = -1e9f;
		int slot = 0;

		for (RaceCar& car : cars)
		{
			leader = std::max(leader, car.Progress);

			if (car.Index == player)
			{
				continue;
			}

			const float skill = drivers[static_cast<std::size_t>(car.Index)].GetStyle().Skill;
			const float share = rivals > 1 ? static_cast<float>(slot) / static_cast<float>(rivals - 1) : 0.5f;
			const float phase1 = static_cast<float>(slot) * 2.4f + static_cast<float>(session.Seed % 63u);
			++slot;
			float place = glm::mix(nearest[level], furthest[level], share) + 24.0f * std::sin(raceTime * 0.085f + phase1) + 12.0f * std::sin(raceTime * 0.21f + phase1 * 1.7f);

			if (session.Mode == GameMode::RoadRage)
			{
				place = std::max(place, 0.0f) + 15.0f; // Prey: in front, where it can be hunted.
			}

			const float gap = car.Progress - me.Progress;
			const float top = std::max(car.Tuning.TopSpeed, 1.0f);
			// Closing on its place at up to 20 m/s, dropping back to it more gently (a rival that
			// brakes for the player looks like one).
			// Far up the road it waits: half a kilometre is not a race.
			const float ease = glm::mix(-9.0f, -28.0f, glm::smoothstep(90.0f, 320.0f, gap - place));
			const float chase = std::clamp((place - gap) * 0.22f, ease, 20.0f);
			const float hunting = (playerPace + chase) / top;
			const float racing = natural[level] * (0.95f + 0.07f * skill) * typical / top;
			car.SetPace(std::clamp(glm::mix(racing, hunting, taper), gap > 200.0f ? 0.6f : 0.78f, 1.6f));

			// Short of its place: boost to burn, so it can be seen (and heard) coming.
			if (place - gap > 12.0f && taper > 0.5f)
			{
				car.AddBoost(dt * 0.25f);
			}
		}

		// A little help for a player left far behind.
		const float behind = leader - me.Progress;
		Player().SetPace(behind > 220.0f && me.Place > 1 ? 1.04f : 1.0f);
	}

	void RaceDirector::JudgeContacts(Engine::Scene& scene)
	{
		auto* world = scene.GetPhysicsWorld();

		if (!world)
		{
			return;
		}

		for (const Engine::CollisionEvent& contact : world->GetCollisionEvents())
		{
			if (contact.Type != Engine::CollisionEventType::Started)
			{
				continue;
			}

			const int a = CarOf(contact.BodyA);
			const int b = CarOf(contact.BodyB);
			const int ta = a < 0 ? traffic.Find(contact.BodyA) : -1;
			const int tb = b < 0 ? traffic.Find(contact.BodyB) : -1;

			if (a >= 0 && b >= 0)
			{
				CarHitCar(scene, a, b, contact.Position);
			}
			else if (a >= 0 && tb >= 0)
			{
				CarHitTraffic(scene, a, tb, contact.Position);
			}
			else if (b >= 0 && ta >= 0)
			{
				CarHitTraffic(scene, b, ta, contact.Position);
			}

			if (a == player || b == player)
			{
				Steady(scene, Player());
			}
			else if (ta >= 0 && tb >= 0)
			{
				// Pile-ups: a loose car knocks the next one loose too, and the credit carries.
				TrafficCar& x = traffic.Cars()[static_cast<std::size_t>(ta)];
				TrafficCar& y = traffic.Cars()[static_cast<std::size_t>(tb)];

				if (x.Loose != y.Loose)
				{
					TrafficCar& loose = x.Loose ? x : y;
					const int still = x.Loose ? tb : ta;
					TrafficCar& hit = traffic.Cars()[static_cast<std::size_t>(still)];

					if (glm::length(loose.Velocity - hit.Velocity) > 8.0f)
					{
						const glm::vec3 v = hit.Velocity * 0.4f + loose.Velocity * 0.5f + glm::vec3(0.0f, 3.0f, 0.0f);
						traffic.Knock(scene, still, v, glm::vec3(Random() - 0.5f, Random() - 0.5f, Random() - 0.5f) * 4.0f, loose.HitBy, time);
						Emit(RaceEventKind::Impact, -1, -1, 0.6f, contact.Position);
					}
				}
			}
		}
	}

	void RaceDirector::CarHitCar(Engine::Scene& scene, int a, int b, const glm::vec3& position)
	{
		const std::size_t n = cars.size();
		float& cooldown = pairCooldown[static_cast<std::size_t>(std::min(a, b)) * n + static_cast<std::size_t>(std::max(a, b))];
		contactUntil[static_cast<std::size_t>(a)] = time + 0.15f;
		contactUntil[static_cast<std::size_t>(b)] = time + 0.15f;

		if (cooldown > time || phase != RacePhase::Racing && phase != RacePhase::Finished)
		{
			return;
		}

		cooldown = time + 0.45f;
		RaceCar& ca = cars[static_cast<std::size_t>(a)];
		RaceCar& cb = cars[static_cast<std::size_t>(b)];
		const glm::vec3 va = Flat(ca.PreStepVelocity);
		const glm::vec3 vb = Flat(cb.PreStepVelocity);
		const glm::vec3 n_ab = SafeNormalize(Flat(cb.Position - ca.Position), ca.Forward());
		const float closing = glm::dot(va - vb, n_ab);

		if (ca.Wrecked != cb.Wrecked)
		{
			// A wreck is blasted out of the way: the driving car keeps nearly all its speed and
			// the wreck is flung on up the road.
			RaceCar& moving = ca.Wrecked ? cb : ca;
			RaceCar& wreck = ca.Wrecked ? ca : cb;

			if (auto* world = scene.GetPhysicsWorld())
			{
				const glm::vec3 drive = Flat(moving.PreStepVelocity);
				const glm::vec3 away = SafeNormalize(Flat(wreck.Position - moving.Position), SafeNormalize(drive, moving.Forward()));
				world->AddForce(wreck.Body, drive * 0.6f + away * 6.0f + glm::vec3(0.0f, 4.0f, 0.0f), Engine::ForceMode::VelocityChange);
				glm::vec3 v = moving.PreStepVelocity * 0.95f;
				v.y = std::min(v.y, 0.5f);
				world->SetLinearVelocity(moving.Body, v);
				moving.Velocity = v;
			}

			Emit(RaceEventKind::Impact, moving.Index, -1, 0.6f, position);
			return;
		}

		if (ca.Wrecked || closing < 2.5f)
		{
			return;
		}

		const bool aAttacks = glm::dot(va, n_ab) > glm::dot(vb, -n_ab);
		RaceCar& attacker = aAttacks ? ca : cb;
		RaceCar& victim = aAttacks ? cb : ca;
		const glm::vec3 toVictim = aAttacks ? n_ab : -n_ab;
		// The player's rams always land (a smaller car still hits like a full-size one).
		const float power = std::max(attacker.Tuning.TakedownPower / std::max(victim.Tuning.TakedownPower, 0.1f), attacker.Index == player ? 0.9f : 0.0f);
		const float side = std::abs(glm::dot(toVictim, victim.Right()));
		bool towardWall = false;

		if (victim.Location.Valid)
		{
			const float halfWidth = track->GetPath(victim.Location.Path).Samples[static_cast<std::size_t>(victim.Location.Index)].HalfWidth;
			const TrackFrame frame = track->Sample(victim.Location.Path, victim.Location.Along);
			const glm::vec3 outward = frame.Right * (victim.Location.Lateral >= 0.0f ? 1.0f : -1.0f);
			// Never against the player: riding a wall while a CPU leans on you is not a crash.
			towardWall = victim.Index != player && std::abs(victim.Location.Lateral) > halfWidth - 4.0f && glm::dot(toVictim, outward) > 0.3f;
		}

		const bool headOn = glm::dot(attacker.Forward(), victim.Forward()) < -0.4f;
		const float score = closing * power * (0.8f + 0.6f * side) * (towardWall ? 1.6f : 1.0f);
		float threshold = 21.0f;

		if (victim.Index == player)
		{
			threshold = session.Level == Difficulty::Easy ? 60.0f : (session.Level == Difficulty::Hard ? 40.0f : 50.0f); // Rivals need a genuinely huge hit to take the player out.
		}
		else if (attacker.Index == player)
		{
			threshold = session.Level == Difficulty::Easy ? 9.0f : (session.Level == Difficulty::Hard ? 15.0f : 12.0f); // Taking rivals out is the fun: a solid hit does it.
		}

		Emit(RaceEventKind::Impact, attacker.Index, victim.Index, std::clamp(closing / 25.0f, 0.1f, 1.0f), position);

		if (victim.Index == player)
		{
			knockedAt = time;
			const float broadside = session.Level == Difficulty::Easy ? 21.0f : (session.Level == Difficulty::Hard ? 13.0f : 16.0f);

			// Rammed in the flank hard enough to be thrown round: that is a takedown, not a spin.
			if (side > 0.6f && closing > broadside && !headOn && victim.RespawnShield <= 0.0f && !victim.Invulnerable)
			{
				Takedown(scene, attacker.Index, victim.Index, towardWall ? 2 : 0, toVictim * (4.0f + closing * 0.4f));
				return;
			}
		}

		// The player flat out (200 km/h+) meeting a racer no bigger head-on: they go, we drive on.
		if (headOn && (attacker.Index == player || victim.Index == player))
		{
			RaceCar& me = attacker.Index == player ? attacker : victim;
			RaceCar& them = attacker.Index == player ? victim : attacker;
			const float mySize = me.Tuning.HalfExtents.x * me.Tuning.HalfExtents.z;
			const float theirSize = them.Tuning.HalfExtents.x * them.Tuning.HalfExtents.z;

			if (glm::length(Flat(me.PreStepVelocity)) > 45.0f && theirSize <= mySize * 1.05f)
			{
				if (auto* world = scene.GetPhysicsWorld())
				{
					glm::vec3 v = me.PreStepVelocity * 0.96f;
					v.y = std::min(v.y, 0.5f);
					world->SetLinearVelocity(me.Body, v);
					me.Velocity = v;
				}

				const glm::vec3 away = SafeNormalize(Flat(them.Position - me.Position), me.Forward());
				Takedown(scene, me.Index, them.Index, 0, away * 8.0f + Flat(me.PreStepVelocity) * 0.5f);
				return;
			}
		}

		// Racers meeting head-on only both crash when it is genuinely fast.
		if (headOn && closing > 55.0f && glm::length(va) > 28.0f)
		{
			if (attacker.RespawnShield <= 0.0f)
			{
				attacker.WreckRule = 3;
				attacker.Wreck(scene, WreckCause::Traffic, -toVictim * 4.0f, time);
			}

			if (victim.RespawnShield <= 0.0f)
			{
				victim.WreckRule = 3;
				victim.Wreck(scene, WreckCause::Traffic, toVictim * 4.0f, time);
			}

			return;
		}

		// The rammer drives on through: give back the speed the contact took.
		if (auto* world = scene.GetPhysicsWorld())
		{
			glm::vec3 v = attacker.PreStepVelocity * 0.96f;
			v.y = std::min(v.y, 0.5f);
			world->SetLinearVelocity(attacker.Body, v);
			attacker.Velocity = v;
		}

		if (score > threshold && victim.RespawnShield <= 0.0f)
		{
			Takedown(scene, attacker.Index, victim.Index, towardWall ? 2 : 0, toVictim * (4.0f + closing * 0.4f));
			return;
		}

		// A shunt: knock them off line and remember who did it.
		victim.LastHitBy = attacker.Index;
		victim.LastHitTime = time;

		if (auto* world = scene.GetPhysicsWorld())
		{
			if (victim.Index == player)
			{
				// Rivals lean on the player, they do not spin them round or stop them dead: a
				// small sideways shove and the speed kept.
				glm::vec3 v = victim.PreStepVelocity * 0.97f + Flat(toVictim) * std::min(closing * 0.12f, 2.0f);
				v.y = std::min(v.y, 0.5f);
				world->SetLinearVelocity(victim.Body, v);
				victim.Velocity = v;
			}
			else
			{
				world->AddForce(victim.Body, toVictim * std::min(closing * 0.35f, 5.0f), Engine::ForceMode::VelocityChange);
				world->SetAngularVelocity(victim.Body, victim.AngularVelocity + glm::vec3(0.0f, (Random() - 0.5f) * closing * 0.12f, 0.0f));
			}
		}

		attacker.AddBoost(0.08f);
		Emit(RaceEventKind::Shunt, attacker.Index, victim.Index, closing, position);
	}

	void RaceDirector::CarHitTraffic(Engine::Scene& scene, int carIndex, int trafficIndex, const glm::vec3& position)
	{
		RaceCar& car = cars[static_cast<std::size_t>(carIndex)];
		TrafficCar& other = traffic.Cars()[static_cast<std::size_t>(trafficIndex)];
		contactUntil[static_cast<std::size_t>(carIndex)] = time + 0.15f;
		knockedAt = carIndex == player ? time : knockedAt;
		const glm::vec3 rel = car.PreStepVelocity - other.Velocity;
		const float relSpeed = glm::length(Flat(rel));
		const glm::vec3 spin = glm::vec3(Random() - 0.5f, Random() - 0.5f, Random() - 0.5f) * 5.0f;

		if (car.Wrecked)
		{
			traffic.Knock(scene, trafficIndex, other.Velocity * 0.5f + rel * 0.4f + glm::vec3(0, 2.5f, 0), spin, car.LastHitBy, time);
			Emit(RaceEventKind::Impact, carIndex, -1, std::clamp(relSpeed / 30.0f, 0.2f, 1.0f), position);
			return;
		}

		if (other.Loose)
		{
			// Traffic thrown into a racer: a traffic takedown for whoever threw it.
			if (carIndex != player && relSpeed > 30.0f && other.HitBy >= 0 && other.HitBy != carIndex && car.RespawnShield <= 0.0f && time - other.HitTime < 4.0f)
			{
				Takedown(scene, other.HitBy, carIndex, 1, -rel * 0.3f);
			}
			else
			{
				// Tumbling debris is blasted aside; the car drives on.
				traffic.Knock(scene, trafficIndex, other.Velocity * 0.5f + rel * 0.6f + glm::vec3(0.0f, 3.0f, 0.0f), spin, other.HitBy, time);

				if (auto* world = scene.GetPhysicsWorld())
				{
					glm::vec3 v = car.PreStepVelocity * 0.95f;
					v.y = std::min(v.y, 0.5f);
					world->SetLinearVelocity(car.Body, v);
					car.Velocity = v;
				}
			}

			Emit(RaceEventKind::Impact, carIndex, -1, std::clamp(relSpeed / 30.0f, 0.2f, 1.0f), position);
			return;
		}

		if (RaceLogLevel() >= 2)
		{
			std::cout << "[Racing] traffic " << car.Setup.Name << " t " << time << " rel " << relSpeed << " heavy " << other.Heavy << " dot "
					  << glm::dot(other.Forward(), car.Forward()) << " loose " << other.Loose << std::endl;
		}

		const bool sameWay = glm::dot(other.Forward(), car.Forward()) > 0.3f;
		const bool oncoming = glm::dot(other.Forward(), car.Forward()) < -0.5f;
		const glm::vec3 heading = SafeNormalize(Flat(car.Forward()), glm::vec3(0, 0, -1));
		const glm::vec3 toOther = SafeNormalize(Flat(other.Position - car.Position), heading);
		const bool frontal = glm::dot(toOther, heading) > 0.8f;

		// The face of the traffic car that was hit (it is a box: side, nose or tail) and how fast
		// we drove into that face. Judging a bus by the line between the centres called most real
		// hits on it glances, and a "glance" that kept the speed pointed into the bus left the
		// physics to throw the car back out backwards.
		const glm::vec3 tf = SafeNormalize(Flat(other.Forward()), glm::vec3(0.0f, 0.0f, -1.0f));
		const glm::vec3 tr(-tf.z, 0.0f, tf.x);
		const glm::vec3 offset = Flat(car.Position - other.Position);
		const float faceX = glm::dot(offset, tr) / std::max(other.HalfExtents.x + car.Tuning.HalfExtents.x, 0.1f);
		const float faceZ = glm::dot(offset, tf) / std::max(other.HalfExtents.z + car.Tuning.HalfExtents.z, 0.1f);
		const glm::vec3 face = std::abs(faceX) > std::abs(faceZ) ? tr * (faceX >= 0.0f ? 1.0f : -1.0f) : tf * (faceZ >= 0.0f ? 1.0f : -1.0f);
		const float intoFace = -glm::dot(Flat(rel), face);

		// Off the face: whatever was driving into it is gone, the rest kept, a nudge away.
		const auto slideOff = [&](float keep, float out)
		{
			if (auto* world = scene.GetPhysicsWorld())
			{
				glm::vec3 v = Flat(car.PreStepVelocity);
				const float pressing = glm::dot(v, face);

				if (pressing < 0.0f)
				{
					v -= face * pressing;
				}

				v = v * keep + face * out;
				v.y = std::min(car.Velocity.y, 0.5f);
				world->SetLinearVelocity(car.Body, v);
				car.Velocity = v;
			}
		};

		if (sameWay && !other.Heavy)
		{
			// Traffic check: a car going our way (and no bigger than us) is smashed up the road
			// out of the way, however fast we hit it. Only buses and trucks stop us.
			const glm::vec3 launch = Flat(car.PreStepVelocity) * 1.2f + glm::vec3(0.0f, 4.0f, 0.0f) + car.Right() * (Random() - 0.5f) * 6.0f;
			traffic.Knock(scene, trafficIndex, launch, spin, carIndex, time);

			if (auto* world = scene.GetPhysicsWorld())
			{
				glm::vec3 v = car.PreStepVelocity * 0.95f;
				v.y = std::min(v.y, 0.5f);
				world->SetLinearVelocity(car.Body, v);
				car.Velocity = v;
			}

			car.AddBoost(0.11f);
			Emit(RaceEventKind::TrafficCheck, carIndex, trafficIndex, relSpeed, position);
			Emit(RaceEventKind::Impact, carIndex, -1, 0.5f, position);
			return;
		}

		// What wrecks: square on the nose into oncoming traffic at a real closing speed, or square
		// into a bus or truck. Anything off the corner glances off.
		float trafficLimit = 1000.0f;

		// Only a genuinely fast hit kills: our own speed must be high, not just the closing speed.
		const float ownSpeed = glm::length(Flat(car.PreStepVelocity));

		// The player at 200 km/h+ is the bigger hammer: anything no bigger than us is smashed.
		if (carIndex == player && ownSpeed > 55.0f && !other.Heavy &&
			other.HalfExtents.x * other.HalfExtents.z <= car.Tuning.HalfExtents.x * car.Tuning.HalfExtents.z * 1.05f)
		{
			const glm::vec3 launch = Flat(car.PreStepVelocity) * 0.7f + toOther * 10.0f + glm::vec3(0.0f, 6.0f, 0.0f);
			traffic.Knock(scene, trafficIndex, launch, spin * 1.5f, carIndex, time);

			if (auto* world = scene.GetPhysicsWorld())
			{
				glm::vec3 v = car.PreStepVelocity * 0.95f;
				v.y = std::min(v.y, 0.5f);
				world->SetLinearVelocity(car.Body, v);
				car.Velocity = v;
			}

			car.AddBoost(0.14f);
			Emit(RaceEventKind::TrafficCheck, carIndex, trafficIndex, relSpeed, position);
			Emit(RaceEventKind::Impact, carIndex, -1, 0.8f, position);
			return;
		}

		if (frontal && oncoming && ownSpeed > (other.Heavy ? 24.0f : 32.0f))
		{
			trafficLimit = other.Heavy ? 36.0f : 50.0f;
		}

		// A bus or truck: driving square into any face of it fast is a crash, whatever the angle
		// between the centres.
		if (other.Heavy && ownSpeed > 15.0f)
		{
			trafficLimit = HeavyHeadOn(car, other, stepDt) || intoFace > (carIndex == player ? 17.0f : 15.0f) ? 0.0f : 1000.0f;
		}

		if (relSpeed <= trafficLimit && relSpeed > 6.0f && !other.Heavy)
		{
			// Anything smaller below the kill line is smashed out of the way.
			const glm::vec3 launch = Flat(car.PreStepVelocity) * 0.9f + toOther * 8.0f + glm::vec3(0.0f, 4.0f, 0.0f);
			traffic.Knock(scene, trafficIndex, launch, spin, carIndex, time);

			if (auto* world = scene.GetPhysicsWorld())
			{
				glm::vec3 v = car.PreStepVelocity * 0.93f;
				v.y = std::min(v.y, 0.5f);
				world->SetLinearVelocity(car.Body, v);
				car.Velocity = v;
			}

			car.AddBoost(0.07f);
			Emit(RaceEventKind::Impact, carIndex, -1, 0.6f, position);
			return;
		}

		if (relSpeed <= trafficLimit && relSpeed > 6.0f)
		{
			// Glance: bounce off sideways keeping most of the speed, and send the traffic spinning
			// (a bus barely moves).
			slideOff(other.Heavy ? 0.85f : 0.92f, 2.5f);

			if (!other.Heavy)
			{
				traffic.Knock(scene, trafficIndex, other.Velocity * 0.4f + rel * 0.5f + glm::vec3(0.0f, 2.0f, 0.0f), spin, carIndex, time);
			}

			car.LastHitBy = -1;
			Emit(RaceEventKind::Impact, carIndex, -1, 0.5f, position);
			return;
		}

		if (relSpeed > trafficLimit && car.RespawnShield <= 0.0f)
		{
			car.WreckRule = 5;
			car.Wreck(scene, WreckCause::Traffic, -Flat(rel) * 0.15f, time);

			if (!other.Heavy)
			{
				traffic.Knock(scene, trafficIndex, other.Velocity * 0.3f + rel * 0.5f + glm::vec3(0.0f, 3.0f, 0.0f), spin, carIndex, time);
			}

			Emit(RaceEventKind::Impact, carIndex, -1, 1.0f, position);
			return;
		}

		if (other.Heavy)
		{
			// Leaning on a bus: one knock, not a sting every time the contact re-forms.
			if (time - trafficImpactAt[static_cast<std::size_t>(carIndex)] > 0.8f)
			{
				trafficImpactAt[static_cast<std::size_t>(carIndex)] = time;
				Emit(RaceEventKind::Impact, carIndex, -1, 0.3f, position);
			}

			// Brushing a bus: slide off it instead of pressing into it (which the physics answered
			// by shoving the car back out).
			if (relSpeed > 3.0f)
			{
				slideOff(carIndex == player ? 0.92f : 0.85f, 1.5f);
			}

			return;
		}

		if (carIndex == player)
		{
			KeepPace(scene, car, 0.94f, glm::vec3(0.0f));
		}

		traffic.Knock(scene, trafficIndex, other.Velocity * 0.4f + rel * 0.6f + glm::vec3(0.0f, 1.0f, 0.0f), spin * 0.3f, carIndex, time);
		Emit(RaceEventKind::Impact, carIndex, -1, 0.3f, position);
	}

	bool RaceDirector::BluntWallAhead(Engine::Scene& scene, const RaceCar& car, const glm::vec3& travel, float dt) const
	{
		auto* world = scene.GetPhysicsWorld();
		const float speed = glm::length(travel);

		if (!world || speed < 1.0f)
		{
			return false;
		}

		const glm::vec3 along = travel / speed;
		const glm::vec3 across(-along.z, 0.0f, along.x);
		Engine::CollisionLayer filter;
		filter.Layer = RaceLayers::Car;
		filter.Mask = RaceLayers::Wall;
		// From where the car was before the hit (it may have bounced clear, or be a little way in),
		// across the middle three quarters of its width. A wall being scraped is met at a grazing
		// angle or only by the outermost ray; a blunt end or a gore stops two or more of them.
		const glm::vec3 from = car.Position - along * (speed * dt * 2.0f) + glm::vec3(0.0f, 0.25f, 0.0f);
		const float reach = car.Tuning.HalfExtents.z + speed * dt * 3.0f + 1.6f;
		int stopped = 0;

		for (const float side : { -0.75f, -0.35f, 0.0f, 0.35f, 0.75f })
		{
			Engine::RaycastHit hit;

			if (world->Raycast(from + across * (side * car.Tuning.HalfExtents.x), along, reach, hit, filter) && glm::dot(Flat(hit.Normal), along) < -0.62f)
			{
				++stopped;
			}
		}

		return stopped >= 2;
	}

	void RaceDirector::RamTraffic(const RaceCar& car, DriveInput& input)
	{
		const glm::vec3 nose = SafeNormalize(Flat(car.Forward()), glm::vec3(0.0f, 0.0f, -1.0f));
		const glm::vec3 right(-nose.z, 0.0f, nose.x);

		if (RamTest() == 3)
		{
			RamWallEnd(car, nose, right, input);
			return;
		}

		if (RamTest() == 4)
		{
			// Into the barrier for two seconds, steering as hard as a driver who misjudged it, then
			// off it again; the left one next time.
			const float cycle = std::fmod(time, 4.0f);
			const float side = std::fmod(time, 8.0f) < 4.0f ? 1.0f : -1.0f;
			input.Steer = cycle < 2.0f ? side * (std::fmod(time, 16.0f) < 8.0f ? 0.45f : 1.0f) : input.Steer;
			input.Drift = false;
			const glm::vec3 tangent = Flat(track->Sample(car.Location.Path, car.Location.Along).Forward);
			std::cout << "[Racing] lean " << time << ' ' << cycle << ' ' << car.Location.Lateral << ' ' << car.Location.Along << ' ' << glm::length(car.Velocity) << ' '
					  << std::atan2(glm::dot(nose, glm::vec3(-tangent.z, 0.0f, tangent.x)), glm::dot(nose, tangent)) << ' ' << car.AngularVelocity.y << ' '
					  << glm::length(car.ImpactDelta) << ' ' << car.Position.y << ' ' << car.Location.Path << '\n';
			return;
		}

		if (RamTest() == 5)
		{
			if (looseTrack != track)
			{
				looseTrack = track;
				loose.clear();

				for (const LooseThing& thing : PlaceExtras(*track).Things)
				{
					loose.push_back(thing.At);
				}
			}

			float nearest = 110.0f;
			glm::vec3 to(0.0f);

			for (const glm::vec3& at : loose)
			{
				const glm::vec3 way = Flat(at - car.Position);
				const float ahead = glm::dot(way, nose);

				if (std::abs(at.y - car.Position.y) < 5.0f && ahead > 6.0f && ahead < nearest && std::abs(glm::dot(way, right)) < 2.0f + ahead * 0.16f)
				{
					nearest = ahead;
					to = way;
				}
			}

			if (nearest < 110.0f)
			{
				input.Steer = std::clamp(glm::dot(to, right) / nearest * 5.0f, -1.0f, 1.0f);
				input.Drift = false;
			}

			return;
		}

		const TrafficCar* best = nullptr;
		float nearest = 140.0f;

		for (const TrafficCar& other : traffic.Cars())
		{
			const glm::vec3 to = Flat(other.Position - car.Position);
			const float ahead = glm::dot(to, nose);

			if (other.Heavy && !other.Loose && ahead > 4.0f && ahead < nearest && std::abs(glm::dot(to, right)) < 4.0f + ahead * 0.35f)
			{
				nearest = ahead;
				best = &other;
			}
		}

		if (!best)
		{
			return;
		}

		const float closing = std::max(glm::dot(Flat(car.Velocity - best->Velocity), nose), 8.0f);
		const glm::vec3 meet = Flat(best->Position + best->Velocity * std::min(nearest / closing, 2.0f) - car.Position);
		// Off centre: about half the car's width meets the corner.
		const float aside = RamTest() == 2 ? best->HalfExtents.x : 0.0f;
		input.Steer = std::clamp((glm::dot(meet, right) + aside) / std::max(glm::dot(meet, nose), 4.0f) * 5.0f, -1.0f, 1.0f);
		input.Throttle = 1.0f;
		input.Brake = 0.0f;
		input.Drift = false;
	}

	void RaceDirector::RamWallEnd(const RaceCar& car, const glm::vec3& nose, const glm::vec3& right, DriveInput& input)
	{
		if (!car.Location.Valid || car.Location.Path != 0)
		{
			return;
		}

		// The next place a barrier starts after a gap: the split where a shortcut leaves the road.
		const auto& samples = track->Main().Samples;
		const int count = static_cast<int>(samples.size());

		for (int i = car.Location.Index + 1; i < car.Location.Index + 90; ++i)
		{
			const TrackSample& before = samples[static_cast<std::size_t>(i % count)];
			const TrackSample& at = samples[static_cast<std::size_t>((i + 1) % count)];

			for (const float side : { -1.0f, 1.0f })
			{
				const std::uint16_t flag = side > 0.0f ? TrackNoWallRight : TrackNoWallLeft;

				if (!(before.Flags & flag) || (at.Flags & flag))
				{
					continue;
				}

				const glm::vec3 to = Flat(at.Position + at.Right * (side * (at.HalfWidth + 0.9f)) - car.Position);
				const float ahead = glm::dot(to, nose);

				if (ahead < 3.0f)
				{
					continue;
				}

				input.Steer = std::clamp(glm::dot(to, right) / ahead * 16.0f, -1.0f, 1.0f);
				input.Throttle = 1.0f;
				input.Brake = 0.0f;
				input.Drift = false;

				if (ahead < 8.0f && time > ramSaid + 1.0f)
				{
					ramSaid = time;
					std::cout << "[Racing] ram: wall end " << ahead << " m ahead, " << glm::dot(to, right) << " m aside, at " << car.Speed() << " m/s" << std::endl;
				}

				return;
			}
		}
	}

	bool RaceDirector::HeavyHeadOn(const RaceCar& car, const TrafficCar& other, float dt) const
	{
		// Contacts are judged after the step that made them: closing on a bus at 120 m/s the boxes
		// are already two metres into each other, and the deepest overlap then says "side" for a
		// nose-to-nose hit half a lane off centre. Rewind along the closing velocity and find the
		// face the car came in through instead.
		const glm::vec3 tf = SafeNormalize(Flat(other.Forward()), glm::vec3(0.0f, 0.0f, -1.0f));
		const glm::vec3 tr(-tf.z, 0.0f, tf.x);
		const glm::vec3 rel = Flat(car.PreStepVelocity - other.Velocity);
		const glm::vec3 nose = SafeNormalize(Flat(car.Forward()), tf);
		const glm::vec3 side(-nose.z, 0.0f, nose.x);
		// The car's box as seen along the traffic car's axes.
		const float carX = std::abs(glm::dot(side, tr)) * car.Tuning.HalfExtents.x + std::abs(glm::dot(nose, tr)) * car.Tuning.HalfExtents.z;
		const float carZ = std::abs(glm::dot(side, tf)) * car.Tuning.HalfExtents.x + std::abs(glm::dot(nose, tf)) * car.Tuning.HalfExtents.z;
		const float hx = other.HalfExtents.x + carX;
		const float hz = other.HalfExtents.z + carZ;
		const float back = std::max(dt * 3.0f, 0.06f);
		const glm::vec3 offset = Flat(car.Position - other.Position) - rel * back;
		const float ox = glm::dot(offset, tr);
		const float oz = glm::dot(offset, tf);
		const float vx = glm::dot(rel, tr);
		const float vz = glm::dot(rel, tf);
		const auto entry = [](float o, float v, float h)
		{
			return std::abs(v) < 1e-3f ? (std::abs(o) <= h ? -1e9f : 1e9f) : ((v > 0.0f ? -h : h) - o) / v;
		};
		const float tx = entry(ox, vx, hx);
		const float tz = entry(oz, vz, hz);
		const bool throughEnd = tz >= tx;
		const float into = throughEnd ? std::abs(vz) : std::abs(vx);
		const float relSpeed = glm::length(rel);

		if (relSpeed < 1.0f)
		{
			return false;
		}

		// How much of the car's width the end of the bus catches: a mirror-width clip still glances.
		const float across = std::abs(ox + vx * std::max(tz, 0.0f));
		const float caught = throughEnd ? std::clamp((hx - across) / std::max(2.0f * car.Tuning.HalfExtents.x, 0.1f), 0.0f, 1.0f) : 1.0f;
		// The nose has to be what meets it (being rear-ended or side-swiped by a bus is a shove).
		const bool nosed = glm::dot(nose, rel / relSpeed) > 0.35f;
		return nosed && caught > 0.22f && into > 14.0f && into > relSpeed * 0.42f;
	}

	void RaceDirector::Steady(Engine::Scene& scene, RaceCar& car)
	{
		// A knock never spins the player round: the yaw the drive model asked for is all it keeps
		// (the contact's own spin used to throw the car sideways or backwards).
		auto* world = scene.GetPhysicsWorld();

		if (!world || !car.Body || car.Wrecked)
		{
			return;
		}

		const glm::vec3 w = car.Up() * car.LastYawSet;
		world->SetAngularVelocity(car.Body, w);
		car.AngularVelocity = w;
	}

	void RaceDirector::KeepPace(Engine::Scene& scene, RaceCar& car, float keep, const glm::vec3& shove)
	{
		auto* world = scene.GetPhysicsWorld();

		if (!world || !car.Body || car.Wrecked)
		{
			return;
		}

		glm::vec3 v = car.PreStepVelocity * keep + shove;
		v.y = std::min(v.y, 0.5f);
		world->SetLinearVelocity(car.Body, v);
		car.Velocity = v;
	}

	bool RaceDirector::OnScreen(Engine::Scene& scene, const glm::vec3& position, float range) const
	{
		// What the chase camera would show counts as seen even while a cinematic camera (a crash,
		// a takedown, the crash breaker) looks elsewhere: cars placed "unseen" up the road from a
		// side-on crash shot used to be sitting right there when the chase camera came back.
		if (const RaceCar& me = Player(); me.Location.Valid && track)
		{
			const glm::vec3 ahead = SafeNormalize(Flat(track->Sample(0, me.MainDistance).Forward), glm::vec3(0.0f, 0.0f, -1.0f));
			const glm::vec3 eye = me.Position - ahead * 8.0f + glm::vec3(0.0f, 2.5f, 0.0f);
			const glm::vec3 to = position - eye;
			const float flat = glm::length(Flat(to));

			if (flat < std::min(range, 350.0f) && flat > 0.1f && glm::dot(Flat(to) / flat, ahead) > 0.55f) // Past ~350 m a car is lost in the haze.
			{
				return true;
			}
		}

		auto* cameras = scene.GetCameraSystem();

		if (!cameras)
		{
			return glm::distance(position, Player().Position) < range * 0.4f;
		}

		const auto screen = cameras->WorldToScreen(position + glm::vec3(0.0f, 1.0f, 0.0f));

		if (!screen)
		{
			return false;
		}

		const float w = static_cast<float>(cameras->GetSurfaceWidth());
		const float h = static_cast<float>(cameras->GetSurfaceHeight());
		return screen->z > 0.0f && screen->z < range && screen->x > -120.0f && screen->x < w + 120.0f && screen->y > -120.0f && screen->y < h + 120.0f;
	}

	void RaceDirector::PlaceRival(Engine::Scene& scene, RaceCar& car, float target, float speed, float step, std::vector<glm::vec3>& avoid)
	{
		const std::size_t i = static_cast<std::size_t>(car.Index);
		const float main = std::fmod(std::fmod(target, length) + length, length);
		car.Location.Path = 0;
		car.Location.Along = main;
		car.Location.Index = static_cast<int>(main / std::max(track->GetPath(0).Spacing, 0.1f));
		car.Location.MainDistance = main;
		car.Location.Valid = true;
		car.FollowPath = 0;
		car.Respawn(scene, *track, time, avoid, 0.0f, step);
		car.MainDistance = car.Location.MainDistance;
		car.Progress = target + Delta(main, car.MainDistance, length);
		car.ProgressMark = car.Progress;
		car.RespawnShield = 0.0f; // A warp, not a crash: fair game straight away.
		lastMain[i] = car.MainDistance;
		wasWrecked[i] = false;
		avoid.push_back(car.Position);

		if (speed > 0.0f)
		{
			car.Launch(scene, speed);
		}
	}

	float RaceDirector::HiddenBehind(Engine::Scene& scene, float from) const
	{
		const RaceCar& me = Player();

		// Walk back until a ~30 m stretch is all out of the camera's view (the lane hunt only walks
		// further back from there, so it stays hidden too).
		for (float back = from; back < from + 300.0f; back += 15.0f)
		{
			bool seen = false;

			for (float k = 0.0f; k <= 30.0f && !seen; k += 15.0f)
			{
				const float main = std::fmod(std::fmod(me.Progress - back + k, length) + length, length);
				seen = OnScreen(scene, track->Sample(0, main).Position, 900.0f);
			}

			if (!seen)
			{
				return me.Progress - back;
			}
		}

		return me.Progress - from - 300.0f;
	}

	float RaceDirector::LateTaper() const
	{
		if (session.Mode != GameMode::Race)
		{
			return 1.0f;
		}

		// Full help until ~40% into the final lap, none over the last ~40%.
		const float left = static_cast<float>(laps) * length - Player().Progress;
		return std::clamp((left - 0.4f * length) / (0.2f * length), 0.0f, 1.0f);
	}

	bool RaceDirector::HideRespawn(Engine::Scene& scene, RaceCar& car, std::vector<glm::vec3>& avoid)
	{
		const RaceCar& me = Player();

		if (car.Index == player || phase != RacePhase::Racing || !me.Location.Valid || !OnScreen(scene, car.Position, 900.0f))
		{
			return false;
		}

		const float gap = car.Progress - me.Progress;
		const float speed = std::clamp(me.Speed() * 0.9f, 25.0f, 60.0f);

		if (gap > 0.0f)
		{
			// Crashed up ahead: on up the road, past where the player can see, keeping its place.
			for (float out = gap + 40.0f; out < gap + 320.0f; out += 20.0f)
			{
				bool seen = false;

				for (float k = -20.0f; k <= 40.0f && !seen; k += 15.0f)
				{
					const float main = std::fmod(std::fmod(me.Progress + out + k, length) + length, length);
					seen = OnScreen(scene, track->Sample(0, main).Position, 900.0f);
				}

				if (!seen)
				{
					PlaceRival(scene, car, me.Progress + out, speed, 25.0f, avoid);

					if (!OnScreen(scene, car.Position, 900.0f))
					{
						return true;
					}
				}
			}
		}

		// Otherwise back in behind, out of the mirrors' reach.
		PlaceRival(scene, car, HiddenBehind(scene, std::max(90.0f, -gap)), speed, -25.0f, avoid);
		return true;
	}

	void RaceDirector::CatchUp(Engine::Scene& scene)
	{
		if (phase != RacePhase::Racing || catchUpAt.size() != cars.size())
		{
			return;
		}

		const RaceCar& me = Player();

		if (me.Wrecked || !me.Location.Valid)
		{
			return;
		}

		const bool rage = session.Mode == GameMode::RoadRage;
		std::vector<glm::vec3> avoid;

		for (const TrafficCar& other : traffic.Cars())
		{
			avoid.push_back(other.Position);
		}

		for (const RaceCar& other : cars)
		{
			avoid.push_back(other.Position);
		}

		const auto spare = [&](const RaceCar& car)
		{
			return car.Index != player && car.Body && !car.Wrecked && !car.Eliminated && !car.Finished &&
				time >= catchUpAt[static_cast<std::size_t>(car.Index)];
		};

		if (rage)
		{
			// Road Rage: the pack is prey. Whenever the hunt runs dry ahead of the player, a flock of
			// rivals (all from out of sight behind) is dropped well up the road, only where the camera
			// can't see (round a bend, over a crest, past the haze), slower than the player so they
			// get run down. Their markers show before the cars do. Any car that would land in view
			// goes back in behind instead.
			int ahead = 0;

			for (const RaceCar& car : cars)
			{
				const float gap = car.Progress - me.Progress;
				ahead += car.Index != player && !car.Wrecked && !car.Eliminated && gap > 0.0f && gap < 450.0f ? 1 : 0;
			}

			if (ahead >= 3 || time < flockAt)
			{
				return;
			}

			std::vector<RaceCar*> flock;

			for (RaceCar& car : cars)
			{
				const float gap = car.Progress - me.Progress;

				if (spare(car) && (gap < -60.0f || gap > 700.0f) && !OnScreen(scene, car.Position, 900.0f))
				{
					flock.push_back(&car);
				}
			}

			std::sort(flock.begin(), flock.end(), [](const RaceCar* a, const RaceCar* b) { return a->Progress < b->Progress; });
			flock.resize(std::min<std::size_t>(flock.size(), 3 + static_cast<std::size_t>(Random() * 2.99f)));

			if (flock.empty())
			{
				return;
			}

			const float speedNow = std::max(me.Speed(), 30.0f);
			const float start = 300.0f + std::min(speedNow - 30.0f, 40.0f) * 2.5f;

			for (float out = start; out <= start + 300.0f; out += 25.0f)
			{
				bool seen = false;

				// The whole stretch the flock (and a lane hunt past it) could use, with a margin either side.
				for (float along = -25.0f; along <= 100.0f && !seen; along += 12.5f)
				{
					const float main = std::fmod(std::fmod(me.Progress + out + along, length) + length, length);
					seen = OnScreen(scene, track->Sample(0, main).Position, 900.0f);
				}

				if (seen)
				{
					continue;
				}

				flockAt = time + 6.0f;
				int dropped = 0;

				for (std::size_t k = 0; k < flock.size(); ++k)
				{
					RaceCar& car = *flock[k];
					PlaceRival(scene, car, me.Progress + out + 11.0f * static_cast<float>(k), std::clamp(speedNow * 0.72f, 32.0f, 58.0f), 12.0f, avoid);
					catchUpAt[static_cast<std::size_t>(car.Index)] = time + 8.0f;

					if (OnScreen(scene, car.Position, 900.0f))
					{
						PlaceRival(scene, car, HiddenBehind(scene, 120.0f), std::clamp(speedNow * 1.05f, 32.0f, 75.0f), -25.0f, avoid);
					}
					else
					{
						++dropped;
					}
				}

				if (RaceLogLevel() >= 2)
				{
					std::cout << "[Racing] flock of " << dropped << "/" << flock.size() << " dropped " << out << " m ahead" << std::endl;
				}

				return;
			}

			return;
		}

		// Races: a rival left far behind (out of sight) is brought back in behind the player, well
		// out of view, a touch quicker than the player so it can close in over the next stretch.
		// Only through the middle of the race; none late in the final lap.
		if (LateTaper() < 0.99f)
		{
			return;
		}

		for (RaceCar& car : cars)
		{
			if (!spare(car) || me.Progress - car.Progress < 120.0f || OnScreen(scene, car.Position, 900.0f))
			{
				continue;
			}

			catchUpAt[static_cast<std::size_t>(car.Index)] = time + 6.0f;
			const float back = 60.0f + 15.0f * static_cast<float>(car.Index % 4);
			PlaceRival(scene, car, HiddenBehind(scene, back), std::clamp(me.Speed() * 1.08f, 30.0f, 78.0f), -25.0f, avoid);

			if (RaceLogLevel() >= 2)
			{
				std::cout << "[Racing] catch-up " << car.Setup.Name << " to " << (me.Progress - car.Progress) << " m behind" << std::endl;
			}
		}
	}

	void RaceDirector::Unpin(Engine::Scene& scene)
	{
		auto* world = scene.GetPhysicsWorld();
		auto& list = traffic.Cars();

		if (!world || unpinCooldown.size() != list.size())
		{
			return;
		}

		for (RaceCar& car : cars)
		{
			if (!car.Body || car.Wrecked || car.Eliminated)
			{
				continue;
			}

			const glm::vec3 heading = SafeNormalize(Flat(car.Forward()), glm::vec3(0, 0, -1));

			for (std::size_t t = 0; t < list.size(); ++t)
			{
				TrafficCar& other = list[t];
				const glm::vec3 d = Flat(car.Position - other.Position);

				if (glm::dot(d, d) > 14.0f * 14.0f || std::abs(car.Position.y - other.Position.y) > 3.0f)
				{
					continue;
				}

				// Touching, in the traffic car's own frame (a little slack for the racer's angle).
				const glm::vec3 tf = SafeNormalize(Flat(other.Forward()), glm::vec3(0, 0, -1));
				const glm::vec3 tr = glm::vec3(-tf.z, 0.0f, tf.x);
				const float reach = std::max(car.Tuning.HalfExtents.x, car.Tuning.HalfExtents.z * 0.6f) + 0.35f;
				const float lx = glm::dot(d, tr);
				const float lz = glm::dot(d, tf);

				if (std::abs(lx) > other.HalfExtents.x + reach || std::abs(lz) > other.HalfExtents.z + reach)
				{
					continue;
				}

				const glm::vec3 toOther = SafeNormalize(-d, heading);
				glm::vec3 v = car.Velocity;

				// Found well inside a bus or truck (a respawn, the takedown cam's autopilot): no way
				// to slide out of that, so the truck goes instead.
				const bool buried = std::abs(lx) < other.HalfExtents.x * 0.75f && std::abs(lz) < other.HalfExtents.z * 0.75f;

				if (!other.Heavy || other.Loose || buried)
				{
					// Anything car-sized (or already wrecked, buses too) is weightless to a driving
					// car: blasted up the road, and the car never loses speed to it.
					if (unpinCooldown[t] <= time)
					{
						unpinCooldown[t] = time + 0.25f;
						const float push = std::max(glm::length(Flat(car.PreStepVelocity)), 12.0f);
						// A wreck (already loose) goes flying: up and away off the racing line.
						const float lift = other.Loose ? 7.0f + push * 0.06f : 5.0f;
						const glm::vec3 launch = heading * push * (other.Loose ? 1.3f : 1.15f) + toOther * (other.Loose ? 12.0f : 9.0f) + glm::vec3(0.0f, lift, 0.0f);
						const glm::vec3 spin = glm::vec3(Random() - 0.5f, Random() - 0.5f, Random() - 0.5f) * (other.Loose ? 8.0f : 5.0f);
						traffic.Knock(scene, static_cast<int>(t), launch, spin, other.Loose ? other.HitBy : car.Index, time);

						// Felt every time (a fresh car smashed aside used to make no shake at all).
						Emit(RaceEventKind::Impact, car.Index, -1, other.Loose ? 0.35f : 0.6f, other.Position);
					}

					// Keep the speed we had before touching it.
					glm::vec3 keep = car.PreStepVelocity;
					keep.y = std::min(car.Velocity.y, 0.5f);

					if (glm::length(Flat(keep)) > glm::length(Flat(v)))
					{
						v = keep;
					}
				}
				else if (car.RespawnShield <= 0.0f && !car.Invulnerable && HeavyHeadOn(car, other, stepDt))
				{
					// Driven into the front, back or side of it with the contact already open (a lean
					// that turned into a hit, a box that tunnelled in): that is a crash, not a slide.
					car.WreckRule = 5;
					car.Wreck(scene, WreckCause::Traffic, -Flat(car.PreStepVelocity - other.Velocity) * 0.15f, time);
					Emit(RaceEventKind::Impact, car.Index, -1, 1.0f, car.Position + heading * car.Tuning.HalfExtents.z);
					break;
				}
				else
				{
					if (car.Index == player && RamTest() > 0 && time > ramSaid + 0.5f)
					{
						ramSaid = time;
						std::cout << "[Racing] ram: slid off at " << glm::length(Flat(car.PreStepVelocity - other.Velocity)) << " m/s, across " << lx << " of " << other.HalfExtents.x + reach
								  << ", along " << lz << " of " << other.HalfExtents.z + reach << '\n';
					}

					// A bus or truck cannot be moved: slide off it sideways (the short way round)
					// and never get carried backwards by it.
					const glm::vec3 out = std::abs(lx) / (other.HalfExtents.x + reach) > std::abs(lz) / (other.HalfExtents.z + reach)
						? tr * (lx >= 0.0f ? 1.0f : -1.0f)
						: SafeNormalize(glm::vec3(d.x, 0.0f, d.z), -heading);
					const float intoIt = -glm::dot(Flat(v), out);

					if (intoIt > 0.0f)
					{
						v += out * intoIt;
					}

					// Eased out over a few steps rather than shoved 4 m/s sideways in one.
					v += out * std::max(0.0f, 4.0f - glm::dot(Flat(v), out)) * 0.35f;
					const float back = glm::dot(Flat(v), heading);

					if (back < 0.0f && car.Throttle > 0.3f)
					{
						v -= heading * back; // No reversing under someone else's power.
					}
				}

				world->SetLinearVelocity(car.Body, v);
				car.Velocity = v;
			}

			if (car.Wrecked)
			{
				continue;
			}

			// Wrecked racers too: launched away, never a wall.
			for (RaceCar& wreck : cars)
			{
				if (&wreck == &car || !wreck.Body || !wreck.Wrecked)
				{
					continue;
				}

				const glm::vec3 d = Flat(wreck.Position - car.Position);
				const float reach = car.Tuning.HalfExtents.z + wreck.Tuning.HalfExtents.z + 0.4f;

				if (glm::dot(d, d) > reach * reach || std::abs(wreck.Position.y - car.Position.y) > 3.0f)
				{
					continue;
				}

				const glm::vec3 away = SafeNormalize(d, heading);
				const float push = std::max(glm::length(Flat(car.PreStepVelocity)), 12.0f);
				world->SetLinearVelocity(wreck.Body, heading * push * 1.15f + away * 9.0f + glm::vec3(0.0f, 5.0f, 0.0f));
				glm::vec3 keep = car.PreStepVelocity;
				keep.y = std::min(car.Velocity.y, 0.5f);

				if (glm::length(Flat(keep)) > glm::length(Flat(car.Velocity)))
				{
					world->SetLinearVelocity(car.Body, keep);
					car.Velocity = keep;
				}
			}
		}
	}

	void RaceDirector::GodMode(Engine::Scene& scene, RaceCar& car, float dt)
	{
		const bool driven = playerAutopilot && !session.Autopilot && phase == RacePhase::Racing;

		if (driven)
		{
			godSpeed = godLinger <= 0.0f && godSpeed <= 0.0f ? std::max(glm::length(Flat(car.PreStepVelocity)), 30.0f) : godSpeed;
			godLinger = 1.0f;
		}
		else
		{
			godLinger = std::max(0.0f, godLinger - dt);

			if (godLinger <= 0.0f)
			{
				godSpeed = 0.0f;
			}
		}

		car.Invulnerable = godLinger > 0.0f;

		if (!car.Invulnerable)
		{
			return;
		}

		car.RespawnShield = std::max(car.RespawnShield, 0.3f);
		auto* world = scene.GetPhysicsWorld();

		if (!driven || !world || !car.Body || car.Wrecked || !car.Location.Valid)
		{
			return;
		}

		// Hold the speed we had when the camera took over, along the road, and keep off the walls.
		const TrackFrame frame = track->Sample(car.Location.Path, car.Location.Along);
		const glm::vec3 forward = SafeNormalize(Flat(frame.Forward), glm::vec3(0, 0, -1));
		const glm::vec3 right = SafeNormalize(Flat(frame.Right), glm::vec3(1, 0, 0));
		glm::vec3 v = car.Velocity;
		const float along = glm::dot(Flat(v), forward);

		if (along < godSpeed * 0.97f)
		{
			v += forward * (godSpeed * 0.97f - along);
		}

		// Pointed down the road: a car spun by the hit (or by traffic during the shot) is turned
		// back while the camera is away, so the cut back never finds it facing a wall or the
		// wrong way. Its sideways and backward speed goes with the spin.
		{
			const glm::vec3 nose = SafeNormalize(Flat(car.Forward()), forward);
			const float angle = std::atan2(glm::dot(glm::cross(nose, forward), glm::vec3(0, 1, 0)), glm::dot(nose, forward));

			if (std::abs(angle) > 0.02f)
			{
				const float step = std::copysign(std::min(std::abs(angle), std::max(3.5f, std::abs(angle) * 4.0f) * dt), angle);
				car.Rotation = glm::normalize(glm::angleAxis(step, glm::vec3(0, 1, 0)) * car.Rotation);
				world->SetBodyPose(car.Body, { car.Position, car.Rotation });
			}

			car.AngularVelocity = glm::vec3(0.0f);
			world->SetAngularVelocity(car.Body, car.AngularVelocity);
			car.LastYawSet = 0.0f;
			car.Drifting = false;
			const float sideways = glm::dot(Flat(v), right);
			v = forward * std::max(glm::dot(Flat(v), forward), godSpeed * 0.97f) + right * sideways * std::exp(-dt * 3.0f) + glm::vec3(0.0f, v.y, 0.0f);
		}

		const float room = frame.HalfWidth - std::abs(car.Location.Lateral) - car.Tuning.HalfExtents.x;

		if (room < 2.5f)
		{
			// Eased toward the middle (a hard shove read as a jump on screen when the camera cut back).
			const float inward = car.Location.Lateral >= 0.0f ? -1.0f : 1.0f;
			const float across = glm::dot(Flat(v), right) * inward;
			const float closeness = std::clamp((2.5f - room) / 2.5f, 0.0f, 1.0f);
			v += right * inward * std::max(0.0f, 4.0f * closeness - across) * (1.0f - std::exp(-dt * 6.0f));
		}

		world->SetLinearVelocity(car.Body, v);
		car.Velocity = v;

		// Nothing stands in the way of the autopilot: traffic ahead (buses too) is thrown clear
		// before the car reaches it, so the camera never cuts back to the car inside a truck.
		auto& list = traffic.Cars();
		const float speed = glm::length(Flat(v));

		for (std::size_t t = 0; t < list.size() && t < unpinCooldown.size(); ++t)
		{
			TrafficCar& other = list[t];

			if (unpinCooldown[t] > time)
			{
				continue;
			}

			const glm::vec3 d = Flat(other.Position - car.Position);
			const float ahead = glm::dot(d, forward);
			const float side = glm::dot(d, right);
			const float length = other.HalfExtents.z + car.Tuning.HalfExtents.z + 1.0f;
			const float width = other.HalfExtents.x + car.Tuning.HalfExtents.x + 1.0f;

			if (ahead > -length && ahead < length + speed * 0.5f && std::abs(side) < width && std::abs(other.Position.y - car.Position.y) < 3.0f)
			{
				unpinCooldown[t] = time + 0.5f;
				const float out = side >= 0.0f ? 1.0f : -1.0f;
				const glm::vec3 launch = forward * std::max(speed, 15.0f) * 1.1f + right * out * 10.0f + glm::vec3(0.0f, 6.0f, 0.0f);
				const glm::vec3 spin = glm::vec3(Random() - 0.5f, Random() - 0.5f, Random() - 0.5f) * 4.0f;
				traffic.Knock(scene, static_cast<int>(t), launch, spin, car.Index, time);
			}
		}
	}

	void RaceDirector::Takedown(Engine::Scene& scene, int attackerIndex, int victimIndex, int kind, const glm::vec3& push)
	{
		RaceCar& attacker = cars[static_cast<std::size_t>(attackerIndex)];
		RaceCar& victim = cars[static_cast<std::size_t>(victimIndex)];

		if (victim.Invulnerable)
		{
			return;
		}

		if (!victim.Wrecked)
		{
			victim.Wreck(scene, WreckCause::Takedown, push, time);
		}
		else
		{
			victim.Cause = WreckCause::Takedown;
		}

		victim.LastHitBy = attackerIndex;
		victim.LastHitTime = time;
		attacker.Takedowns += 1;

		// Earned at the wheel it fills the bar. Out of a wreck it is only a consolation.
		if (kind == 3)
		{
			attacker.Boost = std::min(attacker.Boost + 0.15f, 0.6f);
		}
		else
		{
			attacker.Boost = 1.0f;
		}

		attacker.Tuning.BoostCapacity = std::min(attacker.Tuning.BoostCapacity + 0.1f, 1.6f);
		Emit(RaceEventKind::Takedown, attackerIndex, victimIndex, static_cast<float>(kind), victim.Position);

		if (rivalOf[static_cast<std::size_t>(attackerIndex)] == victimIndex)
		{
			Emit(RaceEventKind::Revenge, attackerIndex, victimIndex, 0.0f, victim.Position);
			rivalOf[static_cast<std::size_t>(attackerIndex)] = -1;
		}

		rivalOf[static_cast<std::size_t>(victimIndex)] = attackerIndex;
	}

	void RaceDirector::OnWrecked(Engine::Scene& scene, int index)
	{
		RaceCar& car = cars[static_cast<std::size_t>(index)];
		Emit(RaceEventKind::Wrecked, index, car.LastHitBy, static_cast<float>(car.WreckRule), car.Position);
		car.WreckRule = 0;

		// Crashing just after a rival's hit counts as their takedown.
		if (car.Cause != WreckCause::Takedown && car.Cause != WreckCause::Eliminated && car.LastHitBy >= 0 && car.LastHitBy != index &&
			time - car.LastHitTime < 2.5f && !cars[static_cast<std::size_t>(car.LastHitBy)].Wrecked)
		{
			Takedown(scene, car.LastHitBy, index, 2, glm::vec3(0.0f));
		}

		if (index == player)
		{
			oncomingTime = 0.0f;
			driftTime = 0.0f;
			breakerImmune = car.LastHitBy >= 0 && car.LastHitBy != index && time - car.LastHitTime < 2.6f ? car.LastHitBy : -1;
			car.Boost = std::min(car.Boost * 0.4f, 0.15f);
			breakerArmed = phase == RacePhase::Racing && car.Cause != WreckCause::Eliminated && !car.Finished;
			breakerFired = false;
			detonateRequested = false;
			respawnRequested = false;

			if (session.Mode == GameMode::RoadRage && session.Totalling && phase == RacePhase::Racing)
			{
				car.Damage = std::min(1.0f, car.Damage + 0.25f);

				if (car.Damage >= 0.999f)
				{
					Emit(RaceEventKind::Totalled, index);
					FinishPlayer("TOTALLED");
				}
			}
		}
	}

	void RaceDirector::Respawns(Engine::Scene& scene)
	{
		for (RaceCar& car : cars)
		{
			if (!car.Body)
			{
				continue;
			}

			if (car.Eliminated)
			{
				// Out of the race: clear the road once the crash has played out.
				if (car.WreckTime > 4.0f)
				{
					carKeys[static_cast<std::size_t>(car.Index)] = 0;
					car.Destroy(scene);
				}

				continue;
			}

			// Game seconds; the player's crash opens in slow motion, so ~2.1 s of game time is ~3 s on screen.
			float wait = car.Index == player ? 2.1f : (session.Mode == GameMode::RoadRage ? 1.4f : 2.4f);
			bool now = false;

			// Crash breaker: the fuse, or a moment after the blast to watch it; Y skips straight on.
			if (car.Index == player && breakerArmed && car.Wrecked)
			{
				wait = breakerFired ? breakerFiredAt + 0.55f : BreakerFuse;
				now = respawnRequested;
			}

			if ((car.Wrecked && (car.WreckTime > wait || now)) || (!car.Wrecked && car.StuckTime > 2.5f) || (!car.Wrecked && car.Location.Valid && car.Location.Height < -5.0f)) // Stuck, or down a hole.
			{
				if (car.Index == player)
				{
					breakerArmed = false;
					respawnRequested = false;
					detonateRequested = false;
				}

				std::vector<glm::vec3> avoid;
				avoid.reserve(traffic.Cars().size());

				for (const TrafficCar& other : traffic.Cars())
				{
					avoid.push_back(other.Position);
				}

				// The player starts again a little before the wreck. The places it costs are those of
				// the rivals who really drove by meanwhile: a good lead stays one.
				const bool setBack = car.Index == player && phase == RacePhase::Racing;
				const float was = car.MainDistance;
				car.Respawn(scene, *track, time, avoid, setBack ? -SetBack : 15.0f, setBack ? -12.0f : 25.0f);

				if (setBack && car.Location.Valid)
				{
					car.MainDistance = car.Location.MainDistance;
					car.Progress += Delta(was, car.MainDistance, length);
					car.ProgressMark = car.Progress;
				}

				lastMain[static_cast<std::size_t>(car.Index)] = car.MainDistance;
				wasWrecked[static_cast<std::size_t>(car.Index)] = false;

				// A rival never pops back up where the player is looking.
				if (car.Index != player && catchUpAt.size() == cars.size())
				{
					for (const RaceCar& other : cars)
					{
						avoid.push_back(other.Position);
					}

					if (HideRespawn(scene, car, avoid) && RaceLogLevel() >= 2)
					{
						std::cout << "[Racing] respawn hidden " << car.Setup.Name << " gap " << (car.Progress - Player().Progress) << std::endl;
					}
				}

				Emit(RaceEventKind::Respawn, car.Index, -1, 0.0f, car.Position);
			}
		}
	}

	void RaceDirector::WreckPlayer(Engine::Scene& scene)
	{
		RaceCar& me = Player();

		if (!me.Wrecked && me.Body)
		{
			me.WreckRule = 9;
			me.Wreck(scene, WreckCause::Wall, me.Right() * 3.0f, time);
		}
	}

	void RaceDirector::CrashBreaker(Engine::Scene& scene)
	{
		RaceCar& me = Player();
		const bool fire = detonateRequested && BreakerReady() && me.WreckTime <= BreakerFuse;
		detonateRequested = false;

		if (!me.Wrecked)
		{
			respawnRequested = false;
		}

		if (!fire || !me.Body)
		{
			return;
		}

		breakerFired = true;
		breakerFiredAt = me.WreckTime;
		const glm::vec3 at = me.Position;
		int racers = 0;
		int civilians = 0;
		// Thrown out from the blast: harder the closer, always up off the road.
		const auto throwFrom = [&](const glm::vec3& position, float speedNear)
		{
			const glm::vec3 away = Flat(position - at);
			const float distance = glm::length(away);
			const float near = 1.0f - std::clamp(distance / BreakerRadius, 0.0f, 1.0f);
			const glm::vec3 out = distance > 0.1f ? away / distance : glm::vec3(0.0f, 0.0f, -1.0f);
			return out * (speedNear * (0.45f + 0.55f * near)) + glm::vec3(0.0f, 2.5f + 3.0f * near, 0.0f);
		};

		for (RaceCar& car : cars)
		{
			if (car.Index == player || !car.Body || car.Wrecked || car.Eliminated || car.Finished || car.Invulnerable)
			{
				continue;
			}

			if (glm::distance(car.Position, at) > BreakerRadius)
			{
				continue;
			}

			// Whoever put us here is out of its reach: a crash is no way to get even.
			if (car.Index == breakerImmune)
			{
				Emit(RaceEventKind::Shielded, player, car.Index, 0.0f, car.Position);
				continue;
			}

			Takedown(scene, player, car.Index, 3, throwFrom(car.Position, 16.0f));
			racers += 1;
		}

		auto& list = traffic.Cars();

		for (std::size_t t = 0; t < list.size(); ++t)
		{
			const TrafficCar& other = list[t];

			if (glm::distance(other.Position, at) > BreakerRadius)
			{
				continue;
			}

			const glm::vec3 spin = glm::vec3(Random() - 0.5f, Random() - 0.5f, Random() - 0.5f) * 6.0f;
			traffic.Knock(scene, static_cast<int>(t), other.Velocity * 0.5f + throwFrom(other.Position, 14.0f), spin, player, time);
			civilians += 1;
		}

		// The wreck itself goes up with it. Everything caught pays out boost for the respawn (each
		// rival more), up to a little over half a bar.
		if (auto* world = scene.GetPhysicsWorld())
		{
			world->AddForce(me.Body, glm::vec3(0.0f, 3.5f, 0.0f), Engine::ForceMode::VelocityChange);
			world->SetAngularVelocity(me.Body, me.AngularVelocity + glm::vec3(Random() - 0.5f, 1.0f, Random() - 0.5f) * 5.0f);
		}

		me.Char(scene);
		me.Boost = std::min(me.Boost + 0.03f * static_cast<float>(civilians), 0.6f);
		Emit(RaceEventKind::CrashBreaker, player, civilians, static_cast<float>(racers), at);

		if (RaceLogLevel() >= 2)
		{
			std::cout << "[Racing] crash breaker at " << breakerFiredAt << " s: " << racers << " racers, " << civilians << " traffic" << std::endl;
		}
	}

	void RaceDirector::JudgeDanger(Engine::Scene& scene, RaceCar& car, float dt)
	{
		(void)scene;
		const bool isPlayer = car.Index == player;

		if (car.Wrecked || car.Eliminated || phase != RacePhase::Racing && !isPlayer)
		{
			return;
		}

		const float before = car.Boost;

		// Drifting.
		if (car.Drifting && car.ForwardSpeed > 18.0f)
		{
			car.AddBoost(0.23f * dt);

			if (isPlayer)
			{
				driftTime += dt;
			}
		}
		else if (isPlayer && driftTime > 0.0f)
		{
			if (driftTime > 1.2f)
			{
				Emit(RaceEventKind::Drift, car.Index, -1, driftTime, car.Position);
			}

			driftTime = 0.0f;
		}

		// Oncoming lanes.
		if (car.Location.Valid && car.Location.Path == 0 && car.Location.Lateral < -1.2f && car.ForwardSpeed > 22.0f && car.Grounded)
		{
			car.AddBoost(0.13f * dt);

			if (isPlayer)
			{
				oncomingTime += dt;

				if (oncomingTime - oncomingReported > 1.5f)
				{
					oncomingReported = oncomingTime;
					Emit(RaceEventKind::Oncoming, car.Index, -1, oncomingTime, car.Position);
				}
			}
		}
		else if (isPlayer)
		{
			oncomingTime = 0.0f;
			oncomingReported = 0.0f;
		}

		// The stunt jumps.
		if (isPlayer && car.Location.Valid && car.Location.Path == 0 && !car.Grounded && stuntFlying < 0 && car.ForwardSpeed > 20.0f)
		{
			const auto& stunts = track->GetStunts();

			for (std::size_t k = 0; k < stunts.size(); ++k)
			{
				const float past = car.Location.Along - stunts[k].Lip;

				if (past > -1.0f && past < stunts[k].Gap * 0.6f)
				{
					stuntFlying = static_cast<int>(k);
					Emit(RaceEventKind::Stunt, car.Index, stuntFlying, car.ForwardSpeed, car.Position);
				}
			}
		}

		const bool stuntLanded = isPlayer && stuntFlying >= 0 && car.JustLanded;

		if (stuntLanded)
		{
			car.AddBoost(0.35f);
			Emit(RaceEventKind::StuntDone, car.Index, stuntFlying, car.LastAirTime, car.Position);
			stuntFlying = -1;
		}

		// Big air.
		if (car.JustLanded && car.LastAirTime > 0.2f)
		{
			car.AddBoost(0.04f + 0.12f * car.LastAirTime);

			if (isPlayer && !stuntLanded)
			{
				Emit(RaceEventKind::Air, car.Index, -1, car.LastAirTime, car.Position);
			}
		}

		// Near misses with traffic.
		if (isPlayer && car.ForwardSpeed > 18.0f)
		{
			const glm::vec3 forward = car.Forward();
			const glm::vec3 right = car.Right();
			auto& list = traffic.Cars();

			for (std::size_t t = 0; t < list.size(); ++t)
			{
				const TrafficCar& other = list[t];

				if (other.Loose || nearMissCooldown[t] > 0)
				{
					continue;
				}

				const glm::vec3 d = other.Position - car.Position;

				if (glm::dot(d, d) > 16.0f * 16.0f || std::abs(d.y) > 3.0f)
				{
					continue;
				}

				const float along = glm::dot(d, forward);
				const float gap = std::abs(glm::dot(d, right)) - car.Tuning.HalfExtents.x - other.HalfExtents.x;
				const float relSpeed = glm::length(Flat(car.Velocity - other.Velocity));

				if (std::abs(along) < car.Tuning.HalfExtents.z + other.HalfExtents.z && gap > 0.05f && gap < 1.6f && relSpeed > 12.0f)
				{
					nearMissCooldown[t] = 90;
					const bool oncoming = glm::dot(other.Forward(), forward) < 0.0f;
					car.AddBoost(oncoming ? 0.15f : 0.1f);
					Emit(RaceEventKind::NearMiss, car.Index, static_cast<int>(t), oncoming ? 1.0f : 0.0f, other.Position);
				}
			}
		}

		// The CPUs fill a little anyway, so they can boost too; the player earns a trickle for
		// simply flooring it, so there is always some boost to play with.
		if (!isPlayer)
		{
			car.AddBoost(0.045f * dt);
		}
		else if (car.ForwardSpeed > car.Tuning.TopSpeed * 0.5f)
		{
			// Driving fast fills the bar by itself while it is not burning, and the lead (with nobody
			// to take down) a little faster: from empty, a bar in a quarter of a minute.
			if (!car.Boosting)
			{
				car.AddBoost((car.Place == 1 ? 0.055f : 0.04f) * dt);
			}

			// Slipstream: tucked in behind anyone, rival or traffic.
			const glm::vec3 forward = car.Forward();

			for (const RoadObstacle& other : obstacles)
			{
				const glm::vec3 d = other.Position - car.Position;
				const float along = glm::dot(d, forward);

				if (other.Car != car.Index && along > 4.0f && along < 26.0f && std::abs(glm::dot(d, car.Right())) < 1.8f && std::abs(d.y) < 3.0f && glm::dot(other.Forward, forward) > 0.7f)
				{
					car.AddBoost(0.1f * dt);
					break;
				}
			}
		}

		if (isPlayer && car.BoostChained)
		{
			car.BoostChained = false;
			Emit(RaceEventKind::BoostChain, car.Index, -1, static_cast<float>(car.BoostChain), car.Position);
		}

		// Grinding a wall.
		if (car.Location.Valid)
		{
			const TrackSample& sample = track->GetPath(car.Location.Path).Samples[static_cast<std::size_t>(car.Location.Index)];
			const bool rightWall = car.Location.Lateral > 0.0f && !(sample.Flags & TrackNoWallRight);
			const bool leftWall = car.Location.Lateral < 0.0f && !(sample.Flags & TrackNoWallLeft);
			const float edge = std::abs(car.Location.Lateral) + car.Tuning.HalfExtents.x;

			if ((rightWall || leftWall) && edge > sample.HalfWidth - 0.2f && car.Speed() > 10.0f && car.Grounded)
			{
				car.Scrape = std::min(1.0f, car.Scrape + dt * 8.0f);

				if (time - car.LastScrapeSpark > (isPlayer ? 0.05f : 0.12f))
				{
					car.LastScrapeSpark = time;
					const TrackFrame frame = track->Sample(car.Location.Path, car.Location.Along);
					Emit(RaceEventKind::Scrape, car.Index, -1, car.Speed(),
						car.Position + frame.Right * (car.Location.Lateral > 0.0f ? car.Tuning.HalfExtents.x : -car.Tuning.HalfExtents.x));
				}
			}
			else
			{
				car.Scrape = std::max(0.0f, car.Scrape - dt * 6.0f);
			}
		}

		if (isPlayer)
		{
			const bool full = car.Boost >= 0.999f;

			if (full && !boostWasFull && before < 0.999f)
			{
				Emit(RaceEventKind::BoostFull, car.Index);
			}

			boostWasFull = full;
		}
	}

	void RaceDirector::CheckModeRules(Engine::Scene& scene)
	{
		if (session.Mode == GameMode::Race && phase == RacePhase::Finished && !resultsSettled)
		{
			// The rest come home behind the results.
			if (raceTime - playerFinish > LiveFinish)
			{
				SettleResults();
			}
			else
			{
				WriteStandings();
			}

			return;
		}

		if (session.Mode == GameMode::RoadRage)
		{
			if (phase == RacePhase::Racing && Player().Takedowns >= session.TakedownTarget)
			{
				Emit(RaceEventKind::TargetReached, player);
				FinishPlayer("TARGET REACHED");
			}

			return;
		}

		if (session.Mode != GameMode::Eliminator)
		{
			return;
		}

		// The leader completing a lap knocks out whoever is last.
		int completed = 0;
		int alive = 0;

		for (const RaceCar& car : cars)
		{
			if (!car.Eliminated)
			{
				completed = std::max(completed, static_cast<int>(std::floor(car.Progress / length)));
				++alive;
			}
		}

		if (completed > leaderLap && alive > 1)
		{
			leaderLap = completed;
			int last = -1;

			for (int i = static_cast<int>(order.size()) - 1; i >= 0; --i)
			{
				const int candidate = order[static_cast<std::size_t>(i)];

				if (!cars[static_cast<std::size_t>(candidate)].Eliminated)
				{
					last = candidate;
					break;
				}
			}

			if (last >= 0)
			{
				RaceCar& out = cars[static_cast<std::size_t>(last)];
				out.Eliminated = true;
				eliminatedOrder.push_back(last);
				out.Wreck(scene, WreckCause::Eliminated, glm::vec3(0.0f, 6.0f, 0.0f), time);
				wasWrecked[static_cast<std::size_t>(last)] = true;
				Emit(RaceEventKind::Eliminated, last, -1, static_cast<float>(alive), out.Position);
				--alive;
				UpdatePlaces();

				if (last == player && phase == RacePhase::Racing)
				{
					FinishPlayer("ELIMINATED");
				}
			}

			if (alive == 1 && phase == RacePhase::Racing)
			{
				for (RaceCar& car : cars)
				{
					if (!car.Eliminated)
					{
						car.Finished = true;
						car.FinishTime = raceTime;
						Emit(RaceEventKind::Finished, car.Index, -1, 1.0f);
					}
				}

				UpdatePlaces();
				FinishPlayer(Player().Eliminated ? "ELIMINATED" : "LAST ONE STANDING");
			}
		}
	}

	void RaceDirector::WriteStandings()
	{
		UpdatePlaces();
		std::vector<PodiumEntry>& standings = CurrentSession().Standings;
		standings.clear();
		float before = 0.0f; // The car ahead's time.

		for (const int index : order)
		{
			const RaceCar& car = cars[static_cast<std::size_t>(index)];
			PodiumEntry entry;
			entry.Car = index;
			entry.Name = car.Setup.Name;
			entry.Style = car.Setup.Style;
			entry.Look = car.Setup.Look;
			entry.Takedowns = car.Takedowns;
			entry.Time = car.Finished ? car.FinishTime : -1.0f;
			entry.Player = car.Setup.Player;

			if (!car.Finished && session.Mode == GameMode::Race)
			{
				// At the pace it kept up so far, and never ahead of the clock or of the car in front.
				const float left = std::max(static_cast<float>(laps) * length - car.Progress, 0.0f);
				const float pace = std::max((car.Progress + 30.0f) / std::max(raceTime, 1.0f), 22.0f);
				entry.Time = std::max(raceTime + left / pace, before + 0.08f + 0.03f * static_cast<float>(index));
				entry.Estimated = true;
			}

			before = std::max(before, entry.Time);
			standings.push_back(entry);
		}
	}

	void RaceDirector::SettleResults()
	{
		if (resultsSettled || phase != RacePhase::Finished)
		{
			return;
		}

		if (session.Mode == GameMode::Race)
		{
			WriteStandings();

			for (PodiumEntry& entry : CurrentSession().Standings)
			{
				entry.Estimated = false;
			}
		}

		resultsSettled = true;
	}

	void RaceDirector::FinishPlayer(const std::string& line)
	{
		if (phase == RacePhase::Finished)
		{
			return;
		}

		phase = RacePhase::Finished;
		headline = line;
		UpdatePlaces();
		Session& out = CurrentSession();
		out.HasResult = true;
		out.ResultPlace = Player().Place;
		out.ResultTakedowns = Player().Takedowns;
		out.ResultTime = raceTime;
		out.ResultHeadline = line;
		out.Mode = session.Mode;
		out.Track = session.Track;
		playerFinish = raceTime;
		WriteStandings();

		// Road Rage ranks by takedowns.
		if (session.Mode == GameMode::RoadRage)
		{
			std::stable_sort(out.Standings.begin(), out.Standings.end(),
				[](const PodiumEntry& a, const PodiumEntry& b)
				{
					return a.Takedowns > b.Takedowns;
				});

			for (std::size_t i = 0; i < out.Standings.size(); ++i)
			{
				if (out.Standings[i].Player)
				{
					out.ResultPlace = static_cast<int>(i) + 1;
				}
			}
		}
	}

	void RaceDirector::Present(Engine::Scene& scene, float alpha, float dt)
	{
		for (RaceCar& car : cars)
		{
			const TrackTheme& theme = track->GetTheme();
			const bool roofed = car.Location.Valid &&
				(track->GetPath(car.Location.Path).Samples[static_cast<std::size_t>(car.Location.Index)].Flags & TrackTunnel) != 0;
			car.Beam = 1.0f + 1.6f * std::clamp(theme.Rain, 0.0f, 1.0f); // A wet road gives little back.
			car.Dark = theme.Night || theme.Rain > 0.3f || roofed;
			car.Present(scene, alpha, dt);
		}

		traffic.Present(scene, alpha);
	}

} // namespace Game::Racing

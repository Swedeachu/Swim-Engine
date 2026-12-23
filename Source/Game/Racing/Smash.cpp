#include "Game/Racing/Smash.h"

#include "Engine/Components/MeshRenderer.h"
#include "Engine/Components/Transform.h"
#include "Engine/Systems/Scene/Scene.h"
#include "Game/Racing/RaceDirector.h"
#include "Game/Racing/TrackScenery.h"

#include <algorithm>
#include <array>
#include <cmath>

namespace Game::Racing
{

	bool Touches(const LooseThing& thing, const glm::vec3& position, const glm::quat& turn, const glm::vec3& half)
	{
		const glm::vec3 to = thing.At + glm::vec3(0.0f, thing.Tall * 0.5f, 0.0f) - position;

		if (std::abs(to.y) > thing.Tall * 0.5f + half.y || glm::dot(to, to) > 100.0f)
		{
			return false;
		}

		// Two boxes on the flat: apart along an axis of either, or touching.
		const glm::vec3 r = turn * glm::vec3(1, 0, 0);
		const glm::vec3 f = turn * glm::vec3(0, 0, 1);
		const glm::vec2 flat(to.x, to.z);
		const auto unit = [](const glm::vec2& v) { return v / std::max(glm::length(v), 1e-4f); };
		const std::array<glm::vec2, 2> car{ unit({ r.x, r.z }), unit({ f.x, f.z }) };
		const std::array<glm::vec2, 2> box{ glm::vec2(std::cos(thing.Yaw), -std::sin(thing.Yaw)), glm::vec2(std::sin(thing.Yaw), std::cos(thing.Yaw)) };

		for (const glm::vec2& axis : { car[0], car[1], box[0], box[1] })
		{
			const float reach = std::abs(glm::dot(axis, car[0])) * half.x + std::abs(glm::dot(axis, car[1])) * half.z + std::abs(glm::dot(axis, box[0])) * thing.Half.x +
				std::abs(glm::dot(axis, box[1])) * thing.Half.y;

			if (std::abs(glm::dot(axis, flat)) > reach)
			{
				return false;
			}
		}

		return true;
	}

	float Smash::Random()
	{
		seed ^= seed << 13;
		seed ^= seed >> 17;
		seed ^= seed << 5;
		return static_cast<float>(seed & 0xffffffu) / 16777216.0f;
	}

	void Smash::Start(Engine::Scene& scene, TrackScenery& scenery)
	{
		Stop(scene);
		brokenFor.assign(scenery.Extras().Things.size(), -1.0f);

		if (brokenFor.empty() || !scenery.PieceMesh(0))
		{
			return;
		}

		pieces.resize(MostPieces);

		for (Piece& piece : pieces)
		{
			piece.Entity = scene.CreateEntity("Smashed bit");
			scene.AddComponent<Engine::Transform>(piece.Entity, Engine::Transform(glm::vec3(0.0f, -500.0f, 0.0f), glm::vec3(1.0f)));
			Engine::MeshRenderer renderer;
			renderer.Parts = { { scenery.PieceMesh(0), scenery.PropMaterial() } };
			renderer.Flags = Swim::Render::RenderObjectFlags::None;
			scene.AddComponent<Engine::MeshRenderer>(piece.Entity, std::move(renderer));
		}
	}

	void Smash::Stop(Engine::Scene& scene)
	{
		for (const Piece& piece : pieces)
		{
			if (scene.GetRegistry().valid(piece.Entity))
			{
				scene.DestroyEntity(piece.Entity);
			}
		}

		pieces.clear();
		brokenFor.clear();
		next = 0;
	}

	void Smash::Throw(Engine::Scene& scene, const TrackScenery& scenery, const SmashHit& hit, float yaw)
	{
		if (pieces.empty())
		{
			return;
		}

		const LooseThing& thing = scenery.Extras().Things[static_cast<std::size_t>(hit.Thing)];
		const glm::quat stood = glm::angleAxis(yaw, glm::vec3(0, 1, 0));
		const float speed = glm::length(hit.Velocity);

		for (const int kind : PiecesOf(hit.Kind))
		{
			Piece& piece = pieces[next];
			next = (next + 1) % pieces.size();
			piece.Age = 0.0f;
			piece.Floor = thing.At.y + 0.08f;
			piece.Position = thing.At + stood * glm::vec3((Random() * 2.0f - 1.0f) * thing.Half.x, 0.3f + Random() * thing.Tall * 0.8f, (Random() * 2.0f - 1.0f) * thing.Half.y);
			// Ahead of the car, over it and to the sides of it, never slower than it can be seen.
			const glm::vec3 out((Random() * 2.0f - 1.0f), 0.0f, (Random() * 2.0f - 1.0f));
			piece.Velocity = hit.Velocity * (0.55f + 0.6f * Random()) + out * (2.0f + 0.09f * speed) + glm::vec3(0.0f, 3.0f + Random() * (3.0f + 0.08f * speed), 0.0f);
			piece.Spin = glm::vec3(Random() * 2.0f - 1.0f, Random() * 2.0f - 1.0f, Random() * 2.0f - 1.0f) * (5.0f + 0.14f * speed);
			piece.Turn = stood;
			scene.GetRegistry().patch<Engine::MeshRenderer>(piece.Entity, [&](Engine::MeshRenderer& renderer)
				{
					renderer.Parts = { { scenery.PieceMesh(kind), scenery.PropMaterial() } };
					renderer.Flags = Swim::Render::RenderObjectFlags::Visible | Swim::Render::RenderObjectFlags::CastShadows;
				});
		}
	}

	std::vector<SmashHit> Smash::Update(Engine::Scene& scene, TrackScenery& scenery, const RaceDirector& race, float dt)
	{
		std::vector<SmashHit> hits;
		const auto& things = scenery.Extras().Things;

		if (things.size() != brokenFor.size())
		{
			return hits;
		}

		const RaceCar& me = race.Player();

		for (std::size_t i = 0; i < things.size(); ++i)
		{
			const LooseThing& thing = things[i];

			if (brokenFor[i] >= 0.0f)
			{
				brokenFor[i] += dt;

				if (brokenFor[i] > 10.0f && glm::distance(me.Position, thing.At) > 230.0f)
				{
					brokenFor[i] = -1.0f;
					scenery.SetBroken(scene, static_cast<int>(i), false);
				}

				continue;
			}

			for (const RaceCar& car : race.Cars())
			{
				// A billboard is left to the player.
				if (car.Eliminated || (thing.Kind == LooseKind::Board && car.Index != me.Index) || !Touches(thing, car.Position, car.Rotation, car.Tuning.HalfExtents))
				{
					continue;
				}

				brokenFor[i] = 0.0f;
				scenery.SetBroken(scene, static_cast<int>(i), true);
				hits.push_back({ static_cast<int>(i), car.Index, thing.Kind, thing.Board, thing.At + glm::vec3(0.0f, thing.Tall * 0.5f, 0.0f), car.Velocity });

				if (glm::distance(car.Position, me.Position) < 160.0f)
				{
					Throw(scene, scenery, hits.back(), thing.Yaw);
				}

				break;
			}
		}

		for (Piece& piece : pieces)
		{
			constexpr float Life = 4.5f;

			if (piece.Age > Life)
			{
				continue;
			}

			piece.Age += dt;

			if (piece.Age > Life)
			{
				scene.GetRegistry().patch<Engine::MeshRenderer>(piece.Entity, [](Engine::MeshRenderer& renderer) { renderer.Flags = Swim::Render::RenderObjectFlags::None; });
				continue;
			}

			piece.Velocity.y -= 14.0f * dt;
			piece.Position += piece.Velocity * dt;

			if (piece.Position.y < piece.Floor)
			{
				piece.Position.y = piece.Floor;
				piece.Velocity.y = std::abs(piece.Velocity.y) > 1.2f ? std::abs(piece.Velocity.y) * 0.38f : 0.0f;
				const float grip = std::exp(-dt * 3.2f) * (piece.Velocity.y > 0.0f ? 0.8f : 1.0f);
				piece.Velocity.x *= grip;
				piece.Velocity.z *= grip;
				piece.Spin *= piece.Velocity.y > 0.0f ? 0.7f : std::exp(-dt * 7.0f);
			}

			if (const float turn = glm::length(piece.Spin); turn > 0.05f)
			{
				piece.Turn = glm::normalize(glm::angleAxis(turn * dt, piece.Spin / turn) * piece.Turn);
			}

			auto& transform = scene.GetRegistry().get<Engine::Transform>(piece.Entity);
			transform.SetPosition(piece.Position);
			transform.SetRotation(piece.Turn);
			// Gone quietly at the end.
			transform.SetScale(glm::vec3(std::clamp((Life - piece.Age) * 2.0f, 0.02f, 1.0f)));
		}

		return hits;
	}

} // namespace Game::Racing

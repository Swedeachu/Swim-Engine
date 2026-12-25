#include "Art/Crowd.h"

#include "Engine/Components/MeshRenderer.h"
#include "Engine/Components/Transform.h"
#include "Art/StadiumShape.h"
#include "Engine/Systems/Scene/Scene.h"
#include "Engine/Systems/SceneFile/SceneContent.h"

#include <glm/gtc/constants.hpp>
#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <cmath>

namespace SuperStrikers::Grounds
{

	namespace
	{

		constexpr float Pi = glm::pi<float>();

	} // namespace

	std::string FanMeshName(int cast, int half, FanPose pose, int detail) { return "Fans " + std::to_string(cast) + "." + std::to_string(half) + "." + std::to_string(static_cast<int>(pose)) + "." + std::to_string(detail); }

	void Crowd::Arrange(const std::vector<FanRow>& rows, std::uint32_t seed)
	{
		groups.clear();
		spawned = 0;
		random = seed | 1u;
		float places = 0.0f;

		for (const FanRow& row : rows)
		{
			places += glm::length(row.To - row.From) / FanLot * 2.0f * row.Fill;
		}

		// A big ground does not fill up: thinned evenly.
		const float keep = std::min(1.0f, static_cast<float>(MostFans / 4) / std::max(places, 1.0f));
		int number = 0;

		for (const FanRow& row : rows)
		{
			const float length = glm::length(row.To - row.From);
			const int lots = std::max(static_cast<int>(std::floor(length / FanLot + 0.12f)), length > 2.4f ? 1 : 0);

			for (int k = 0; k < lots; ++k)
			{
				for (int half = 0; half < 2; ++half)
				{
					++number;

					if (Hash(number, 1, seed) > row.Fill * keep)
					{
						continue;
					}

					Group g;
					g.At = glm::mix(row.From, row.To, (static_cast<float>(k) + 0.5f) / static_cast<float>(lots));
					g.Yaw = std::atan2(row.Facing.x, row.Facing.y);
					g.Cast = static_cast<std::uint8_t>(std::min(static_cast<int>(Hash(number, 2, seed) * FanCasts), FanCasts - 1));
					g.Half = static_cast<std::uint8_t>(half);
					// Home to the left, away to the right, mixed in the middle.
					const float lean = g.At.x / 14.0f + (Hash(number, 3, seed) - 0.5f) * 1.1f;
					g.Side = static_cast<std::uint8_t>(row.Side >= 0 ? row.Side : lean > 0.0f ? 1 : 0);
					g.Detail = 0;
					g.Phase = Hash(number, 4, seed);
					g.Keen = Hash(number, 5, seed);
					g.Until = 3.0f * Hash(number, 6, seed);
					g.Along = std::atan2(g.At.x, -g.At.z) / Pi;
					groups.push_back(g);
				}
			}
		}
	}

	bool Crowd::Spawn(Engine::Scene& scene, const Engine::ModelKit* kit, const std::array<std::uint32_t, 2>& looks, int most)
	{
		materials = looks;

		if (meshes.empty())
		{
			meshes.resize(static_cast<std::size_t>(FanCasts * 2 * FanDetails));

			for (int i = 0; i < static_cast<int>(meshes.size()); ++i)
			{
				for (int p = 0; p < static_cast<int>(FanPose::Count); ++p)
				{
					const Engine::ModelPiece* piece = kit ? kit->Find(FanMeshName(i / (2 * FanDetails), (i / FanDetails) % 2, static_cast<FanPose>(p), i % FanDetails)) : nullptr;
					meshes[static_cast<std::size_t>(i)][static_cast<std::size_t>(p)] = piece ? piece->Parts.front().Mesh : Engine::MeshLibrary::MeshHandle{};
				}
			}
		}

		using Flags = Swim::Render::RenderObjectFlags;

		for (int k = 0; k < most && spawned < groups.size(); ++k, ++spawned)
		{
			Group& g = groups[spawned];
			g.Entity = scene.CreateEntity("Fans");
			scene.AddComponent<Engine::Transform>(g.Entity, Engine::Transform(g.At, glm::vec3(1.0f), glm::angleAxis(g.Yaw, glm::vec3(0, 1, 0))));
			g.Shown = g.Phase < 0.5f ? static_cast<std::uint8_t>(FanPose::Idle) : static_cast<std::uint8_t>(FanPose::Shifted);
			Engine::MeshRenderer renderer;
			renderer.Parts.push_back({ meshes[static_cast<std::size_t>((g.Cast * 2 + g.Half) * FanDetails + g.Detail)][g.Shown], materials[g.Side] });
			// No shadows: thousands of moving people would be drawn again into every shadow map, for
			// darkness between them that the ambient occlusion gives already. Every other group stays
			// out of the pictures on the screens (ViewGroup3).
			renderer.Flags = g.Half ? Flags::Visible | Flags::ViewGroup3 : Flags::Visible;
			scene.AddComponent<Engine::MeshRenderer>(g.Entity, std::move(renderer));
		}

		return spawned == groups.size();
	}

	void Crowd::Choose(Group& g, float excitement, int cheering)
	{
		random = random * 1664525u + 1013904223u;
		const float roll = static_cast<float>((random >> 8u) & 0xffffu) / 65535.0f;
		const float hot = excitement + 0.35f * (g.Keen - 0.5f);

		if (cheering >= 0)
		{
			g.Now = cheering == g.Side ? (roll < 0.72f ? Mood::Cheer : roll < 0.88f ? Mood::Bounce : Mood::Scarves) : (roll < 0.7f ? Mood::Gloom : Mood::Calm);
			g.Until = time + 0.8f + 1.8f * g.Phase;
			return;
		}

		if (roll < hot * 0.5f)
		{
			g.Now = roll < hot * 0.22f ? Mood::Bounce : roll < hot * 0.32f ? Mood::Cheer : Mood::Clap;
		}
		else if (roll < 0.1f + 0.55f * hot)
		{
			g.Now = g.Keen > 0.72f ? Mood::Scarves : Mood::Clap;
		}
		else
		{
			g.Now = Mood::Calm;
		}

		g.Until = time + (g.Now == Mood::Calm ? 2.0f : 2.6f) + 4.0f * roll;
	}

	void Crowd::Look(const glm::vec3& from, float fovDegrees)
	{
		eye = from;
		zoom = std::tan(glm::radians(fovDegrees) * 0.5f) / std::tan(glm::radians(21.0f));
	}

	void Crowd::Update(Engine::Scene& scene, float dt, float excitement, int cheering)
	{
		if (groups.empty() || dt <= 0.0f)
		{
			return;
		}

		time += dt;
		wave += dt;
		++frame;
		auto& registry = scene.GetRegistry();
		const bool scored = cheering != cheeringBefore;
		cheeringBefore = cheering;

		// When it is dull somebody starts a wave.
		if (time > nextWave && cheering < 0 && excitement < 0.45f)
		{
			wave = 0.0f;
			nextWave = time + 55.0f;
		}

		for (std::size_t i = 0; i < spawned; ++i)
		{
			Group& g = groups[i];

			if (scored)
			{
				// It takes a moment to go through the stand.
				g.Until = std::min(g.Until, time + 0.5f * g.Phase);
			}

			if (time >= g.Until)
			{
				Choose(g, excitement, cheering);
			}

			const float swell = 1.0f - std::min(std::abs(wave * 0.22f - 1.0f - g.Along) * 11.0f, 1.0f);
			const bool active = swell > 0.0f || (g.Now != Mood::Calm && g.Now != Mood::Gloom);

			// The quiet ones shift about slowly: a third of them a frame is plenty.
			if (!active && !scored && (i + frame) % 3 != 0)
			{
				continue;
			}

			const float t = time + g.Phase * 7.0f;
			FanPose pose = FanPose::Idle;
			float hop = 0.0f;
			float sway = 0.012f * std::sin(t * 0.9f);

			switch (g.Now)
			{
			case Mood::Calm: pose = std::sin(t * 0.37f + g.Keen * 6.0f) > 0.0f ? FanPose::Idle : FanPose::Shifted; break;
			case Mood::Clap: pose = glm::fract(t * (1.9f + 0.4f * g.Keen)) < 0.45f ? FanPose::ClapShut : FanPose::ClapOpen; break;
			case Mood::Bounce:
				// In time with one another.
				hop = 0.17f * std::abs(std::sin((time * 1.05f + 0.06f * g.Phase) * Pi * 1.9f));
				pose = g.Keen > 0.5f ? FanPose::Fist : FanPose::ArmsUp;
				break;
			case Mood::Scarves:
				pose = FanPose::Scarf;
				sway = 0.075f * std::sin(time * 1.9f);
				break;
			case Mood::Cheer:
				hop = 0.27f * std::pow(std::abs(std::sin(t * (4.1f + 1.2f * g.Keen))), 1.3f);
				pose = std::sin(t * 1.7f) > -0.35f ? FanPose::ArmsUp : FanPose::Fist;
				sway = 0.05f * std::sin(t * 3.1f);
				break;
			case Mood::Gloom: pose = g.Keen > 0.35f ? FanPose::Despair : FanPose::Shifted; break;
			}

			if (swell > 0.0f && g.Now != Mood::Cheer)
			{
				pose = swell > 0.25f ? FanPose::ArmsUp : FanPose::ClapOpen;
				hop = 0.2f * swell;
			}

			auto* transform = registry.valid(g.Entity) ? registry.try_get<Engine::Transform>(g.Entity) : nullptr;

			if (!transform)
			{
				continue;
			}

			transform->SetPosition(g.At + glm::vec3(0, hop, 0));
			transform->SetRotation(glm::angleAxis(g.Yaw, glm::vec3(0, 1, 0)) * glm::angleAxis(sway, glm::vec3(0, 0, 1)));

			// A little further out than in, so that nobody flickers between two.
			const glm::vec3 to = g.At - eye;
			const float away = std::sqrt(glm::dot(to, to)) * zoom;
			const std::uint8_t detail = away < FanNear * (g.Detail == 2 ? 1.15f : 1.0f) ? 2 : away < FanMiddle * (g.Detail >= 1 ? 1.15f : 1.0f) ? 1 : 0;

			if (const auto shown = static_cast<std::uint8_t>(pose); shown != g.Shown || detail != g.Detail)
			{
				g.Shown = shown;
				g.Detail = detail;
				registry.patch<Engine::MeshRenderer>(g.Entity, [&](Engine::MeshRenderer& renderer) { renderer.Parts.front().Mesh = meshes[static_cast<std::size_t>((g.Cast * 2 + g.Half) * FanDetails + g.Detail)][shown]; });
			}
		}
	}

	void Crowd::Destroy(Engine::Scene& scene)
	{
		for (Group& g : groups)
		{
			if (scene.GetRegistry().valid(g.Entity))
			{
				scene.DestroyEntity(g.Entity);
			}

			g.Entity = entt::null;
		}

		groups.clear();
		meshes.clear();
		spawned = 0;
	}

} // namespace SuperStrikers::Grounds

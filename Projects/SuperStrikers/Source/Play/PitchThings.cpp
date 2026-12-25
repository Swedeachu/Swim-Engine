#include "Play/PitchThings.h"

#include "Engine/Components/Light.h"
#include "Engine/Components/MeshRenderer.h"
#include "Engine/Components/Transform.h"
#include "Engine/Systems/Renderer/Runtime/MaterialLibrary.h"
#include "Engine/Systems/Renderer/Runtime/MeshLibrary.h"
#include "Engine/Systems/Renderer/Runtime/RenderServices.h"
#include "Engine/Systems/Scene/Scene.h"
#include "Engine/Systems/SceneFile/SceneContent.h"
#include "Art/GroundParts.h"

#include <glm/gtc/quaternion.hpp>

#include <functional>
#include <string>
#include <vector>

namespace SuperStrikers
{

	namespace
	{

		glm::vec3 Linear(const glm::vec3& c) { return glm::pow(glm::max(c, glm::vec3(0.0f)), glm::vec3(2.2f)); }

		using Look = Engine::MaterialDesc;

		// A material of the project as it is, or changed for this match.
		std::uint32_t Take(Engine::Scene& scene, const std::string& name, const std::string& as = "", const std::function<void(Look&)>& change = {})
		{
			if (as.empty())
			{
				return scene.GetContent()->GetMaterial(PitchThings::MaterialOf(name));
			}

			Look look;
			scene.GetContent()->GetMaterialDesc(PitchThings::MaterialOf(name), look);
			look.Name = "Strikers/" + as;
			change(look);
			auto& materials = *scene.GetRenderServices()->Materials;
			const std::uint32_t set = materials.GetOrCreate(look);

			if (set != materials.GetDefault())
			{
				materials.Update(set, look); // From the last match it may have other clubs' colours.
			}

			return set;
		}

		// Columns: where x, y and z go.
		glm::mat3 Facing(float heading)
		{
			const glm::vec2 way = HeadingVector(heading);
			return { glm::vec3(way.x, 0.0f, way.y), glm::vec3(0, 1, 0), glm::vec3(-way.y, 0.0f, way.x) };
		}

	} // namespace

	std::string PitchThings::MaterialOf(const std::string& name) { return "Materials/" + std::string(Folder) + name + ".swimmat"; }

	std::string PitchThings::CanPicture(int team) { return "Textures/" + std::string(Folder) + "Can " + std::to_string(ClubOf(team)) + (IsEvil(team) ? " Evil" : "") + ".jpg"; }

	bool PitchThings::Prepare(Engine::Scene& scene, int home, int away)
	{
		auto* content = scene.GetContent();
		const auto* render = scene.GetRenderServices();

		if (!content || !render || !render->HasRenderer())
		{
			return true;
		}

		bool there = content->GetKit(KitFolder) != nullptr;

		for (const char* name : { "Keg", "Can", "Grease", "Mud", "Ice", "Wrecking Ball", "Wave", "Mark", "Receiver", "Landing", "Bolt" })
		{
			Look look;
			there = content->GetMaterialDesc(MaterialOf(name), look) && there;
		}

		for (const int team : { home, away })
		{
			there = content->GetTexture(CanPicture(team), Engine::CookUse::Color).IsValid() && there;
		}

		return there;
	}

	void PitchThings::Spawn(Engine::Scene& scene, int home, int away)
	{
		Destroy(scene);
		spawned = true;
		accents = { Linear(GetTeam(home).Accent), Linear(GetTeam(away).Accent) };
		auto* render = scene.GetRenderServices();

		if (!render || !render->HasRenderer())
		{
			spawned = false;
			return;
		}

		const Engine::ModelKit* kit = scene.GetContent()->GetKit(KitFolder);

		if (!kit)
		{
			spawned = false;
			return;
		}

		std::array<std::uint32_t, 2> cans{};
		std::array<std::uint32_t, 2> waves{};
		std::array<std::uint32_t, 2> marks{};

		for (const std::size_t side : { std::size_t(0), std::size_t(1) })
		{
			const std::string who = side == 0 ? "Home" : "Away";
			const auto shine = [](const glm::vec3& color) { return [color](Look& look) { look.Emissive = { look.Emissive[0] * color.r, look.Emissive[1] * color.g, look.Emissive[2] * color.b }; }; };
			cans[side] = Take(scene, "Can", "Can" + who, [&](Look& look) { look.BaseColorTexture = scene.GetContent()->GetTexture(CanPicture(side == 0 ? home : away), Engine::CookUse::Color); });
			waves[side] = Take(scene, "Wave", "Wave" + who, shine(accents[side]));
			marks[side] = Take(scene, "Mark", "Mark" + who, shine(glm::mix(accents[side], glm::vec3(1.0f), 0.25f)));
		}

		const std::uint32_t bolt = Take(scene, "Bolt");

		struct Plan
		{
			Model What;
			int Count;
			const char* Shape;
			std::uint32_t Material;
			bool Shadow;
		};

		const std::vector<Plan> plans = {
			{ Keg, 4, "Keg", Take(scene, "Keg"), true },
			{ CanHome, 6, "Can", cans[0], true },
			{ CanAway, 6, "Can", cans[1], true },
			{ Grease, 8, "Grease", Take(scene, "Grease"), false },
			{ Mud, 2, "Mud", Take(scene, "Mud"), false },
			{ Ice, 2, "Ice", Take(scene, "Ice"), true },
			{ WreckingBall, 2, "Wrecking Ball", Take(scene, "Wrecking Ball"), true },
			{ WaveHome, 3, "Wave", waves[0], false },
			{ WaveAway, 3, "Wave", waves[1], false },
			{ BoltA, 6, "Bolt 1", bolt, false },
			{ BoltB, 6, "Bolt 2", bolt, false },
			{ BoltC, 6, "Bolt 3", bolt, false },
			{ MarkHome, 1, "Mark", marks[0], false },
			{ MarkAway, 1, "Mark", marks[1], false },
			{ ReceiverMark, 1, "Mark", Take(scene, "Receiver"), false },
			{ LandingMark, 1, "Wave", Take(scene, "Landing"), false },
		};

		for (const Plan& plan : plans)
		{
			const Engine::ModelPiece* piece = kit->Find(plan.Shape);

			if (!piece || piece->Parts.empty())
			{
				continue;
			}

			for (int i = 0; i < plan.Count; ++i)
			{
				Thing thing;
				thing.Entity = scene.CreateEntity("Strikers thing");
				scene.AddComponent<Engine::Transform>(thing.Entity, Engine::Transform(glm::vec3(0.0f, -60.0f, 0.0f), glm::vec3(1.0f)));
				Engine::MeshRenderer renderer;
				renderer.Parts = { { piece->Parts.front().Mesh, plan.Material } };
				renderer.Flags = Swim::Render::RenderObjectFlags::None;
				renderer.LodBias = WholeShadow;
				scene.AddComponent<Engine::MeshRenderer>(thing.Entity, std::move(renderer));
				things[static_cast<std::size_t>(plan.What)].push_back(thing);
			}
		}

		for (Thing& lamp : lamps)
		{
			lamp = {};
			lamp.Entity = scene.CreateEntity("Strikers lamp");
			scene.AddComponent<Engine::Transform>(lamp.Entity, Engine::Transform());
			Engine::Light light;
			light.Enabled = false;
			light.Range = 9.0f;
			scene.AddComponent<Engine::Light>(lamp.Entity, light);
		}
	}

	entt::entity PitchThings::Put(Engine::Scene& scene, Model model, const glm::vec3& at, const glm::mat3& turn, const glm::vec3& scale)
	{
		for (Thing& thing : things[static_cast<std::size_t>(model)])
		{
			if (thing.Used)
			{
				continue;
			}

			thing.Used = true;
			auto& registry = scene.GetRegistry();
			registry.patch<Engine::Transform>(thing.Entity,
				[&](Engine::Transform& transform)
				{
					transform.SetPosition(at);
					transform.SetRotation(glm::quat_cast(turn));
					transform.SetScale(scale);
				});

			if (!thing.Shown)
			{
				thing.Shown = true;
				const bool shadow = model == Keg || model == CanHome || model == CanAway || model == Ice || model == WreckingBall;
				registry.patch<Engine::MeshRenderer>(thing.Entity,
					[&](Engine::MeshRenderer& renderer)
					{
						using Flags = Swim::Render::RenderObjectFlags;
						renderer.Flags = shadow ? static_cast<Flags>(static_cast<std::uint32_t>(Flags::Visible) | static_cast<std::uint32_t>(Flags::CastShadows)) : Flags::Visible;
					});
			}

			return thing.Entity;
		}

		return entt::null;
	}

	void PitchThings::Lamp(Engine::Scene& scene, const glm::vec3& at, const glm::vec3& color, float strength)
	{
		if (lampsUsed >= lamps.size() || strength <= 0.01f)
		{
			return;
		}

		Thing& lamp = lamps[lampsUsed++];
		lamp.Shown = true;
		auto& registry = scene.GetRegistry();
		registry.patch<Engine::Transform>(lamp.Entity, [&](Engine::Transform& transform) { transform.SetPosition(at); });
		registry.patch<Engine::Light>(lamp.Entity,
			[&](Engine::Light& light)
			{
				light.Enabled = true;
				light.Color = color;
				light.Intensity = strength;
			});
	}

	void PitchThings::Update(Engine::Scene& scene, const MatchSnapshot& view, const Tuning& tuning, float dt, bool marks)
	{
		if (!spawned)
		{
			return;
		}

		clock += dt;
		lampsUsed = 0;

		for (auto& kind : things)
		{
			for (Thing& thing : kind)
			{
				thing.Used = false;
			}
		}

		const glm::mat3 still(1.0f);

		for (std::size_t i = 0; i < view.HazardCount; ++i)
		{
			const HazardView& h = view.Hazards[i];
			const std::size_t team = h.Team & 1u;
			const float in = Saturate(h.Age / 0.22f);
			const float out = Saturate((h.Life - h.Age) / 0.5f);
			// Up past its size and back: it lands with a splat.
			const float grown = in * (1.0f + 0.25f * std::sin(in * Pi)) * SmoothStep(0.0f, 1.0f, out);

			switch (h.Kind)
			{
			case HazardKind::Grease:
				Put(scene, Grease, { h.Position.x, 0.0f, h.Position.z }, Facing(h.Position.x * 3.1f + h.Position.z), { h.Radius * grown, grown, h.Radius * grown });
				break;
			case HazardKind::Mud:
				Put(scene, Mud, { h.Position.x, 0.0f, h.Position.z }, Facing(h.Position.x), { h.Radius * 1.08f * grown, 2.2f * grown, h.Radius * 1.08f * grown });
				break;
			case HazardKind::Keg:
			{
				// It lies on its side and rolls as far as it goes.
				const glm::vec2 way = HeadingVector(h.Heading);
				const float roll = glm::dot(Flat(h.Position), way) / KegRadius;
				const glm::vec3 axis(-way.y, 0.0f, way.x);
				const glm::quat lying = glm::quat(glm::vec3(0.0f, 1.0f, 0.0f), axis);
				const glm::quat rolling = glm::angleAxis(-roll, axis);
				Put(scene, Keg, { h.Position.x, KegRadius, h.Position.z }, glm::mat3_cast(rolling * lying), glm::vec3(1.0f));
				// The fuse burns faster towards its end.
				const float share = Saturate(h.Age / h.Life);
				const float beat = 0.5f + 0.5f * std::sin(h.Age * Mix(14.0f, 55.0f, share));
				Lamp(scene, h.Position + glm::vec3(0.0f, 0.75f, 0.0f), { 1.0f, 0.42f, 0.12f }, Mix(8.0f, 60.0f, share) * (0.35f + 0.65f * beat));
				break;
			}
			case HazardKind::Can:
			{
				const glm::vec2 way = HeadingVector(h.Heading);
				const glm::vec3 nose(way.x, 0.0f, way.y);
				const glm::vec3 side(-way.y, 0.0f, way.x);
				const float spin = h.Age * 9.0f;
				const glm::vec3 up = glm::vec3(0, 1, 0) * std::cos(spin) + side * std::sin(spin);
				Put(scene, team == 0 ? CanHome : CanAway, h.Position, glm::mat3(glm::cross(nose, up), nose, up), glm::vec3(1.25f));
				break;
			}
			case HazardKind::Swing:
			{
				// Hung from far above the middle of its swing.
				const glm::vec3 hook(h.Position.x * 0.25f, h.Position.y + 24.0f, h.Position.z);
				const glm::vec3 up = glm::normalize(hook - h.Position);
				const glm::vec3 side = glm::normalize(glm::cross(up, glm::vec3(0, 0, 1)));
				Put(scene, WreckingBall, h.Position, glm::mat3(side, up, glm::cross(side, up)), glm::vec3(1.0f));
				break;
			}
			case HazardKind::IceWallBlock:
			{
				const float rise = in * (1.0f + 0.18f * std::sin(in * Pi)) * SmoothStep(0.0f, 1.0f, out);
				Put(scene, Ice, { h.Position.x, -2.3f * (1.0f - rise), h.Position.z }, Facing(h.Heading), { h.Radius / IceHalf, 1.0f, 1.0f });
				Lamp(scene, h.Position + glm::vec3(0.0f, 1.1f, 0.0f), { 0.4f, 0.75f, 1.0f }, 9.0f * rise);
				break;
			}
			case HazardKind::Shockwave:
			{
				const float share = Saturate(h.Age / std::max(h.Life, 0.01f));
				const float r = std::max(0.1f, h.Radius * (1.0f - (1.0f - share) * (1.0f - share)));
				// Thinner and lower until it is gone into the ground.
				Put(scene, team == 0 ? WaveHome : WaveAway, { h.Position.x, -0.06f * share, h.Position.z }, still, { r, 3.4f * (1.0f - share) + 0.6f, r });
				Lamp(scene, h.Position + glm::vec3(0.0f, 1.0f, 0.0f), accents[team], 70.0f * (1.0f - share) * (1.0f - share));
				break;
			}
			case HazardKind::Blast:
			{
				const float share = Saturate(h.Age / std::max(h.Life, 0.01f));
				Lamp(scene, h.Position + glm::vec3(0.0f, 1.0f, 0.0f), h.Radius > 2.0f ? glm::vec3(1.0f, 0.55f, 0.2f) : accents[team], 160.0f * (1.0f - share) * (1.0f - share) * std::min(h.Radius, 3.0f) * 0.4f);
				break;
			}
			case HazardKind::Bolt:
			{
				const glm::vec3 gap = h.Target - h.Position;
				const float length = glm::length(gap);

				if (length < 0.1f || h.Age > h.Life)
				{
					break;
				}

				const glm::vec3 way = gap / length;
				const glm::vec3 side = glm::normalize(glm::cross(way, glm::vec3(0.02f, 1.0f, 0.01f)));
				const int frame = static_cast<int>(h.Age * 26.0f) + static_cast<int>(i);
				const float thick = 5.0f * (1.0f - 0.7f * Saturate(h.Age / h.Life));
				// Another one every few frames, rolled over.
				const float roll = static_cast<float>(frame) * 2.4f;
				const glm::vec3 up = glm::cross(side, way) * std::cos(roll) + side * std::sin(roll);
				Put(scene, static_cast<Model>(BoltA + frame % 3), h.Position, glm::mat3(way, up, glm::cross(way, up)), { length, thick, thick });
				Lamp(scene, h.Position + gap * 0.5f + glm::vec3(0.0f, 0.6f, 0.0f), { 0.5f, 0.7f, 1.0f }, 60.0f * (1.0f - Saturate(h.Age / h.Life)));
				break;
			}
			default:
				break;
			}
		}

		// The super strike in flight carries its own light.
		if (view.Ball.Super)
		{
			Lamp(scene, view.Ball.Position + glm::vec3(0.0f, 0.4f, 0.0f), accents[view.Ball.SuperTeam & 1u], 90.0f);
		}
		else if (view.Ball.Burning)
		{
			Lamp(scene, view.Ball.Position + glm::vec3(0.0f, 0.4f, 0.0f), { 1.0f, 0.45f, 0.12f }, 40.0f);
		}

		if (view.Super.On && view.Super.Player >= 0)
		{
			const PlayerView& striker = view.Players[static_cast<std::size_t>(view.Super.Player)];
			Lamp(scene, striker.Position + glm::vec3(0.0f, 0.4f, 0.0f), accents[static_cast<std::size_t>(TeamOf(view.Super.Player))], 30.0f + 16.0f * std::sin(clock * 23.0f));
		}

		// --- Marks. -----------------------------------------------------------------------------
		if (marks)
		{
			int mine = -1;

			for (int i = 0; i < MaxPlayers; ++i)
			{
				const PlayerView& player = view.Players[static_cast<std::size_t>(i)];

				if (!player.Active)
				{
					continue;
				}

				if (player.Controlled)
				{
					mine = i;

					if (marked != i)
					{
						marked = i;
						markSize = 1.9f; // Falls in on whoever it is now.
					}

					markSize += (1.0f - markSize) * (1.0f - std::exp(-dt * 13.0f));
					const float size = (player.Kind == Role::Captain ? 0.72f : 0.56f) * markSize;
					Put(scene, TeamOf(i) == 0 ? MarkHome : MarkAway, { player.Position.x, 0.012f, player.Position.z }, Facing(player.Heading), { size, 1.0f, size });
				}
				else if (player.MarkedReceiver > 0)
				{
					Put(scene, ReceiverMark, { player.Position.x, 0.010f, player.Position.z }, Facing(clock * 1.6f), { 0.5f, 1.0f, 0.5f });
				}
			}

			marked = mine;

			// Where a high ball comes down.
			if (view.Now == Phase::Play && view.Ball.Owner < 0 && !view.Ball.Super && view.Ball.Position.y > 0.9f)
			{
				const float g = 9.81f * std::max(0.05f, tuning.Of(Slider::Gravity));
				const float up = view.Ball.Velocity.y;
				const float t = (up + std::sqrt(std::max(0.0f, up * up + 2.0f * g * (view.Ball.Position.y - view.Ball.Radius)))) / g;
				const glm::vec2 at = Flat(view.Ball.Position) + Flat(view.Ball.Velocity) * t * (1.0f - 0.06f * t);

				if (t > 0.25f && t < 4.0f)
				{
					const float size = 0.32f + 0.55f * Saturate(t / 1.6f);
					Put(scene, LandingMark, { at.x, 0.008f, at.y }, still, { size, 0.5f, size });
				}
			}
		}

		// The rest go away.
		auto& registry = scene.GetRegistry();

		for (auto& kind : things)
		{
			for (Thing& thing : kind)
			{
				if (thing.Shown && !thing.Used)
				{
					thing.Shown = false;
					registry.patch<Engine::MeshRenderer>(thing.Entity, [](Engine::MeshRenderer& renderer) { renderer.Flags = Swim::Render::RenderObjectFlags::None; });
				}
			}
		}

		for (std::size_t i = lampsUsed; i < lamps.size(); ++i)
		{
			if (lamps[i].Shown)
			{
				lamps[i].Shown = false;
				registry.patch<Engine::Light>(lamps[i].Entity, [](Engine::Light& light) { light.Enabled = false; });
			}
		}
	}

	void PitchThings::Destroy(Engine::Scene& scene)
	{
		auto& registry = scene.GetRegistry();

		for (auto& kind : things)
		{
			for (Thing& thing : kind)
			{
				if (registry.valid(thing.Entity))
				{
					scene.DestroyEntity(thing.Entity);
				}
			}

			kind.clear();
		}

		for (Thing& lamp : lamps)
		{
			if (registry.valid(lamp.Entity))
			{
				scene.DestroyEntity(lamp.Entity);
			}

			lamp = {};
		}

		spawned = false;
	}

} // namespace SuperStrikers

#include "Art/Cast.h"

#include "Engine/Components/SkinnedMeshRenderer.h"
#include "Engine/Components/Transform.h"
#include "Engine/Systems/Camera/CameraSystem.h"
#include "Engine/Systems/Renderer/Runtime/RenderServices.h"
#include "Engine/Systems/Scene/Scene.h"
#include "Engine/Systems/SceneFile/SceneContent.h"
#include "Art/CastDrill.h"
#include "Art/CastPoser.h"
#include "Art/CastStore.h"
#include "Sim/Teams.h"

#include <glm/gtc/quaternion.hpp>

#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

namespace SuperStrikers
{

	using namespace Art;

	struct ShowFigure::State
	{
		const Model* Of = nullptr;
		Poser Pose;
		Art::Drill Act;
		int Team = 0;
		int Slot = 1;
		glm::vec3 At{ 0.0f };
		float Heading = 0.0f;
		float Scale = 1.0f;
		float Time = 0.0f;
		std::vector<entt::entity> Layers; // Of nothing until the files are there.
		bool Visible = true;
		bool First = true;
		bool Dressed = false;
	};

	ShowFigure::ShowFigure() = default;
	ShowFigure::~ShowFigure() = default;
	ShowFigure::ShowFigure(ShowFigure&&) noexcept = default;
	ShowFigure& ShowFigure::operator=(ShowFigure&&) noexcept = default;

	void ShowFigure::Spawn(Engine::Scene& scene, int team, int slot, const glm::vec3& position, float heading)
	{
		Destroy(scene);
		state = std::make_unique<State>();
		state->Team = ClampTeam(team);
		state->Slot = std::clamp(slot, 0, MaxPerTeam - 1);
		state->At = position;
		state->Heading = heading;
		state->Of = &ModelOf(state->Team, PartOf(state->Slot), false);
		state->Pose.Begin(state->Of->Bones, state->Of->Style, state->Team, state->Slot == 1, static_cast<std::uint32_t>(state->Team * 31 + state->Slot * 7 + 3));
	}

	void ShowFigure::Play(Action action, int variant)
	{
		if (state)
		{
			state->Act = {};
			state->Act.Doing = action;
			state->Act.Variant = variant;
			state->Act.Keeper = state->Slot == 0;
			state->Time = 0.0f;
		}
	}

	void ShowFigure::Update(Engine::Scene& scene, float dt)
	{
		if (!state)
		{
			return;
		}

		UpdateMoves();
		State& s = *state;
		auto& registry = scene.GetRegistry();
		auto* services = scene.GetRenderServices();

		if (!s.Dressed && services && services->HasRenderer() && IsShown(s.Team, PartOf(s.Slot), false))
		{
			for (const Layer& layer : LayersOf(*scene.GetContent(), *s.Of, s.Slot))
			{
				const entt::entity entity = scene.CreateEntity(std::string("Show ") + GetTeam(s.Team).Short);
				scene.AddComponent<Engine::Transform>(entity, Engine::Transform(s.At, glm::vec3(1.0f)));
				Engine::SkinnedMeshRenderer skin;
				skin.Mesh = layer.Mesh;
				skin.MaterialSet = scene.GetContent()->GetMaterial(layer.Material);
				scene.AddComponent<Engine::SkinnedMeshRenderer>(entity, std::move(skin));
				s.Layers.push_back(entity);
			}

			s.Dressed = !s.Layers.empty(); // Read for another scene, its files may still be on their way here.
		}

		s.Time += dt;

		if (const Lasts lasts = LengthOf(s.Act.Doing, s.Act.Variant); !lasts.Held && s.Time >= lasts.Length)
		{
			// Down is not where anybody stays.
			const bool down = s.Act.Doing == Action::KnockDown || s.Act.Doing == Action::BicycleKick || s.Act.Doing == Action::KeeperDive || s.Act.Doing == Action::Agony;
			Play(down ? Action::GetUp : Action::Move, 0);
		}

		Poser::Frame frame;
		DrillAt(s.Act, s.Time, frame.Player, frame.Ball);
		// It is about them: they do it on the spot.
		const float up = s.Act.Doing == Action::Floating ? frame.Player.Position.y : 0.0f;
		const float turned = frame.Player.Heading;
		frame.Player.Position = s.At + glm::vec3(0.0f, up * s.Scale, 0.0f);
		frame.Player.Velocity = glm::vec2(0.0f);
		frame.Player.Heading = s.Heading + turned;
		frame.Player.HasBall = false;
		frame.Player.Kind = s.Slot == 0 ? Role::Keeper : (s.Slot == 1 ? Role::Captain : Role::Minion);
		frame.Ball.Position = s.At + glm::vec3(0.0f, -50.0f, 0.0f);
		frame.Ball.Owner = -1;
		frame.Show = true;
		frame.Watch = s.At + glm::vec3(std::cos(s.Heading) * 6.0f, s.Of->Bones.Height * 0.95f * s.Scale, std::sin(s.Heading) * 6.0f);

		if (const auto* cameras = scene.GetCameraSystem())
		{
			// At whoever is looking, unless that is behind them.
			const glm::vec3 eye = cameras->GetCamera().GetPosition();
			const glm::vec3 way = eye - s.At;

			if (way.x * std::cos(s.Heading) + way.z * std::sin(s.Heading) > 0.35f * glm::length(way))
			{
				frame.Watch = eye;
			}
		}

		frame.Scale = s.Scale;
		frame.Dt = dt;
		frame.Cut = s.First;
		s.First = false;
		s.Pose.Update(frame);
		const glm::mat4& world = s.Pose.World();
		const float size = glm::length(glm::vec3(world[1]));

		for (const entt::entity entity : s.Layers)
		{
			if (!registry.valid(entity))
			{
				continue;
			}

			auto& transform = registry.get<Engine::Transform>(entity);
			transform.SetPosition(glm::vec3(world[3]));
			transform.SetRotation(glm::quat_cast(glm::mat3(world) / size));
			transform.SetScale(glm::vec3(size));
			auto& skin = registry.get<Engine::SkinnedMeshRenderer>(entity);
			ComputePalette(s.Of->Bones, s.Pose.Bones(), skin.Palette);
			skin.PoseRevision = s.Pose.Revision();
			skin.Flags = s.Visible ? Swim::Render::RenderObjectFlags::Default : Swim::Render::RenderObjectFlags::None;
		}
	}

	void ShowFigure::Place(const glm::vec3& position, float heading, float scale)
	{
		if (state)
		{
			// Carried there, not walked: nothing is blended from where they were.
			state->First = state->First || glm::distance(state->At, position) > 0.05f || state->Heading != heading || state->Scale != scale;
			state->At = position;
			state->Heading = heading;
			state->Scale = scale;
		}
	}

	void ShowFigure::SetVisible(Engine::Scene& scene, bool visible)
	{
		if (!state)
		{
			return;
		}

		state->Visible = visible;

		for (const entt::entity entity : state->Layers)
		{
			if (auto* skin = scene.GetRegistry().valid(entity) ? scene.GetRegistry().try_get<Engine::SkinnedMeshRenderer>(entity) : nullptr)
			{
				skin->Flags = visible ? Swim::Render::RenderObjectFlags::Default : Swim::Render::RenderObjectFlags::None;
			}
		}
	}

	void ShowFigure::Destroy(Engine::Scene& scene)
	{
		if (!state)
		{
			return;
		}

		for (const entt::entity entity : state->Layers)
		{
			if (scene.GetRegistry().valid(entity))
			{
				scene.DestroyEntity(entity);
			}
		}

		state.reset();
	}

	glm::vec3 ShowFigure::Head() const { return state ? state->Pose.HeadMiddle() : glm::vec3(0.0f); }

	bool ShowFigure::Spawned() const { return state != nullptr; }

} // namespace SuperStrikers

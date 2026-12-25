#include "Art/Cast.h"

#include "Engine/Components/MeshRenderer.h"
#include "Engine/Components/SkinnedMeshRenderer.h"
#include "Engine/Components/Transform.h"
#include "Engine/Systems/Renderer/Runtime/RenderServices.h"
#include "Engine/Systems/Scene/Scene.h"
#include "Engine/Systems/SceneFile/SceneContent.h"
#include "Art/CastPoser.h"
#include "Art/CastStore.h"
#include "Sim/Teams.h"

#include <glm/gtc/quaternion.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <string>
#include <vector>

namespace SuperStrikers
{

	namespace
	{

		using namespace Art;
		using Swim::Render::RenderObjectFlags;

		glm::vec3 Linear(const glm::vec3& c) { return glm::pow(glm::max(c, glm::vec3(0.0f)), glm::vec3(2.2f)); }

		std::array<float, 3> Rgb(const glm::vec3& c) { return { c.x, c.y, c.z }; }

		std::array<float, 4> Over(const glm::vec3& c, float a) { return { c.x, c.y, c.z, a }; }

		// What of the effects shows on the body; brighter and darker eight steps deep.
		struct Seen
		{
			std::uint16_t Effects = 0;
			bool Frozen = false;
			std::uint8_t Pulse = 0;

			bool operator==(const Seen&) const = default;
		};

		Seen Look(const PlayerView& p, float time)
		{
			Seen seen;
			seen.Effects = p.Effects & (EffectNitro | EffectIron | EffectSlow | EffectChill | EffectHotFoot | EffectGhost | EffectMagnet | EffectShock | EffectOnFire);
			seen.Frozen = p.Doing == Action::Frozen;

			if (p.Doing == Action::SuperCharge || p.Doing == Action::SuperStrike)
			{
				seen.Effects |= EffectOnFire;
			}

			const auto beat = [&](float often) { return static_cast<std::uint8_t>(std::lround(7.0f * (0.5f + 0.5f * std::sin(time * often)))); };

			if (seen.Effects & EffectShock)
			{
				seen.Pulse = static_cast<std::uint8_t>(static_cast<int>(time * 24.0f) * 5 % 8);
			}
			else if (seen.Effects & (EffectNitro | EffectHotFoot | EffectOnFire | EffectMagnet))
			{
				seen.Pulse = beat(seen.Effects & EffectNitro ? 26.0f : 9.0f);
			}

			return seen;
		}

		// The plain look with the effects on it: other surfaces and light of their own, no cards.
		Engine::MaterialDesc Dress(Engine::MaterialDesc desc, const Seen& seen, const glm::vec3& accent)
		{
			const float pulse = static_cast<float>(seen.Pulse) / 7.0f;
			// Shines in its own colours, tinted.
			const auto shine = [&](const glm::vec3& color, float level)
			{
				desc.EmissiveTexture = desc.BaseColorTexture;
				desc.Emissive = Rgb(color * level);
			};

			if (seen.Frozen || (seen.Effects & EffectChill))
			{
				desc.Overlay = Over({ 0.42f, 0.7f, 0.92f }, seen.Frozen ? 0.55f : 0.34f);
				desc.Emissive = {};
			}
			else if (seen.Effects & EffectSlow)
			{
				desc.Overlay = Over({ 0.1f, 0.085f, 0.03f }, 0.42f);
			}

			if (seen.Effects & (EffectOnFire | EffectHotFoot))
			{
				shine({ 1.0f, 0.36f, 0.07f }, 1.5f + 1.2f * pulse);
			}
			else if (seen.Effects & EffectNitro)
			{
				shine({ 0.25f, 0.75f, 1.0f }, 1.1f + 0.9f * pulse);
			}
			else if (seen.Effects & EffectMagnet)
			{
				shine(glm::mix(Linear(accent), glm::vec3(1.0f, 0.15f, 0.3f), 0.4f), 0.5f + 0.5f * pulse);
			}

			if (seen.Effects & EffectShock)
			{
				desc.Overlay = Over({ 0.5f, 0.75f, 1.0f }, 0.15f + 0.4f * pulse);
				desc.EmissiveTexture = desc.BaseColorTexture;
				desc.Emissive = Rgb(glm::vec3(0.5f, 0.8f, 1.0f) * 3.0f * pulse);
			}

			if (seen.Effects & EffectIron)
			{
				// Cast in metal: the seams and folds stay, in the bumps.
				desc.MetallicRoughnessTexture = {};
				desc.Metallic = 1.0f;
				desc.Roughness = 0.3f;
				desc.Overlay = Over({ 0.5f, 0.51f, 0.54f }, 0.86f);
				desc.Emissive = {};
			}

			if (seen.Effects & EffectGhost)
			{
				desc.Blend = Engine::MaterialBlend::Transparent;
				desc.BaseColor[3] = 0.3f;
				desc.Overlay = Over(glm::mix(Linear(accent), glm::vec3(0.75f, 0.9f, 1.0f), 0.6f), 0.7f);
				desc.EmissiveTexture = {};
				desc.Emissive = Rgb(Linear(accent) * 0.35f);
			}

			return desc;
		}

		void Remove(Engine::Scene& scene, entt::entity& entity)
		{
			if (scene.GetRegistry().valid(entity))
			{
				scene.DestroyEntity(entity);
			}

			entity = entt::null;
		}

		std::uint32_t Dye(Engine::RenderServices& services, const Engine::MaterialDesc& desc)
		{
			const std::uint32_t set = services.Materials->GetOrCreate(desc);

			// It may be there from the last match, in other colours.
			if (set != services.Materials->GetDefault())
			{
				services.Materials->Update(set, desc);
			}

			return set;
		}

	} // namespace

	// --- The players ------------------------------------------------------------------------------

	struct PlayerFigures::State
	{
		// The body, or the number on a minion's back.
		struct Worn
		{
			entt::entity Entity = entt::null;
			Engine::MaterialDesc Plain;
			std::uint32_t Material = 0;
		};

		struct One
		{
			const Model* Of = nullptr;
			Poser Pose;
			std::vector<Worn> Layers;
			Seen Now;
			entt::entity Ice = entt::null;
			bool There = false;	  // In this match at all.
			bool Hidden = false;  // By the camera.
			bool Shown = false;
			bool IceShown = false;
		};

		std::array<One, MaxPlayers> All;
		std::array<int, 2> Teams{};
		float Scale = 1.0f;
		float Time = 0.0f;
		bool Visible = true;
		bool First = true;
	};

	PlayerFigures::PlayerFigures() = default;
	PlayerFigures::~PlayerFigures() = default;
	PlayerFigures::PlayerFigures(PlayerFigures&&) noexcept = default;
	PlayerFigures& PlayerFigures::operator=(PlayerFigures&&) noexcept = default;

	void PlayerFigures::Spawn(Engine::Scene& scene, const MatchSetup& setup)
	{
		Destroy(scene);
		state = std::make_unique<State>();
		state->Teams = setup.Teams;
		state->Scale = setup.Tune.Of(Slider::PlayerScale);
		const bool clash = KitsClash(setup.Teams[0], setup.Teams[1]);
		auto* services = scene.GetRenderServices();
		auto* content = scene.GetContent();
		const bool drawn = services && services->HasRenderer() && content;
		const int side = std::clamp(static_cast<int>(setup.Rules.TeamSize), 1, MaxPerTeam);

		for (int i = 0; i < MaxPlayers; ++i)
		{
			State::One& one = state->All[static_cast<std::size_t>(i)];
			const int slot = SlotOf(i);
			const int team = setup.Teams[static_cast<std::size_t>(TeamOf(i))];

			if (slot >= side)
			{
				continue;
			}

			one.There = true;
			one.Of = &ModelOf(team, PartOf(slot), clash && TeamOf(i) == 1);
			one.Pose.Begin(one.Of->Bones, one.Of->Style, team, slot == 1, static_cast<std::uint32_t>(i) * 7919u + static_cast<std::uint32_t>(setup.Seed));

			if (!drawn)
			{
				continue;
			}

			for (const Layer& layer : LayersOf(*content, *one.Of, slot))
			{
				// A material each: effects show on one of them alone.
				State::Worn worn;
				const std::string name = "Player " + std::to_string(i) + (one.Layers.empty() ? "" : " Back");
				content->GetMaterialDesc(layer.Material, worn.Plain);
				worn.Plain.Name = "Strikers/" + name;
				worn.Material = Dye(*services, worn.Plain);
				worn.Entity = scene.CreateEntity(name);
				scene.AddComponent<Engine::Transform>(worn.Entity, Engine::Transform());
				Engine::SkinnedMeshRenderer skin;
				skin.Mesh = layer.Mesh;
				skin.MaterialSet = worn.Material;
				skin.Flags = RenderObjectFlags::None;
				scene.AddComponent<Engine::SkinnedMeshRenderer>(worn.Entity, std::move(skin));
				one.Layers.push_back(std::move(worn));
			}
		}
	}

	void PlayerFigures::Update(Engine::Scene& scene, const MatchSnapshot& snapshot, float dt, bool cut)
	{
		if (!state)
		{
			return;
		}

		UpdateMoves();
		auto& registry = scene.GetRegistry();
		auto* services = scene.GetRenderServices();
		const bool drawn = services && services->HasRenderer();
		state->Time += dt;

		for (int i = 0; i < MaxPlayers; ++i)
		{
			State::One& one = state->All[static_cast<std::size_t>(i)];

			if (!one.There)
			{
				continue;
			}

			const PlayerView& p = snapshot.Players[static_cast<std::size_t>(i)];
			const bool shown = state->Visible && !one.Hidden && p.Active;

			if (p.Active)
			{
				Poser::Frame frame;
				frame.Player = p;
				frame.Ball = snapshot.Ball;
				frame.Owns = snapshot.Ball.Owner == i;
				frame.Scale = state->Scale;
				frame.Dt = dt;
				// Somebody sent off and back stands where they are put.
				frame.Cut = cut || state->First || (shown && !one.Shown && !one.Hidden);
				one.Pose.Update(frame);
			}

			for (const State::Worn& worn : one.Layers)
			{
				if (!registry.valid(worn.Entity))
				{
					continue;
				}

				auto& skin = registry.get<Engine::SkinnedMeshRenderer>(worn.Entity);
				skin.Flags = shown ? RenderObjectFlags::Default : RenderObjectFlags::None;

				if (p.Active)
				{
					if (skin.PoseRevision != one.Pose.Revision())
					{
						ComputePalette(one.Of->Bones, one.Pose.Bones(), skin.Palette);
						skin.PoseRevision = one.Pose.Revision();
					}

					const glm::mat4& world = one.Pose.World();
					const float size = glm::length(glm::vec3(world[1]));
					auto& transform = registry.get<Engine::Transform>(worn.Entity);
					transform.SetPosition(glm::vec3(world[3]));
					transform.SetRotation(glm::quat_cast(glm::mat3(world) / size));
					transform.SetScale(glm::vec3(size));
				}
			}

			one.Shown = shown;

			if (!drawn)
			{
				continue;
			}

			if (const Seen seen = Look(p, state->Time + static_cast<float>(i)); !(seen == one.Now))
			{
				one.Now = seen;

				for (const State::Worn& worn : one.Layers)
				{
					if (worn.Material != services->Materials->GetDefault())
					{
						services->Materials->Update(worn.Material, Dress(worn.Plain, seen, GetTeam(state->Teams[static_cast<std::size_t>(TeamOf(i))]).Accent));
					}
				}
			}

			const bool ice = shown && p.Doing == Action::Frozen;

			if (ice && !registry.valid(one.Ice))
			{
				one.Ice = scene.CreateEntity("Ice " + std::to_string(i));
				scene.AddComponent<Engine::Transform>(one.Ice, Engine::Transform());
				scene.AddComponent<Engine::MeshRenderer>(one.Ice, Engine::MeshRenderer{});
				one.IceShown = false;
			}

			if (registry.valid(one.Ice) && ice != one.IceShown)
			{
				one.IceShown = ice;
				registry.patch<Engine::MeshRenderer>(one.Ice,
					[&](Engine::MeshRenderer& renderer)
					{
						renderer.Parts.clear();

						if (const Engine::ModelKit* kit = ice ? scene.GetContent()->GetKit(IceFile) : nullptr)
						{
							renderer.Parts = kit->Pieces.front().Parts;
						}
					});
			}

			if (ice)
			{
				// All of them in it, whatever they were doing: it grows in a moment and cracks off.
				glm::vec3 low(1.0e9f);
				glm::vec3 high(-1.0e9f);

				for (const Joint joint : { Art::Head, HandL, HandR, FootL, FootR, Chest, Pelvis, ForearmL, ForearmR, ShinL, ShinR })
				{
					const glm::vec3 at = glm::vec3(one.Pose.Bones()[joint][3]);
					low = glm::min(low, at);
					high = glm::max(high, at);
				}

				const float tall = std::max(high.y + (one.Of->Bones.Height - one.Of->Bones.Sculpted[Art::Head][3].y), 0.6f) + 0.08f;
				const glm::vec3 middle(0.5f * (low.x + high.x), 0.0f, 0.5f * (low.z + high.z));
				const float grown = std::min(p.ActionTime / 0.09f, 1.0f);
				const float over = 1.0f + 0.12f * std::sin(std::min(p.ActionTime / 0.22f, 1.0f) * 3.14159f);
				const float size = glm::length(glm::vec3(one.Pose.World()[1]));
				auto& transform = registry.get<Engine::Transform>(one.Ice);
				transform.SetPosition(glm::vec3(one.Pose.World() * glm::vec4(middle, 1.0f)));
				transform.SetRotation(glm::quat_cast(glm::mat3(one.Pose.World()) / size));
				transform.SetScale(glm::vec3((high.x - low.x) * 0.5f + 0.24f, tall * 0.5f, (high.z - low.z) * 0.5f + 0.24f) * glm::vec3(2.0f, 2.0f, 2.2f) * size * glm::vec3(over, grown * over, over));
			}
		}

		state->First = false;
	}

	glm::vec3 PlayerFigures::Head(int player) const
	{
		return state && player >= 0 && player < MaxPlayers && state->All[static_cast<std::size_t>(player)].There ? state->All[static_cast<std::size_t>(player)].Pose.HeadMiddle() : glm::vec3(0.0f);
	}

	glm::vec3 PlayerFigures::Foot(int player, bool right) const
	{
		return state && player >= 0 && player < MaxPlayers && state->All[static_cast<std::size_t>(player)].There ? state->All[static_cast<std::size_t>(player)].Pose.Sole(right) : glm::vec3(0.0f);
	}

	glm::vec3 PlayerFigures::Hand(int player, bool right) const
	{
		return state && player >= 0 && player < MaxPlayers && state->All[static_cast<std::size_t>(player)].There ? state->All[static_cast<std::size_t>(player)].Pose.Palm(right) : glm::vec3(0.0f);
	}

	bool PlayerFigures::HoldsBall(int player, glm::vec3& at) const
	{
		return state && player >= 0 && player < MaxPlayers && state->All[static_cast<std::size_t>(player)].There && state->All[static_cast<std::size_t>(player)].Pose.Holds(at);
	}

	void PlayerFigures::SetVisible(Engine::Scene& scene, bool visible)
	{
		if (!state)
		{
			return;
		}

		state->Visible = visible;

		// At once: the picture may be taken before the next Update.
		for (State::One& one : state->All)
		{
			for (const State::Worn& worn : one.Layers)
			{
				if (auto* skin = scene.GetRegistry().valid(worn.Entity) ? scene.GetRegistry().try_get<Engine::SkinnedMeshRenderer>(worn.Entity) : nullptr)
				{
					skin->Flags = visible && !one.Hidden && one.Shown ? RenderObjectFlags::Default : RenderObjectFlags::None;
				}
			}
		}
	}

	void PlayerFigures::SetVisible(Engine::Scene& scene, int player, bool visible)
	{
		if (state && player >= 0 && player < MaxPlayers)
		{
			state->All[static_cast<std::size_t>(player)].Hidden = !visible;
			SetVisible(scene, state->Visible);
		}
	}

	void PlayerFigures::SetScale(float scale)
	{
		if (state)
		{
			state->Scale = scale;
		}
	}

	bool PlayerFigures::Spawned() const { return state != nullptr; }

	void PlayerFigures::Destroy(Engine::Scene& scene)
	{
		if (!state)
		{
			return;
		}

		for (State::One& one : state->All)
		{
			for (State::Worn& worn : one.Layers)
			{
				Remove(scene, worn.Entity);
			}

			Remove(scene, one.Ice);
		}

		state.reset();
	}

	// --- The ball ---------------------------------------------------------------------------------

	struct BallFigure::State
	{
		entt::entity Body = entt::null;
		Engine::MaterialDesc Plain;
		std::uint32_t Material = 0;
		glm::quat Turn{ 1.0f, 0.0f, 0.0f, 0.0f };
		glm::vec3 At{ 0.0f };
		glm::vec3 Off{ 0.0f };		 // Of the hands from where the match has it.
		glm::vec3 Velocity{ 0.0f };
		glm::vec3 Press{ 0.0f, 1.0f, 0.0f }; // Which way it was hit.
		float Hit = 0.0f;			 // How hard, 0..1.
		float Since = 1.0f;
		std::array<int, 2> Teams{};
		int Heat = -1;				 // What the material shows, in steps.
		std::uint64_t Revision = 0;
		bool Visible = true;
		bool First = true;
	};

	BallFigure::BallFigure() = default;
	BallFigure::~BallFigure() = default;
	BallFigure::BallFigure(BallFigure&&) noexcept = default;
	BallFigure& BallFigure::operator=(BallFigure&&) noexcept = default;

	void BallFigure::Spawn(Engine::Scene& scene, const MatchSetup& setup)
	{
		Destroy(scene);
		state = std::make_unique<State>();
		state->Teams = setup.Teams;
		state->Body = scene.CreateEntity("Ball");
		scene.AddComponent<Engine::Transform>(state->Body, Engine::Transform());

		auto* services = scene.GetRenderServices();
		const Engine::ModelKit* kit = services && services->HasRenderer() && scene.GetContent() ? scene.GetContent()->GetKit(BallFile) : nullptr;

		if (const Engine::ModelPiece* ball = kit ? kit->Find("Ball") : nullptr; ball && !ball->Skins.empty())
		{
			scene.GetContent()->GetMaterialDesc(GetBallMaterial(setup.Teams[0]), state->Plain);
			state->Plain.Name = "Strikers/Ball";
			state->Material = Dye(*services, state->Plain);
			Engine::SkinnedMeshRenderer skin;
			skin.Mesh = ball->Skins.front().Mesh;
			skin.MaterialSet = state->Material;
			scene.AddComponent<Engine::SkinnedMeshRenderer>(state->Body, std::move(skin));
		}
	}

	void BallFigure::Update(Engine::Scene& scene, const MatchSnapshot& snapshot, float dt, bool cut, const PlayerFigures* figures)
	{
		if (!state || !scene.GetRegistry().valid(state->Body))
		{
			return;
		}

		State& s = *state;
		const BallView& ball = snapshot.Ball;
		cut = cut || s.First;
		s.First = false;

		// In somebody's hands, and out of them again without a jump.
		glm::vec3 want(0.0f);

		if (glm::vec3 at(0.0f); figures && ball.Owner >= 0 && figures->HoldsBall(ball.Owner, at))
		{
			want = at - ball.Position;
		}

		s.Off = cut ? want : (dt > 0.0f ? want + (s.Off - want) * std::exp(-dt / 0.045f) : s.Off);
		s.At = ball.Position + s.Off;

		if (dt > 0.0f)
		{
			if (const float rate = glm::length(ball.Spin); rate > 1.0e-3f)
			{
				s.Turn = glm::normalize(glm::angleAxis(rate * dt, ball.Spin / rate) * s.Turn);
			}

			const glm::vec3 change = ball.Velocity - s.Velocity;
			const float hard = glm::length(change);
			s.Since += dt;

			// Kicked, or into something: harder than any roll or fall changes it.
			if (!cut && hard > 6.0f && (hard - 6.0f) / 26.0f > s.Hit * std::exp(-14.0f * s.Since))
			{
				s.Hit = std::min((hard - 6.0f) / 26.0f, 1.0f);
				s.Press = change / hard;
				s.Since = 0.0f;
			}

			s.Velocity = ball.Velocity;
		}

		if (cut)
		{
			s.Hit = 0.0f;
			s.Velocity = ball.Velocity;
		}

		// Flat along the hit, then ringing; drawn out a little when it flies fast.
		const float squash = -0.34f * s.Hit * std::cos(s.Since * 48.0f) * std::exp(-14.0f * s.Since);
		const float speed = glm::length(ball.Velocity);
		const float drawn = std::clamp((speed - 18.0f) / 30.0f, 0.0f, 1.0f) * 0.14f;
		const auto stretch = [](const glm::vec3& way, float by)
		{
			const float along = std::max(1.0f + by, 0.3f);
			const float across = 1.0f / std::sqrt(along);
			return glm::mat3(across) + (along - across) * glm::outerProduct(way, way);
		};
		glm::mat3 shape = glm::mat3_cast(s.Turn);

		if (drawn > 0.0f)
		{
			shape = stretch(ball.Velocity / speed, drawn) * shape;
		}

		shape = stretch(s.Press, squash) * shape;
		auto& registry = scene.GetRegistry();
		auto& transform = registry.get<Engine::Transform>(s.Body);
		transform.SetPosition(s.At);
		transform.SetScale(glm::vec3(ball.Radius));

		if (auto* skin = registry.try_get<Engine::SkinnedMeshRenderer>(s.Body))
		{
			skin->Palette.assign(1, { shape[0][0], shape[1][0], shape[2][0], 0.0f, shape[0][1], shape[1][1], shape[2][1], 0.0f, shape[0][2], shape[1][2], shape[2][2], 0.0f });
			skin->PoseRevision = ++s.Revision;
			skin->Flags = s.Visible ? RenderObjectFlags::Default : RenderObjectFlags::None;
		}

		auto* services = scene.GetRenderServices();
		const int kind = ball.Super ? 2 + ball.SuperTeam : (ball.Burning ? 1 : 0);
		const int heat = kind * 100 + static_cast<int>(std::lround(std::clamp(ball.Heat, 0.0f, 1.0f) * 32.0f));

		if (services && services->HasRenderer() && heat != s.Heat && s.Material != services->Materials->GetDefault())
		{
			s.Heat = heat;
			Engine::MaterialDesc desc = s.Plain;

			if (ball.Super)
			{
				const glm::vec3 accent = Linear(GetTeam(s.Teams[ball.SuperTeam & 1u]).Accent);
				desc.Emissive = Rgb((accent * accent + accent * 0.25f + glm::vec3(0.02f)) * 13.0f);
				desc.BaseColor = { accent.x * 0.3f, accent.y * 0.3f, accent.z * 0.3f, 1.0f };
			}
			else if (ball.Burning)
			{
				// Charred: what shines is what is left of its colours.
				desc.BaseColor = { 0.12f, 0.08f, 0.06f, 1.0f };
				desc.Emissive = { 14.0f, 3.1f, 0.32f };
			}
			else
			{
				const float hot = ball.Heat * ball.Heat;
				const float left = 1.0f - 0.55f * hot;
				desc.BaseColor = { left, left * (1.0f - 0.2f * hot), left * (1.0f - 0.3f * hot), 1.0f };
				desc.Emissive = Rgb(glm::mix(glm::vec3(1.0f, 0.22f, 0.03f), glm::vec3(1.0f, 0.42f, 0.09f), ball.Heat) * 6.5f * hot);
			}

			services->Materials->Update(s.Material, desc);
		}
	}

	glm::vec3 BallFigure::Position() const { return state ? state->At : glm::vec3(0.0f); }

	void BallFigure::SetVisible(Engine::Scene& scene, bool visible)
	{
		if (!state)
		{
			return;
		}

		state->Visible = visible;

		if (auto* skin = scene.GetRegistry().valid(state->Body) ? scene.GetRegistry().try_get<Engine::SkinnedMeshRenderer>(state->Body) : nullptr)
		{
			skin->Flags = visible ? RenderObjectFlags::Default : RenderObjectFlags::None;
		}
	}

	void BallFigure::Destroy(Engine::Scene& scene)
	{
		if (state)
		{
			Remove(scene, state->Body);
			state.reset();
		}
	}

} // namespace SuperStrikers

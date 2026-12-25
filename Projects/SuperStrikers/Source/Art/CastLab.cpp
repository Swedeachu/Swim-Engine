#include "Art/CastLab.h"

#include "Engine/Commands/CommandRegistry.h"
#include "Engine/Components/SkinnedMeshRenderer.h"
#include "Engine/Components/Transform.h"
#include "Engine/Systems/Camera/CameraSystem.h"
#include "Engine/Systems/Renderer/Runtime/RenderServices.h"
#include "Engine/Runtime/Spawning.h"
#include "Engine/Systems/SceneFile/SceneContent.h"
#include "Art/CastDrill.h"
#include "Art/CastPoser.h"
#include "Art/CastStore.h"

#include <glm/gtc/quaternion.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <iostream>
#include <sstream>

namespace SuperStrikers
{

	namespace
	{

		constexpr float AtCamera = 1.5707963f;

		glm::vec3 Turned(const glm::vec3& v, float heading)
		{
			const float c = std::cos(heading);
			const float s = std::sin(heading);
			return { c * v.x - s * v.z, v.y, s * v.x + c * v.z };
		}

	} // namespace

	// One moment of an action, and the ball of that moment.
	struct CastLab::Still
	{
		Art::Poser Pose;
		std::vector<entt::entity> Bodies;
		entt::entity Ball = entt::null;
	};

	void CastLab::Read(const std::string& whole)
	{
		// The first; the others wait for its picture.
		const auto end = whole.find(';');
		const std::string text = whole.substr(0, end);
		next = end == std::string::npos ? std::string() : whole.substr(end + 1);
		std::istringstream in(text);

		for (std::string word; in >> word;)
		{
			if (const auto at = word.find('='); at != std::string::npos)
			{
				if (word.starts_with("show="))
				{
					words.clear();
				}

				words[word.substr(0, at)] = word.substr(at + 1);
			}
		}

		weather = Weather{};
		weather.Hour = Number("hour", 14.0f);
		weather.Rain = Number("rain", 0.0f);
		weather.Clouds = 0.25f;
		changed = true;
	}

	float CastLab::Number(const char* name, float otherwise) const
	{
		const auto found = words.find(name);
		return found == words.end() ? otherwise : static_cast<float>(std::atof(found->second.c_str()));
	}

	std::string CastLab::Word(const char* name, const char* otherwise) const
	{
		const auto found = words.find(name);
		return found == words.end() ? otherwise : found->second;
	}

	int CastLab::Init()
	{
		look.Enter(*this);
		const Engine::GameGraphics::FrameScope graphics(*this, true);
		words = { { "show", "captains" } };
		const char* text = std::getenv("STRIKERS_CAST");
		Read(text ? text : "");
		sky.Apply(*this, static_cast<int>(StadiumId::Scrapyard), pitch, weather);

		if (auto* render = GetRenderServices(); render && render->HasRenderer())
		{
			Engine::SpawnMesh(*this, { "Ground", render->Meshes->Get(Engine::BuiltinMesh::Cube), Engine::NamedMaterial(*render->Materials, "Cast lab ground", glm::vec3(0.075f, 0.085f, 0.08f), 0.0f, 0.86f), { 0.0f, -0.1f, 0.0f }, { 90.0f, 0.2f, 60.0f } });
			Engine::SpawnMesh(*this, { "Wall", render->Meshes->Get(Engine::BuiltinMesh::Cube), Engine::NamedMaterial(*render->Materials, "Cast lab wall", glm::vec3(0.2f, 0.21f, 0.23f), 0.0f, 0.9f), { 0.0f, 3.0f, -12.0f }, { 90.0f, 6.0f, 0.3f } });
		}

		if (auto* commands = GetServices().Commands)
		{
			commands->Unregister("strikers_cast");
			commands->Register("strikers_cast",
				[this](const std::vector<std::string>& arguments)
				{
					std::string all;

					for (const std::string& argument : arguments)
					{
						all += argument + " ";
					}

					Read(all);
				});
		}

		return 0;
	}

	void CastLab::Clear()
	{
		for (ShowFigure& figure : shown)
		{
			figure.Destroy(*this);
		}

		for (const auto& still : stills)
		{
			for (const entt::entity body : still->Bodies)
			{
				DestroyEntity(body);
			}

			if (GetRegistry().valid(still->Ball))
			{
				DestroyEntity(still->Ball);
			}
		}

		shown.clear();
		stills.clear();
		sides.Destroy(*this);
		ball.Destroy(*this);
		standing = false;
	}

	void CastLab::LookAt(const glm::vec3& from, const glm::vec3& at, float fov)
	{
		eye = at + (from - at) * Number("near", 1.0f);
		target = at;

		if (auto* cameras = GetCameraSystem())
		{
			cameras->GetCamera().SetFieldOfView(fov);
			cameras->RequestCameraCut();
		}
	}

	bool CastLab::Stand()
	{
		using namespace Art;
		const std::string show = Word("show", "captains");
		const float yaw = AtCamera + glm::radians(Number("yaw", 0.0f));
		const float scale = Number("scale", 1.0f);
		const int team = std::clamp(static_cast<int>(Number("team", 0)), 0, TeamCount - 1);
		const int slot = std::clamp(static_cast<int>(Number("slot", 1)), 0, MaxPerTeam - 1);

		if (show == "sides" || show == "ball")
		{
			MatchSetup setup;
			setup.Teams = show == "ball" ? std::array<int, 2>{ team, team } : std::array<int, 2>{ static_cast<int>(Number("home", 0)), static_cast<int>(Number("away", 1)) };
			setup.Rules.TeamSize = static_cast<int>(Number("size", 11));
			Cast::Prepare(*this, setup.Teams[0], setup.Teams[1]);

			if (!Cast::Update(*this))
			{
				return false;
			}

			snapshot = MatchSnapshot{};

			if (show == "sides")
			{
				sides.Spawn(*this, setup);
				LookAt({ 0.0f, 9.0f, 21.0f }, { 0.0f, 0.4f, 0.0f }, 40.0f);
			}
			else
			{
				LookAt({ 0.35f, 0.75f, 1.6f }, { 0.0f, 0.3f, 0.0f }, 32.0f);
			}

			ball.Spawn(*this, setup);
			return true;
		}

		if (show == "one" || show == "strip")
		{
			Cast::Prepare(*this, team, team);
		}
		else
		{
			Cast::PrepareAll(*this);
		}

		const bool all = Cast::Update(*this);

		if (show == "strip")
		{
			if (!all)
			{
				return false;
			}

			const Model& model = ModelOf(team, PartOf(slot), false);
			Engine::SceneContent& content = *GetContent();
			const std::vector<Layer> layers = LayersOf(content, model, slot);
			const Engine::ModelPiece::Skinned& leather = content.GetKit(BallFile)->Find("Ball")->Skins.at(0);
			Art::Drill drill;
			drill.Doing = static_cast<Action>(static_cast<int>(Number("action", 3)));
			drill.Variant = static_cast<int>(Number("variant", 0));
			drill.Speed = Number("speed", 0.0f);
			drill.Strafe = glm::radians(Number("strafe", 0.0f));
			drill.Turning = Number("turn", 0.0f);
			drill.RightFoot = Number("left", 0.0f) < 0.5f;
			drill.WithBall = Number("ball", 0.0f) > 0.5f;
			drill.Side = Number("side", 1.0f);
			drill.Keeper = slot == 0;
			drill.Stamina = Number("stamina", 1.0f);
			drill.Balance = Number("balance", 1.0f);
			drill.Effects = static_cast<std::uint16_t>(Number("effects", 0.0f));
			drill.Blow = { Number("hitx", 0.0f), Number("hity", 0.0f), Number("hitz", 0.0f) };
			drill.BlowPart = static_cast<int>(Number("part", 1.0f));
			const Lasts lasts = LengthOf(drill.Doing, drill.Variant);
			const float from = Number("from", 0.0f);
			const float to = Number("to", lasts.Held ? 1.2f : lasts.Length);
			const int frames = std::clamp(static_cast<int>(Number("frames", 8)), 1, 24);
			const float apart = Number("apart", 1.35f * std::max(model.Bones.Height, 1.5f) * 0.8f);
			const float turn = glm::radians(Number("yaw", 90.0f)); // From the side, as a match is seen.
			const float before = Number("pre", 0.5f);
			Art::Drill standing;
			// Another speed before, and another way to go from then on: how one becomes the other.
			const bool changes = words.contains("was") || words.contains("face");
			const float face = glm::radians(Number("face", 0.0f));
			standing.Speed = Number("was", drill.Speed);
			standing.Strafe = drill.Strafe;
			standing.Turning = drill.Turning;
			standing.Balance = drill.Balance;

			if (words.contains("after"))
			{
				standing.Doing = static_cast<Action>(static_cast<int>(Number("after", 0)));
			}

			standing.Keeper = drill.Keeper;
			standing.WithBall = drill.WithBall;

			for (int k = 0; k < frames; ++k)
			{
				auto still = std::make_shared<Still>();
				still->Pose.Begin(model.Bones, model.Style, team, slot == 1, 77);
				const float end = from + (to - from) * static_cast<float>(k) / static_cast<float>(std::max(frames - 1, 1));
				Poser::Frame frame;
				frame.Scale = scale;
				constexpr float Dt = 1.0f / 120.0f;
				float at = -before;
				bool first = true;
				glm::vec2 went(standing.Speed, 0.0f);
				glm::vec2 place(0.0f);
				float heads = 0.0f;

				// Played up to that moment: what it was doing before is part of how it looks.
				while (true)
				{
					const Art::Drill& now = at < -1.0e-4f ? standing : drill;
					DrillAt(now, at < -1.0e-4f ? at + before : at, frame.Player, frame.Ball);

					if (at < -1.0e-4f)
					{
						// So that it goes on from the origin.
						PlayerView last;
						BallView lastBall;
						DrillAt(now, before, last, lastBall);
						frame.Player.Position -= last.Position;
						frame.Ball.Position -= last.Position;
					}

					if (changes)
					{
						// As fast as anybody in a match gets there.
						const float toward = at < 0.0f ? 0.0f : face;
						const glm::vec2 wish = HeadingVector(toward + (at < 0.0f ? 0.0f : drill.Strafe)) * now.Speed;
						const glm::vec2 lack = wish - went;
						went += lack * std::min(1.0f, 24.0f * Dt / std::max(Length(lack), 1.0e-4f));
						place += went * Dt;
						heads += std::clamp(WrapAngle(toward - heads), -11.0f * Dt, 11.0f * Dt);
						const glm::vec3 moved = Ground(place) - frame.Player.Position;
						frame.Player.Position += moved;
						frame.Ball.Position += moved;
						frame.Player.Velocity = went;
						frame.Player.Heading = heads;
					}

					frame.Owns = frame.Player.HasBall;
					frame.Dt = first ? 0.0f : Dt;
					frame.Cut = first;
					first = false;
					still->Pose.Update(frame);

					if (at >= end - 1.0e-4f)
					{
						break;
					}

					at = std::min(at + Dt, end);
				}

				const float heading = AtCamera - turn;
				const glm::vec3 spot((static_cast<float>(k) - 0.5f * static_cast<float>(frames - 1)) * apart, 0.0f, 0.0f);
				const glm::vec3 here(frame.Player.Position.x, 0.0f, frame.Player.Position.z);
				const glm::quat about = glm::angleAxis(-heading, glm::vec3(0, 1, 0));
				const glm::mat4 world = still->Pose.World();
				const float size = glm::length(glm::vec3(world[1]));

				for (const Layer& layer : layers)
				{
					const entt::entity body = still->Bodies.emplace_back(CreateEntity("Still"));
					AddComponent<Engine::Transform>(body, Engine::Transform(spot + Turned(glm::vec3(world[3]) - here, heading), glm::vec3(size), about * glm::quat_cast(glm::mat3(world) / size)));
					Engine::SkinnedMeshRenderer skin;
					skin.Mesh = layer.Mesh;
					skin.MaterialSet = content.GetMaterial(layer.Material);
					ComputePalette(model.Bones, still->Pose.Bones(), skin.Palette);
					skin.PoseRevision = 1;
					AddComponent<Engine::SkinnedMeshRenderer>(body, std::move(skin));
				}

				glm::vec3 held = frame.Ball.Position;
				still->Pose.Holds(held);

				if (drill.WithBall || MeetsBall(drill.Doing))
				{
					still->Ball = CreateEntity("Still ball");
					AddComponent<Engine::Transform>(still->Ball, Engine::Transform(spot + Turned(held - here, heading), glm::vec3(frame.Ball.Radius)));
					Engine::SkinnedMeshRenderer ballSkin;
					ballSkin.Mesh = leather.Mesh;
					ballSkin.MaterialSet = content.GetMaterial(GetBallMaterial(team));
					ballSkin.Palette.assign(1, { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0 });
					ballSkin.PoseRevision = 1;
					AddComponent<Engine::SkinnedMeshRenderer>(still->Ball, std::move(ballSkin));
				}

				stills.push_back(std::move(still));
			}

			const float wide = apart * static_cast<float>(frames);
			LookAt({ 0.0f, 1.5f, wide * 1.15f }, { 0.0f, model.Bones.Height * 0.52f * scale, 0.0f }, 30.0f);
			return true;
		}

		if (show == "one")
		{
			if (!Cast::Ready(team, slot))
			{
				return false;
			}

			shown.emplace_back().Spawn(*this, team, slot, glm::vec3(0.0f), yaw);
			shown.back().Place(glm::vec3(0.0f), yaw, scale);

			if (words.contains("action"))
			{
				shown.back().Play(static_cast<Action>(static_cast<int>(Number("action", 0))), static_cast<int>(Number("variant", 0)));
			}

			const float tall = ModelOf(team, PartOf(slot), false).Bones.Height * scale;
			LookAt({ 0.35f, tall * 0.72f, tall * 2.25f }, { 0.0f, tall * 0.52f, 0.0f }, 30.0f);
			return true;
		}

		const int who = show == "keepers" ? 0 : (show == "minions" ? 2 : 1);

		for (int k = 0; k < TeamCount; ++k)
		{
			if (!Cast::Ready(k, who))
			{
				return false;
			}
		}

		for (int k = 0; k < TeamCount; ++k)
		{
			const float x = (static_cast<float>(k % 6) - 2.5f + (k < 6 ? 0.0f : 0.5f)) * 2.1f;
			shown.emplace_back().Spawn(*this, k, who, { x, 0.0f, k < 6 ? 1.6f : -1.4f }, yaw);
		}

		LookAt({ 0.0f, 3.4f, 14.6f }, { 0.25f, 1.0f, 0.0f }, 30.0f);
		return true;
	}

	// Everybody runs in their own circles; the visitors show an effect each.
	void CastLab::PlayAbout(float dt)
	{
		const bool alone = Word("show", "") == "ball";
		const int side = alone ? 0 : static_cast<int>(Number("size", 11));

		for (int i = 0; i < MaxPlayers; ++i)
		{
			PlayerView& p = snapshot.Players[static_cast<std::size_t>(i)];
			const int slot = SlotOf(i);
			p.Active = slot < side;
			const float speed = 1.5f + 6.0f * static_cast<float>(slot * 37 % 11) / 10.0f;
			const float round = 1.4f + 0.25f * static_cast<float>(slot % 3);
			const float angle = time * speed / round + static_cast<float>(i);
			const glm::vec3 middle((static_cast<float>(slot % 6) - 2.5f) * 3.0f, 0.0f, (TeamOf(i) == 0 ? -1.0f : 3.0f) - (slot >= 6 ? 6.0f : 0.0f));
			p.Kind = slot == 0 ? Role::Keeper : (slot == 1 ? Role::Captain : Role::Minion);
			p.Position = middle + glm::vec3(std::cos(angle), 0.0f, std::sin(angle)) * round * 0.6f;
			p.Velocity = glm::vec2(-std::sin(angle), std::cos(angle)) * speed * 0.6f;
			p.Heading = std::atan2(p.Velocity.y, p.Velocity.x);

			if (TeamOf(i) == 1 && slot >= 1)
			{
				p.Effects = slot <= 10 ? static_cast<std::uint16_t>(1u << (slot - 1)) : 0;

				if (slot == 6 && std::fmod(time, 3.0f) > 1.2f)
				{
					p.Effects = 0;
					p.Doing = Action::Frozen;
					p.ActionTime = std::fmod(time, 3.0f) - 1.2f;
					p.ActionLength = 1.8f;
					p.Velocity = glm::vec2(0.0f);
				}
				else
				{
					p.Doing = Action::Move;
					p.ActionTime = time;
				}
			}
		}

		BallView& b = snapshot.Ball;
		b.Radius = alone ? 0.3f : 0.19f;
		b.Spin = alone ? glm::vec3(0.3f, 0.9f, 0.1f) : glm::vec3(0.0f, 0.0f, -12.0f);
		b.Position = alone ? glm::vec3(0.0f, 0.3f, 0.0f) : glm::vec3(std::fmod(time * 4.0f, 16.0f) - 8.0f, 0.19f, 7.0f);
		b.Heat = Number("heat", 0.0f);
		b.Super = Number("super", 0.0f) > 0.5f;
		b.Burning = Number("burning", 0.0f) > 0.5f;
		b.SuperTeam = static_cast<std::uint8_t>(Number("team", 0.0f));
		b.Owner = -1;
		snapshot.PlayersPerTeam = static_cast<std::uint8_t>(side);

		if (sides.Spawned())
		{
			const auto start = std::chrono::steady_clock::now();
			sides.Update(*this, snapshot, dt, false);
			posing += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();

			if (++posed == 240)
			{
				std::cout << "[Cast lab] " << 2 * side << " figures: " << posing / posed << " ms a frame\n";
				posing = 0.0;
				posed = 0;
			}
		}

		ball.Update(*this, snapshot, dt, false, sides.Spawned() ? &sides : nullptr);
	}

	void CastLab::Update(double delta)
	{
		const Engine::GameGraphics::FrameScope graphics(*this, true);
		const float dt = static_cast<float>(delta);
		auto* render = GetRenderServices();
		auto* cameras = GetCameraSystem();

		if (!render || !render->HasRenderer() || !cameras)
		{
			return;
		}

		if (changed)
		{
			changed = false;
			Clear();
			sky.Set(*this, weather);
		}

		if (!standing)
		{
			standing = Stand();
			time = 0.0f;
			stood = 0;

			if (standing)
			{
				std::cout << "[Cast lab] standing\n";
			}
		}

		time += dt;
		Cast::Update(*this);

		for (ShowFigure& figure : shown)
		{
			figure.Update(*this, dt);
		}

		if (ball.Position() != glm::vec3(0.0f) || sides.Spawned() || Word("show", "") == "ball")
		{
			PlayAbout(dt);
		}

		cameras->GetCamera().LookAt(eye, target);

		// By itself, once it has stood for a while.
		if (const std::string picture = Word("capture", ""); standing && !picture.empty())
		{
			const int settle = static_cast<int>(Number("settle", 60));

			if (++stood == settle)
			{
				DispatchCommand("capture " + picture);
			}
			else if (stood == settle + 3)
			{
				if (next.empty())
				{
					DispatchCommand("quit");
				}
				else
				{
					Read(std::string(next));
				}
			}
		}

		sky.Update(*this, dt, eye, target);
	}

	int CastLab::Exit()
	{
		Clear();
		sky.Remove(*this);

		if (auto* commands = GetServices().Commands)
		{
			commands->Unregister("strikers_cast");
		}

		look.Leave(*this);
		return 0;
	}

} // namespace SuperStrikers

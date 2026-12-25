#include "Art/GoalNets.h"
#include "GameFiles.h"

#include "Engine/Components/SkinnedMeshRenderer.h"
#include "Engine/Components/Transform.h"
#include "Engine/Systems/Camera/CameraSystem.h"
#include "Engine/Systems/Renderer/Runtime/MaterialLibrary.h"
#include "Engine/Systems/Renderer/Runtime/RenderServices.h"
#include "Engine/Systems/Renderer/Runtime/RenderSettings.h"
#include "Engine/Systems/Scene/RenderExtraction/Runtime/SceneRenderBridge.h"
#include "Engine/Systems/Reflection/TypeRegistry.h"
#include "Engine/Systems/Scene/Scene.h"
#include "Engine/Systems/SceneFile/SceneContent.h"
#include "Sim/SimMath.h"

#include <algorithm>
#include <cmath>
#include <iostream>
#include <mutex>
#include <string>
#include <tuple>
#include <vector>

namespace SuperStrikers
{

	namespace
	{

		constexpr float CordRadius = 0.0022f; // As most of them are.
		constexpr float KnotMass = GoalNets::KnotMass;
		constexpr float Floor = GoalNets::Floor;

		// Empty, and said once, when there is something wrong with it.
		NetAsset ReadNet(const std::string& path)
		{
			struct Known : Engine::TypeRegistry
			{
				Known() { RegisterNetType(*this); }
			};

			static const Known types;
			NetAsset net;
			std::string error = "there are no files";
			const auto files = GetGameFiles();
			bool good = files && files->ReadAsset("Assets/" + path, types, "Goal Net", &net, &error);

			if (good && !net.IsWhole())
			{
				error = "its lists do not fit together";
				good = false;
			}

			if (!good)
			{
				std::cerr << "[Strikers] Assets/" << path << ": " << error << '\n';
				return {};
			}

			return net;
		}

		// What Spawn needs, read once for a goal's size.
		struct Built
		{
			std::tuple<float, float, float, float> Size;
			std::string Name;
			Engine::ClothSheet Sheet; // Hanging still.
			Engine::ProceduralMeshes::SkinnedMeshData Cords;
			Engine::ClothPose Pose;
		};

		std::mutex builtMutex;
		std::shared_ptr<const Built> built;

		std::tuple<float, float, float, float> SizeOf(const Pitch& pitch)
		{
			return { pitch.GoalHalfWidth, pitch.GoalHeight, pitch.GoalDepth, pitch.PostRadius };
		}

		std::shared_ptr<const Built> Read(const Pitch& pitch)
		{
			auto result = std::make_shared<Built>();
			result->Size = SizeOf(pitch);
			result->Name = "Strikers " + GoalNets::FileOf(pitch);
			const NetAsset net = ReadNet(GoalNets::FileOf(pitch));

			Engine::ClothSheetDesc desc;
			desc.ParticleMass = KnotMass;
			desc.Points = net.Points;
			desc.InverseMasses.assign(net.Points.size(), 1.0f / KnotMass);

			for (const int knot : net.Pinned)
			{
				desc.InverseMasses.at(static_cast<std::size_t>(knot)) = 0.0f;
			}

			for (std::size_t i = 0; i < net.Lengths.size(); ++i)
			{
				desc.Links.push_back({ static_cast<std::uint32_t>(net.From[i]), static_cast<std::uint32_t>(net.To[i]), net.Lengths[i], 1.0f, 0.0f });
			}

			// The mesh and the frames are bound to the net as it is cut; then it hangs.
			result->Sheet = Engine::ClothSheet(std::move(desc));
			result->Cords = Engine::ClothMesh::MakeCords(result->Sheet, net.Radii, 4);
			result->Pose = Engine::ClothPose(result->Sheet);

			for (std::size_t i = 0; i < net.Hanging.size(); ++i)
			{
				result->Sheet.SetPosition(static_cast<std::uint32_t>(i), net.Hanging[i]);
			}

			result->Sheet.KeepAsRest();
			auto& settings = result->Sheet.Settings;
			settings.Step = 1.0f / 240.0f;
			settings.Iterations = 6;
			settings.Reach = 0.0f; // The ball goes where the match says; the strings give.
			settings.Damping = 0.9f;
			settings.AirDrag = 1.6f;
			settings.SleepDistance = 0.003f;
			return result;
		}

		std::shared_ptr<const Built> Get(const Pitch& pitch)
		{
			std::scoped_lock lock(builtMutex);

			if (!built || built->Size != SizeOf(pitch))
			{
				built = Read(pitch);
			}

			return built;
		}

		bool Lying(Action doing)
		{
			return doing == Action::KnockDown || doing == Action::SlideTackle || doing == Action::KeeperDive || doing == Action::KeeperBeaten ||
				doing == Action::KeeperSmother;
		}

	} // namespace

	bool NetAsset::IsWhole() const
	{
		const int knots = static_cast<int>(Points.size());
		const auto known = [knots](int knot) { return knot >= 0 && knot < knots; };
		return knots > 0 && Hanging.size() == Points.size() && !Lengths.empty() && From.size() == Lengths.size() && To.size() == Lengths.size() && Radii.size() == Lengths.size() && std::ranges::all_of(Pinned, known) &&
			std::ranges::all_of(From, known) && std::ranges::all_of(To, known);
	}

	void RegisterNetType(Engine::TypeRegistry& types)
	{
		types.Asset<NetAsset>("Goal Net", { .Category = "Strikers", .Tooltip = "The strings of a goal, from the middle of its line: x away from the pitch, y up. Knots, and the cords between them.", .File = ".swimnet" })
			.Field("Points", &NetAsset::Points, { .Tooltip = "The knots as the net is cut." })
			.Field("Hanging", &NetAsset::Hanging, { .Tooltip = "The knots when it hangs still." })
			.Field("Pinned", &NetAsset::Pinned, { .Tooltip = "The knots tied to the goal or the ground." })
			.Field("From", &NetAsset::From, { .Tooltip = "The knot each cord starts from," })
			.Field("To", &NetAsset::To, { .Tooltip = "where it ends," })
			.Field("Lengths", &NetAsset::Lengths, { .Tooltip = "how long it is," })
			.Field("Radii", &NetAsset::Radii, { .Tooltip = "and how thick." });
	}

	std::string GoalNets::FileOf(const Pitch& pitch)
	{
		constexpr std::array<const char*, GoalSizeCount> Names{ "Small", "Street", "Large", "Full" };
		int nearest = 0;
		float off = 1.0e9f;

		for (int i = 0; i < GoalSizeCount; ++i)
		{
			MatchRules rules;
			rules.Goals = static_cast<GoalSize>(i);

			if (const float far = std::abs(MakePitch(rules).GoalHalfWidth - pitch.GoalHalfWidth); far < off)
			{
				nearest = i;
				off = far;
			}
		}

		return std::string("Models/Goal Nets/") + Names[static_cast<std::size_t>(nearest)] + ".swimnet";
	}

	void GoalNets::Prepare(const Pitch& pitch)
	{
		Get(pitch);
	}

	void GoalNets::Spawn(Engine::Scene& scene, const Pitch& pitch)
	{
		Destroy(scene);
		const auto source = Get(pitch);
		field = pitch;
		pose = source->Pose;
		hasBefore = false;
		spawned = true;
		time = 0.0f;
		auto* render = scene.GetRenderServices();
		const bool drawn = render && render->HasRenderer() && render->Bridge;
		std::uint32_t material = 0;

		if (drawn)
		{
			render->Bridge->RegisterSkinnedMesh(source->Name, source->Cords);
			material = scene.GetContent()->GetMaterial(CordMaterial);
		}

		for (int i = 0; i < 2; ++i)
		{
			auto& net = nets[std::size_t(i)];
			net.Sheet = source->Sheet;
			net.Side = i == 0 ? 1.0f : -1.0f;
			net.Line = { net.Side * pitch.HalfLength, 0.0f, 0.0f };
			net.Width = 0.0f;
			net.Entity = scene.CreateEntity(i == 0 ? "Goal net +x" : "Goal net -x");
			scene.AddComponent<Engine::Transform>(net.Entity,
				Engine::Transform(net.Line, glm::vec3(1.0f), glm::angleAxis(i == 0 ? 0.0f : 3.14159265f, glm::vec3(0, 1, 0))));

			if (drawn)
			{
				Engine::SkinnedMeshRenderer skin;
				skin.Mesh = source->Name;
				skin.MaterialSet = material;
				scene.AddComponent<Engine::SkinnedMeshRenderer>(net.Entity, std::move(skin));
				Draw(scene, net);
			}
		}
	}

	void GoalNets::Destroy(Engine::Scene& scene)
	{
		for (auto& net : nets)
		{
			if (spawned && net.Entity != entt::null && scene.GetRegistry().valid(net.Entity))
			{
				scene.DestroyEntity(net.Entity);
			}

			net = {};
		}

		spawned = false;
		pull = 0.0f;
	}

	glm::vec3 GoalNets::ToNet(const Net& net, const glm::vec3& world) const
	{
		return { (world.x - net.Line.x) * net.Side, world.y, world.z * net.Side };
	}

	bool GoalNets::Inside(const glm::vec3& ball) const
	{
		return ball.x > 0.0f && ball.x < field.GoalDepth + 1.0f && std::abs(ball.z) < field.GoalHalfWidth + 0.5f && ball.y < field.GoalHeight + 0.5f;
	}

	glm::vec3 GoalNets::Outward(const glm::vec3& ball) const
	{
		// From a line across the mouth, low down: towards the back, the roof or the side.
		const glm::vec3 from{ -0.3f, std::min(ball.y, 0.6f), ball.z * 0.6f };
		return glm::normalize(ball - from);
	}

	void GoalNets::Draw(Engine::Scene& scene, Net& net)
	{
		auto* skin = scene.GetRegistry().valid(net.Entity) ? scene.GetRegistry().try_get<Engine::SkinnedMeshRenderer>(net.Entity) : nullptr;

		if (!skin)
		{
			return;
		}

		// A cord is four millimetres and a pixel in the broadcast picture two to three centimetres:
		// drawn as it is, it would break up into dots. Never thinner than a good part of one.
		float width = 1.0f;

		if (const auto* cameras = scene.GetCameraSystem())
		{
			const auto& camera = cameras->GetCamera();
			const auto* services = scene.GetRenderServices();
			const float lines = services && services->Stats && services->Stats->RenderSize[1] > 0 ? float(services->Stats->RenderSize[1]) : 1080.0f;
			const glm::vec3 middle = net.Line + glm::vec3(net.Side * field.GoalDepth * 0.5f, field.GoalHeight * 0.5f, 0.0f);
			const float away = std::max(glm::length(camera.GetPosition() - middle) - 1.0f, 0.5f);
			const float pixel = 2.0f * std::tan(glm::radians(camera.GetFieldOfView()) * 0.5f) * away / lines;
			// In steps of a few percent, so a drifting camera does not pose the net every frame.
			width = std::exp2(std::round(std::log2(std::clamp(0.8f * pixel / (CordRadius * 2.0f), 1.0f, 8.0f)) * 16.0f) / 16.0f);
		}

		if (net.Drawn == net.Sheet.GetRevision() && net.Width == width && !skin->Palette.empty())
		{
			return;
		}

		net.Drawn = net.Sheet.GetRevision();
		net.Width = width;
		pose.Compute(net.Sheet, skin->Palette, width);
		++skin->PoseRevision;
	}

	void GoalNets::Update(Engine::Scene& scene, const MatchSnapshot& snapshot, float dt, bool cut)
	{
		pull = 0.0f;

		if (!spawned)
		{
			return;
		}

		const bool moving = dt > 1.0e-5f && std::isfinite(dt);

		if (cut)
		{
			hasBefore = false;

			for (auto& net : nets)
			{
				net.Sheet.Reset();
				const glm::vec3 there = ToNet(net, snapshot.Ball.Position);

				net.Holds = Inside(there);

				if (net.Holds)
				{
					// Already in: carried there from the mouth, so the net lies round it.
					Engine::ClothSphere ball;
					ball.Radius = snapshot.Ball.Radius + CordRadius;
					ball.Grip = 0.95f;
					ball.Position = { 0.1f, there.y, there.z * 0.8f };
					ball.Velocity = (there - ball.Position) * 10.0f;
					ball.Side = Outward(there);

					for (int i = 0; i < 6; ++i)
					{
						net.Sheet.Update(1.0f / 60.0f, { std::span(&ball, 1), {}, {}, {} });
					}
				}
			}
		}

		if (moving)
		{
			dt = std::min(dt, 0.1f);
			time += dt;
			const glm::vec3 wind = snapshot.Wind * 0.4f;
			const bool windy = glm::length(wind) > 0.15f;

			for (auto& net : nets)
			{
				// The ball from where it was to where it is, whatever stopped it on the way.
				Engine::ClothSphere ball;
				ball.Radius = snapshot.Ball.Radius + CordRadius;
				ball.Grip = 0.95f;
				const glm::vec3 to = ToNet(net, snapshot.Ball.Position);
				const glm::vec3 from = hasBefore ? ToNet(net, ballBefore) : to;
				const bool jumped = glm::length(to - from) > 6.0f; // Put somewhere else.
				ball.Position = jumped ? to : from;
				ball.Velocity = jumped ? glm::vec3(0.0f) : (to - from) / dt;

				if (jumped || !Inside(to))
				{
					net.Holds = false;
				}
				else if (from.x <= 0.0f)
				{
					net.Holds = true; // Through the mouth: there is no other way from there.
				}

				if (net.Holds)
				{
					ball.Side = Outward(to);
				}

				std::array<Engine::ClothCapsule, MaxPlayers> bodies;
				std::size_t count = 0;

				for (std::size_t i = 0; i < MaxPlayers; ++i)
				{
					const auto& player = snapshot.Players[i];

					if (!player.Active)
					{
						continue;
					}

					const glm::vec3 feet = ToNet(net, player.Position);

					if (feet.x < -1.0f || feet.x > field.GoalDepth + 1.0f || std::abs(feet.z) > field.GoalHalfWidth + 1.0f || feet.y > field.GoalHeight)
					{
						continue;
					}

					glm::vec3 step = hasBefore && playersThere[i] ? feet - ToNet(net, playersBefore[i]) : glm::vec3(0.0f);

					if (glm::length(step) > 1.5f)
					{
						step = glm::vec3(0.0f);
					}

					auto& body = bodies[count++];
					body.Radius = 0.27f;
					body.A = feet - step + glm::vec3(0.0f, 0.3f, 0.0f);
					body.B = feet - step + glm::vec3(0.0f, 1.45f, 0.0f);

					if (Lying(player.Doing))
					{
						const glm::vec2 way = HeadingVector(player.Heading) * net.Side;
						body.B = body.A + glm::vec3(way.x, 0.0f, way.y) * 1.1f;
					}

					body.VelocityA = body.VelocityB = step / dt;
				}

				if (windy)
				{
					net.Sheet.Wind = [wind = glm::vec3(wind.x * net.Side, wind.y, wind.z * net.Side), t = time](const glm::vec3& p)
					{
						const float gust = 0.55f + 0.3f * std::sin(t * 1.7f + p.z * 1.3f + p.x) + 0.15f * std::sin(t * 4.3f - p.z * 2.9f + p.y * 1.7f);
						return wind * gust;
					};
				}
				else
				{
					net.Sheet.Wind = nullptr;
				}

				const Engine::ClothPlane ground{ { 0.0f, 1.0f, 0.0f }, Floor };
				net.Sheet.Update(dt, { std::span(&ball, 1), std::span(bodies.data(), count), std::span(&ground, 1), {} });
				pull = std::max(pull, glm::length(ball.Impulse));
			}

			ballBefore = snapshot.Ball.Position;

			for (std::size_t i = 0; i < MaxPlayers; ++i)
			{
				playersBefore[i] = snapshot.Players[i].Position;
				playersThere[i] = snapshot.Players[i].Active;
			}

			hasBefore = true;
		}

		for (auto& net : nets)
		{
			Draw(scene, net);
		}
	}

} // namespace SuperStrikers

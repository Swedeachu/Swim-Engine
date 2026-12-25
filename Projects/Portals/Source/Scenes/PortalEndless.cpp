#include "Scenes/PortalEndless.h"

#include "Chambers/ChamberTypes.h"
#include "Scenes/PortalEndlessShared.h"
#include "Scenes/PortalSceneShared.h"

#include "Engine/Commands/CommandRegistry.h"
#include "Engine/Components/Light.h"
#include "Engine/Components/ParticleEmitter.h"
#include "Engine/Components/Transform.h"
#include "Engine/Input/InputSystem.h"
#include "Engine/Math/Hash.h"
#include "Engine/Math/VectorMath.h"
#include "Engine/Runtime/Spawning.h"
#include "Engine/Systems/Camera/CameraSystem.h"
#include "Engine/Systems/Renderer/Runtime/FrameRenderer.h"
#include "Engine/Systems/Renderer/Runtime/RenderServices.h"
#include "Engine/Systems/SceneFile/SceneDocument.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <iostream>
#include <utility>

namespace Portals
{

	using namespace PortalEndlessDetail;
	using namespace PortalSceneDetail;

	namespace
	{

		constexpr float Gravity = 9.81f;
		constexpr float UpdraftSpeed = 5.5f;
		constexpr float FlapAngle = 0.75f; // Of a launch pad, radians.
		constexpr float DoorReach = 7.0f;
		constexpr float LightReach = 18.0f;
		constexpr std::size_t PartsPerStep = 8;
		constexpr std::uint32_t MostMisfits = 3; // Then the one in the way goes after all.
		constexpr std::uint32_t MaxDifficulty = 6;
		constexpr float PlateMass = 20.0f;
		constexpr float PlayerPlate = 0.9f;

		constexpr float BeamLength = 90.0f;
		constexpr std::size_t MaxRuns = 5; // Through up to four rifts.
		constexpr float StreamSpeed = 7.5f;
		constexpr float ThingPull = 2.5f; // To the middle of a stream, for each metre.
		constexpr float GelPull = 5.0f;
		constexpr float ReceiverReach = 1.6f;
		constexpr float ReceiverGrace = 1.0f; // Something may pass through the ray.
		constexpr float RayPush = 17.0f;
		constexpr float WaterDip = 0.2f; // How deep something is in before it counts.
		constexpr float PoolSeconds = 4.0f;

		// A dispenser, in seconds since it started.
		constexpr float HatchOpen = 0.35f;
		constexpr float CubeDrops = 0.28f;
		constexpr float HatchCloses = 0.85f;
		constexpr float HatchClosed = 1.15f;
		constexpr float FeedStarts = 1.15f;
		constexpr float FeedEnds = 1.75f;

		float Flat(const glm::vec3& a, const glm::vec3& b)
		{
			return glm::length(glm::vec2(a.x - b.x, a.z - b.z));
		}

		// How fast an updraft carries something at this height: it settles at the top.
		float UpdraftAt(float y, float top)
		{
			return UpdraftSpeed * std::clamp((top - y) * 0.5f, 0.0f, 1.0f);
		}

		using Engine::ToArray;

		Arena Make(std::uint32_t seed, std::uint32_t difficulty, const std::deque<Arena::Traits>& last, const std::atomic<bool>* cancel)
		{
			Arena arena;

			for (std::uint32_t i = 0; arena.Cells.empty() && !(cancel && *cancel); ++i)
			{
				arena = MakeArena(i == 0 ? seed : Engine::PcgHash(seed, i), i == 0 ? difficulty : 0u, last, nullptr, cancel);
			}

			return arena;
		}

	} // namespace

	// --- Chambers come and go ---

	bool PortalEndless::IsInside(const Chamber& chamber, const glm::vec3& position)
	{
		return chamber.Bounds.Contains(position) && ToLocal(chamber, position).z > Margin + 0.5f + Engine::PortalCharacter::Radius;
	}

	PortalEndless::Chamber* PortalEndless::FindChamber(const glm::vec3& position)
	{
		for (auto& [index, chamber] : chambers)
		{
			if (IsInside(chamber, position))
			{
				return &chamber;
			}
		}

		return nullptr;
	}

	glm::vec3 PortalEndless::GetSpawn() const
	{
		const Chamber* here = nullptr;

		for (const auto& [index, chamber] : chambers)
		{
			if (index == current || IsInside(chamber, player->GetCenter()))
			{
				here = &chamber;

				if (IsInside(chamber, player->GetCenter()))
				{
					break;
				}
			}
		}

		return here ? At(*here, FromArena(*here, here->Plan.Middle(here->Plan.Entry.Cell))) : glm::vec3(0.0f);
	}

	float PortalEndless::GetSpawnYaw() const
	{
		for (const auto& [index, chamber] : chambers)
		{
			if (IsInside(chamber, player->GetCenter()))
			{
				return YawOf(Along(chamber, { 0.0f, 0.0f, 1.0f }));
			}
		}

		const auto found = chambers.find(current);
		return found != chambers.end() ? YawOf(Along(found->second, { 0.0f, 0.0f, 1.0f })) : 0.0f;
	}

	void PortalEndless::StopMaking()
	{
		making.Stop();
		makingIndex = -1;
	}

	void PortalEndless::MakeNext(int index)
	{
		if (making.IsActive() && makingIndex == index)
		{
			return;
		}

		StopMaking();
		makingIndex = index;
		const std::uint32_t own = Engine::PcgHash(Engine::PcgHash(seed, static_cast<std::uint32_t>(index)), misfits);
		const std::uint32_t difficulty = std::min(firstDifficulty + static_cast<std::uint32_t>(index), MaxDifficulty);
		making.Start("Next chamber",
			[own, difficulty, pocket = IsPocket(index), last = history, lastPockets = pockets](const std::atomic<bool>& cancelled)
			{
				Arena arena = pocket ? MakePocket(own, lastPockets, last, &cancelled) : Arena{};
				return arena.Cells.empty() ? Make(own, difficulty, last, &cancelled) : arena;
			});
	}

	bool PortalEndless::AddChamber(Arena&& plan, int index, bool force)
	{
		Chamber& chamber = chambers[index];
		chamber.Index = index;
		chamber.Random.seed(Engine::PcgHash(seed ^ 0x5bd1e995u, static_cast<std::uint32_t>(index)));
		chamber.Plan = std::move(plan);

		if (!PutInPlace(chamber, force))
		{
			chambers.erase(index);
			return false;
		}

		if (chamber.Plan.Idea == Arena::Puzzle::None)
		{
			history.push_back(chamber.Plan.Like);

			if (history.size() > 5)
			{
				history.pop_front();
			}
		}
		else
		{
			pockets.push_back(chamber.Plan.Idea);

			if (pockets.size() > 4)
			{
				pockets.pop_front();
			}
		}

		BuildChamber(chamber);
		return true;
	}

	void PortalEndless::BuildSome(Chamber& chamber, std::size_t count)
	{
		for (; count > 0 && !chamber.Waiting.empty(); --count)
		{
			const Part part = chamber.Waiting.back();
			const auto material = chamber.WaitingMaterials.back();
			chamber.Waiting.pop_back();
			chamber.WaitingMaterials.pop_back();
			std::uint32_t surface = Engine::PortalSystem::None;
			const entt::entity entity = AddPart(part, &surface, material ? &*material : nullptr);

			if (surface != Engine::PortalSystem::None)
			{
				chamber.Surfaces.push_back(surface);
			}

			if (entity != entt::null)
			{
				chamber.Entities.push_back(entity);
				chamber.Meshes.push_back(GetPartMeshName(part));
				++partMeshes[chamber.Meshes.back()];
			}
		}

		if (chamber.Waiting.empty() && !chamber.Ready)
		{
			for (const auto& finish : chamber.Finishing)
			{
				finish();
			}

			chamber.Finishing.clear();
			chamber.Ready = true;
		}
	}

	void PortalEndless::RemoveChamber(int index)
	{
		const auto found = chambers.find(index);

		if (found == chambers.end())
		{
			return;
		}

		Chamber& chamber = found->second;

		// It takes what is in it, or belongs there, along.
		for (std::size_t i = props.size(); i-- > 0;)
		{
			const auto* transform = GetRegistry().try_get<Engine::Transform>(props[i].Entity);
			const bool isHere = transform && chamber.Bounds.Contains(transform->GetPosition());

			if (props[i].Entity == player->GetHeld())
			{
				props[i].Home = chamber.Bounds.Contains(props[i].Home) ? GetSpawn() + glm::vec3(0.0f, 1.0f, 0.0f) : props[i].Home;
			}
			else if (isHere || chamber.Bounds.Contains(props[i].Home))
			{
				RemoveProp(i);
			}
		}

		for (Beam& beam : chamber.Beams)
		{
			ClearBridge(beam);
		}

		if (auto* world = GetPhysicsWorld())
		{
			for (const Vent& one : chamber.Vents)
			{
				for (const auto body : one.Bodies)
				{
					world->DestroyBody(body);
				}

				for (const auto shape : one.Shapes)
				{
					world->DestroyShape(shape);
				}
			}
		}

		for (const std::uint32_t surface : chamber.Surfaces)
		{
			portals->RemoveSurface(surface);
		}

		for (const std::uint32_t keepOut : chamber.KeepOuts)
		{
			portals->RemoveKeepOut(keepOut);
		}

		for (const entt::entity entity : chamber.Entities)
		{
			if (IsValid(entity))
			{
				DestroyEntity(entity);
			}
		}

		for (const std::string& name : chamber.Meshes)
		{
			if (const auto uses = partMeshes.find(name); uses != partMeshes.end() && --uses->second == 0)
			{
				GetRenderServices()->Meshes->Unregister(name);
				partMeshes.erase(uses);
			}
		}

		chambers.erase(found);
	}

	void PortalEndless::StartOver()
	{
		StopMaking();
		CloseRifts();
		gel->Clear();
		bolts.clear();

		while (!chambers.empty())
		{
			RemoveChamber(chambers.begin()->first);
		}

		while (!props.empty())
		{
			RemoveProp(props.size() - 1);
		}

		seed = firstSeed ? *firstSeed : std::random_device{}();
		firstSeed.reset();
		current = 0;
		solved = 0;
		misfits = 0;
		history.clear();
		pockets.clear();
		moodSet = false;
		auto& loader = GetLoader();
		const auto first = std::make_shared<Arena>();
		loader.AddTask(
			"Designing the first chamber",
			[first, own = Engine::PcgHash(seed, 0u), difficulty = std::min(firstDifficulty, MaxDifficulty), pocket = IsPocket(0)](
				const std::atomic<bool>& cancelled)
			{
				*first = pocket ? MakePocket(own, {}, {}, &cancelled) : Arena{};

				if (first->Cells.empty())
				{
					*first = Make(own, difficulty, {}, &cancelled);
				}
			},
			3.0f);
		loader.AddCall("Laying it out",
			[this, first]
			{
				AddChamber(std::move(*first), 0, true);
			});
		loader.AddStep(
			"Putting up the walls",
			[this, total = std::size_t(0)]() mutable
			{
				Chamber& chamber = chambers[0];
				total = std::max(total, chamber.Waiting.size());
				BuildSome(chamber, PartsPerStep);
				return chamber.Ready ? 1.0f : 1.0f - float(chamber.Waiting.size()) / float(total + 1);
			},
			2.0f);
	}

	void PortalEndless::LoadWorld()
	{
		chambers.clear();
		partMeshes.clear();
		worldTime = 0.0f;
		poolsAt = 0.0f;
		sizzleAt = 0.0f;
		fieldAt = 0.0f;
		rebuild = false;
		bolts.clear();
		gel->CarryAt = [this](const glm::vec3& position) -> std::optional<glm::vec3>
		{
			const auto stream = FindStream(position);

			if (!stream)
			{
				return std::nullopt;
			}

			// All the way to what ends it, spread out around its middle.
			const float spread = 0.45f / std::max(glm::length(stream->ToMiddle), 0.45f);
			return stream->Axis * StreamSpeed + stream->ToMiddle * (GelPull * (1.0f - spread));
		};
		gel->Destroys = [this](const glm::vec3& from, const glm::vec3& to)
		{
			const float distance = glm::distance(from, to);
			return distance > 1.0e-4f && BlockShot(from, (to - from) / distance, distance).has_value();
		};
		firstDifficulty = 0;
		pocketFirst = false;

		if (const auto document = GetPlayedScene(GetProjectFiles().get(), "Endless Chambers", "Scenes/Endless.swimscene"); document && GetServices().Types)
		{
			for (const Engine::EntityRecord& record : document->GetEntities())
			{
				if (const auto* found = record.Find("Endless Chambers"))
				{
					EndlessChambers wanted;
					GetServices().Types->Find("Endless Chambers")->Write(&wanted, found->Fields);
					firstDifficulty = wanted.Difficulty;
					pocketFirst = wanted.SmallFirst;
					firstSeed = wanted.Seed != 0 ? std::optional(wanted.Seed) : std::nullopt;
				}
			}
		}

		if (HasRenderer() && !effects)
		{
			auto& renderer = *GetRenderServices()->Renderer;
			Engine::VfxDirector::Targets targets;
			targets.Particles = &renderer.GetParticles();
			targets.Lights = &renderer.GetLights();
			effects = std::make_unique<Engine::VfxDirector>(std::move(targets));
		}

		StartOver();

		namespace AudioBus = Engine::AudioBus;
		updraftLoop = sounds.AddLoop("updraft_loop", AudioBus::World, 0.0f, Parked, 22.0f);
		bridgeLoop = sounds.AddLoop("bridge_loop", AudioBus::World, 0.0f, Parked, 18.0f);
		streamLoop = sounds.AddLoop("stream_loop", AudioBus::World, 0.0f, Parked, 20.0f);
		rayLoop = sounds.AddLoop("ray_loop", AudioBus::World, 0.0f, Parked, 12.0f);
		fieldLoop = sounds.AddLoop("field_loop", AudioBus::World, 0.0f, Parked, 12.0f);
		hazardLoop = sounds.AddLoop("hazard_loop", AudioBus::World, 0.0f, Parked, 30.0f);
		gelLoop = sounds.AddLoop("gel_loop", AudioBus::World, 0.0f, Parked, 20.0f);
		platformLoop = sounds.AddLoop("platform_loop", AudioBus::World, 0.0f, Parked, 18.0f);
		ventLoop = sounds.AddLoop("vent_loop", AudioBus::World, 0.0f, Parked, 20.0f);

		// For scripted runs: lab.chamber [seed] [difficulty] [anything: with a small one]
		// starts over, lab.solve is M, and
		// lab.spot says what is here and what it was made from; with <n> [pitch] it stands on
		// the nth ground and looks at the middle first.
		// lab.look <what> [distance] [anything: without flying] looks at the first of its kind,
		// lab.gel <kind> sprays some, and lab.check holds the plan against what was built.
		if (auto* commands = GetServices().Commands)
		{
			commands->Register("lab.chamber",
				[this](const std::vector<std::string>& arguments)
				{
					const auto number = [&](std::size_t index)
					{
						return static_cast<std::uint32_t>(std::strtoul(arguments[index].c_str(), nullptr, 10));
					};
					firstSeed = arguments.empty() ? std::nullopt : std::optional(number(0));
					firstDifficulty = arguments.size() > 1 ? std::min(number(1), MaxDifficulty) : 0u;
					pocketFirst = arguments.size() > 2;
					rebuild = true;
				});
			commands->Register("lab.spot",
				[this](const std::vector<std::string>& arguments)
				{
					const auto found = chambers.find(current);

					if (found == chambers.end() || found->second.Plan.Regions.empty())
					{
						return;
					}

					const Chamber& chamber = found->second;
					const Arena& arena = chamber.Plan;

					if (!arguments.empty())
					{
						const std::size_t index = std::strtoul(arguments[0].c_str(), nullptr, 10) % arena.Regions.size();
						const auto& cells = arena.Regions[index].Cells;
						const glm::vec3 feet = At(chamber, FromArena(chamber, arena.Middle(cells[cells.size() / 2])));
						player->Spawn(feet, YawOf((chamber.Bounds.Min + chamber.Bounds.Max) * 0.5f - feet));
						player->Look(0.0f, arguments.size() > 1 ? std::strtof(arguments[1].c_str(), nullptr) : 0.0f);
					}

					const glm::vec3 feet = player->GetFeet();
					std::cout << "[Chambers] seed " << seed << " from difficulty " << firstDifficulty << (pocketFirst ? " (small first)" : "")
							  << ", chamber " << chamber.Index << ": "
							  << (arena.Idea == Arena::Puzzle::None ? Portals::GetName(arena.Form) : Portals::GetName(arena.Idea)) << ' '
							  << Portals::GetName(arena.Style) << ", "
							  << arena.Width * 4 << " x " << arena.Depth * 4 << " m, " << arena.Regions.size() << " grounds, "
							  << chamber.Entities.size() << " entities, " << chamber.Lights.size() << " lights, jobs";

					for (const Arena::Job& job : arena.Jobs)
					{
						std::cout << ' ' << Portals::GetName(job.Kind);
					}

					std::cout << "; ready " << chamber.Ready << ", doors";

					for (const Door& door : chamber.Doors)
					{
						std::cout << ' ' << door.Open;
					}

					std::cout << ", at " << feet.x << ' ' << feet.y << ' ' << feet.z << std::endl;
				});
			// What: ray, button, door (the way out), stream, bridge, vent, outlet, sentry, gel or water. Flies there and looks at it.
			// Or how the name of something in the chamber begins: Plate, Basket, Pad, Platform, Walkway, Lamp.
			// "next" lists what is loaded and goes to the next chamber once it is ready.
			commands->Register("lab.look",
				[this](const std::vector<std::string>& arguments)
				{
					const auto found = chambers.find(current);

					if (found == chambers.end() || arguments.empty())
					{
						return;
					}

					const std::string& what = arguments[0];

					if (what == "next")
					{
						const auto next = chambers.find(current + 1);
						std::cout << "[Chambers] next: " << (next == chambers.end() ? "none yet" : next->second.Ready ? "ready" : "being built");

						for (const auto& [index, chamber] : chambers)
						{
							std::cout << ", " << index << (HasRift(chamber) ? " (rift)" : "");
						}

						std::cout << std::endl;

						if (next != chambers.end() && next->second.Ready)
						{
							const Chamber& other = next->second;
							player->Spawn(At(other, FromArena(other, other.Plan.Middle(other.Plan.Entry.Cell))), YawOf(Along(other, { 0.0f, 0.0f, 1.0f })));
						}

						return;
					}

					const Chamber& chamber = found->second;
					std::optional<std::pair<glm::vec3, glm::vec3>> place; // And which way it faces.

					for (const Beam& beam : chamber.Beams)
					{
						if (!place && ((what == "stream" && beam.Kind == BeamKind::Stream) || (what == "bridge" && beam.Kind == BeamKind::Bridge)))
						{
							place = { beam.Position, beam.Direction };
						}
					}

					if (what == "ray")
					{
						for (const Beam& beam : chamber.Beams)
						{
							place = !place && beam.Kind == BeamKind::Ray ? std::optional(std::pair(beam.Position, beam.Direction)) : place;
						}
					}
					else if (what == "button")
					{
						// At the round top of a dispenser's.
						for (const Button& button : chamber.Buttons)
						{
							if (!place && button.Dispenser != None)
							{
								const glm::vec3 facing(0.0f, 0.0f, 1.0f);
								place = { GetRegistry().get<Engine::Transform>(button.Cap).GetPosition() - facing * 0.8f, facing };
							}
						}
					}
					else if (what == "door")
					{
						const Arena::Door& exit = chamber.Plan.Exit;
						const glm::vec3 out = Arena::Along(exit.Way);
						place = { At(chamber, FromArena(chamber, chamber.Plan.Middle(exit.Cell) + out * 2.0f + glm::vec3(0.0f, 2.4f, 0.0f))),
							Along(chamber, -out) };
					}
					else if (what == "vent" && !chamber.Vents.empty())
					{
						place = { chamber.Vents[0].Mouth, chamber.Vents[0].Normal };
					}
					else if (what == "outlet" && !chamber.Vents.empty())
					{
						place = { chamber.Vents[0].Out, chamber.Vents[0].OutNormal };
					}
					else if (what == "sentry" && !chamber.Sentries.empty() && IsValid(chamber.Sentries[0].Entity))
					{
						const auto& transform = GetRegistry().get<Engine::Transform>(chamber.Sentries[0].Entity);
						place = { transform.GetPosition(), transform.GetRotation() * glm::vec3(0.0f, 0.0f, 1.0f) };
					}
					else if (what == "gel" && !chamber.GelSources.empty())
					{
						place = { chamber.GelSources[0].Position - glm::vec3(0.0f, 4.0f, 0.0f), glm::vec3(1.0f, 0.0f, 0.0f) };
					}
					else if (what == "water")
					{
						for (std::size_t i = 0; i < chamber.Plan.Cells.size() && !place; ++i)
						{
							const glm::ivec2 c(int(i) % chamber.Plan.Width, int(i) / chamber.Plan.Width);

							if (chamber.Plan.IsOpen(c) && chamber.Plan.At(c).Water && i > chamber.Plan.Cells.size() / 3)
							{
								place = { At(chamber, FromArena(chamber, chamber.Plan.Middle(c))), glm::vec3(0.0f, 0.0f, 1.0f) };
							}
						}
					}

					for (std::size_t i = 0; i < chamber.Entities.size() && !place; ++i)
					{
						const auto* transform = GetRegistry().try_get<Engine::Transform>(chamber.Entities[i]);

						if (transform && transform->GetPosition().y > Parked.y * 0.5f && GetEntityName(chamber.Entities[i]).starts_with(what))
						{
							const glm::vec3 out = transform->GetRotation() * glm::vec3(0.0f, 1.0f, 0.0f);
							place = { transform->GetPosition(), std::abs(out.y) < 0.5f ? out : glm::vec3(0.0f, 0.0f, 1.0f) };
						}
					}

					std::cout << "[Chambers] look " << what << (place ? "" : ": none here") << std::endl;

					if (!place)
					{
						return;
					}

					const glm::vec3 side(place->second.z, 0.0f, -place->second.x);
					const float back = arguments.size() > 1 ? std::strtof(arguments[1].c_str(), nullptr) : 5.0f;
					const glm::vec3 target = place->first + place->second * 0.6f;
					glm::vec3 eye = target + place->second * back + glm::vec3(0.0f, 0.5f, 0.0f);

					for (const glm::vec2& offset : { glm::vec2(0.5f, 0.15f), glm::vec2(-0.5f, 0.15f), glm::vec2(0.25f, 0.3f), glm::vec2(-0.25f, 0.3f) })
					{
						const glm::vec3 way = place->second * back + side * (back * offset.x) + glm::vec3(0.0f, back * offset.y + 0.3f, 0.0f);

						if (!portals->Raycast(target, way, glm::length(way) + 0.3f, { PortalLayers::World, PortalLayers::World }))
						{
							eye = target + way;
							break;
						}
					}

					const glm::vec3 to = place->first + place->second * 0.8f - eye;
					player->Spawn(eye - glm::vec3(0.0f, 1.6f, 0.0f), YawOf(to));
					player->Look(0.0f, glm::degrees(std::atan2(to.y, glm::length(glm::vec2(to.x, to.z)))));
					
					if (player->IsFlying() != (arguments.size() < 3))
					{
						player->ToggleFlight();
					}

					if (auto* cameras = GetCameraSystem())
					{
						cameras->RequestCameraCut();
					}
				});
			commands->Register("lab.gel",
				[this](const std::vector<std::string>& arguments)
				{
					const int kind = arguments.empty() ? 1 : std::clamp(std::atoi(arguments[0].c_str()), 1, 3);
					const glm::vec3 ahead = player->GetEyeRotation() * glm::vec3(0.0f, 0.0f, -1.0f);
					gel->Spray(player->GetEye() + ahead * 0.6f, ahead * 12.0f, static_cast<Engine::GelKind>(kind), 0.2f);
				});
			// Puts a cube, or with "sentry" the first one, 2.5 m ahead. With "ray" that one is
			// put into the first ray.
			commands->Register("lab.drop",
				[this](const std::vector<std::string>& arguments)
				{
					glm::vec3 place = player->GetEye() + player->GetEyeRotation() * glm::vec3(0.0f, 0.0f, -2.5f);
					const auto found = chambers.find(current);

					if (arguments.empty())
					{
						AddCube(place);
					}
					else if (found != chambers.end() && !found->second.Sentries.empty() && IsValid(found->second.Sentries[0].Entity))
					{
						const auto& beams = found->second.Beams;
						const auto ray = std::find_if(beams.begin(), beams.end(),
							[](const Beam& beam)
							{
								return beam.Kind == BeamKind::Ray;
							});

						if (arguments[0] == "ray" && ray != beams.end())
						{
							place = ray->Position + ray->Direction * 2.0f - glm::vec3(0.0f, 0.5f, 0.0f);
						}

						const auto& rigidbody = GetRegistry().get<Engine::Rigidbody>(found->second.Sentries[0].Entity);
						GetPhysicsWorld()->SetBodyPose(rigidbody.body, { place, glm::quat(1.0f, 0.0f, 0.0f, 0.0f) });
					}
				});
			commands->Register("lab.check",
				[this](const std::vector<std::string>&)
				{
					CheckChamber();
				});
			commands->Register("lab.solve",
				[this](const std::vector<std::string>&)
				{
					SolveChamber();
				});
		}
	}

	void PortalEndless::LeaveWorld()
	{
		if (auto* commands = GetServices().Commands)
		{
			commands->Unregister("lab.chamber");
			commands->Unregister("lab.solve");
			commands->Unregister("lab.spot");
			commands->Unregister("lab.look");
			commands->Unregister("lab.check");
			commands->Unregister("lab.gel");
			commands->Unregister("lab.drop");
		}

		StopMaking();

		while (!chambers.empty())
		{
			RemoveChamber(chambers.begin()->first);
		}

		effects.reset();

		if (auto* world = GetPhysicsWorld(); world && world->IsMaterialValid(bridgeMaterial))
		{
			world->DestroyMaterial(bridgeMaterial);
		}

		bridgeMaterial = {};
	}

	bool PortalEndless::HasRift(const Chamber& chamber) const
	{
		const auto rifts = portals->GetPortals();
		return std::any_of(rifts.begin(), rifts.end(),
			[&](const Engine::Portal& rift)
			{
				return rift.Placed && chamber.Bounds.Contains(rift.Position + rift.Normal() * 0.5f);
			});
	}

	void PortalEndless::Stream()
	{
		if (rebuild)
		{
			rebuild = false;
			StartOver();
			GetLoader().AddCall("Stepping in",
				[this]
				{
					Respawn();
				});
			return;
		}

		const glm::vec3 center = player->GetCenter();
		const Chamber* here = FindChamber(center);

		if (const auto next = chambers.find(current + 1); next != chambers.end() && next->second.Ready && IsInside(next->second, center))
		{
			// The one before the last goes, and the next one's way in is at the end of this one.
			++current;
			misfits = 0;
		}
		else if (next == chambers.end())
		{
			MakeNext(current + 1);

			// It may take the place of the chamber before this one: not while that is in sight.
			const bool isShut = here && here->Index == current
				&& std::all_of(here->Doors.begin(), here->Doors.end(),
					[](const Door& door)
					{
						return door.Kind != DoorKind::Entry || door.Open <= 0.0f;
					});

			if (isShut && making.IsReady())
			{
				// Where it would take the place of one with a rift in it, another is made.
				if (!AddChamber(making.Take(), current + 1, misfits >= MostMisfits))
				{
					++misfits;
				}
			}
		}
		else if (!next->second.Ready)
		{
			BuildSome(next->second, PartsPerStep);
		}

		// Those before the last one stay for as long as there are rifts in them.
		std::vector<int> left;

		for (const auto& [other, chamber] : chambers)
		{
			if (other < current - 1 && &chamber != here && !HasRift(chamber))
			{
				left.push_back(other);
			}
		}

		for (const int other : left)
		{
			RemoveChamber(other);
		}

		// In one of those, with no way on and no rift out: it goes on from there.
		if (here && here->Index < current && !chambers.contains(here->Index + 1)
			&& std::none_of(chambers.begin(), chambers.end(),
				[&](const auto& entry)
				{
					return entry.first > here->Index && HasRift(entry.second);
				}))
		{
			StopMaking();
			current = here->Index;
			misfits = 0;

			while (chambers.rbegin()->first > current)
			{
				RemoveChamber(chambers.rbegin()->first);
			}
		}

		// Light where the player is, around the corner, and where a rift leads.
		const int index = here ? here->Index : current;

		for (auto& [other, chamber] : chambers)
		{
			bool lit = other == index;

			if (const auto first = chambers.find(std::min(other, index)); std::abs(other - index) == 1 && first != chambers.end())
			{
				lit = glm::distance(center, At(first->second, first->second.Exit)) < LightReach;
			}

			lit = lit || HasRift(chamber);

			for (const entt::entity entity : chamber.Lights)
			{
				auto& light = GetRegistry().get<Engine::Light>(entity);
				light.Enabled = lit;
				light.ShadowPriority = other == index ? 2.0f : 1.0f;
			}
		}
	}

	void PortalEndless::CheckChamber() const
	{
		const auto found = chambers.find(current);
		const auto* world = GetPhysicsWorld();

		if (found == chambers.end() || !world)
		{
			return;
		}

		const Chamber& chamber = found->second;
		const Arena& arena = chamber.Plan;
		constexpr float Off = 0.4f;
		int refused = 0;
		int moved = 0;
		std::vector<Engine::PortalSystem::Spot> openings;

		for (std::size_t i = 0; i < arena.Spots.size(); ++i)
		{
			const Arena::Spot& planned = arena.Spots[i];
			const glm::vec3 at = At(chamber, FromArena(chamber, planned.Position));
			const glm::vec3 normal = Along(chamber, planned.Normal);
			const auto hit = portals->Raycast(at + normal * Off, -normal, Off * 2.0f, { PortalLayers::World, PortalLayers::World });
			const glm::vec3 up = std::abs(normal.y) > 0.95f ? glm::vec3(0.0f, 0.0f, 1.0f) : glm::vec3(0.0f, 1.0f, 0.0f);
			const auto spot = hit ? portals->FindSpot(0, hit->Surface, hit->Hit.Position, hit->Hit.Normal, up) : std::nullopt;
			const float off = spot ? glm::distance(spot->Position, at) : 0.0f;
			refused += spot ? 0 : 1;
			moved += off > 0.6f ? 1 : 0;

			if (spot)
			{
				openings.push_back(*spot);
			}

			if (!spot || off > 0.6f)
			{
				std::cout << "[Chambers] spot " << i << " way " << planned.Way << " band " << planned.Band << " slant " << planned.Slant
						  << " cell " << planned.Cell.x << "," << planned.Cell.y << " normal y " << planned.Normal.y
						  << (!hit ? ": nothing there" : spot ? ": moves" : ": refused") << ", at " << at.x << " " << at.y << " " << at.z
						  << std::endl;
			}
		}

		// What is in the way of what goes through, right behind and in front of each opening.
		int obstructed = 0;

		for (std::size_t i = 0; i < openings.size(); ++i)
		{
			const auto& spot = openings[i];
			portals->PlaceAt(0, spot);
			portals->PlaceAt(1, openings[(i + openings.size() / 2) % openings.size()]);
			portals->FixedUpdate();

			for (const bool behind : { true, false })
			{
				Engine::ShapeDesc box;
				box.Box.HalfExtents = { 0.8f, 1.15f, 0.34f };
				std::array<Engine::OverlapHit, 4> hits;
				const glm::vec3 middle = spot.Position + spot.Rotation * glm::vec3(0.0f, 0.0f, behind ? -0.4f : 0.45f);
				const std::uint32_t solid = behind ? PortalLayers::World : PortalLayers::World | PortalLayers::Bridges; // Tubes too.
				const std::size_t count = world->Overlap(box, { middle, spot.Rotation }, hits, { PortalLayers::World, solid });
				obstructed += count > 0 ? 1 : 0;

				for (std::size_t k = 0; k < count; ++k)
				{
					Engine::PhysicsPose pose;
					world->GetBodyPose(hits[k].Body, pose);
					const auto* surface = portals->GetSurface(std::uint32_t(hits[k].UserData - 1));
					const glm::vec3 at = glm::conjugate(spot.Rotation) * (pose.Position - spot.Position);
					std::cout << "[Chambers] opening " << i << (behind ? " behind: " : " in front: ") << (surface ? "surface" : "body")
							  << " at " << at.x << " " << at.y << " " << at.z;

					if (surface)
					{
						std::cout << " half " << surface->HalfExtents.x << " " << surface->HalfExtents.y << " " << surface->HalfExtents.z;
					}

					std::cout << ", normal y " << (spot.Rotation * glm::vec3(0.0f, 0.0f, 1.0f)).y << ", at "
							  << spot.Position.x << " " << spot.Position.y << " " << spot.Position.z << std::endl;
				}
			}
		}

		for (const std::uint32_t i : { 0u, 1u })
		{
			portals->Close(i);
		}

		Engine::ShapeDesc ball;
		ball.Type = Engine::ShapeType::Sphere;
		ball.Sphere.Radius = 0.3f;
		int paths = 0;
		int blocked = 0;

		for (const Arena::Edge& edge : arena.Edges)
		{
			std::optional<glm::vec3> stopped;
			glm::vec3 by(0.0f);
			glm::vec3 facing(0.0f);

			// Not where it starts and lands.
			for (std::size_t i = 1; i + 2 < edge.Path.size() && !stopped; ++i)
			{
				for (const float height : { 0.5f, 1.3f })
				{
					const glm::vec3 from = At(chamber, FromArena(chamber, edge.Path[i])) + glm::vec3(0.0f, height, 0.0f);
					const glm::vec3 to = At(chamber, FromArena(chamber, edge.Path[i + 1])) + glm::vec3(0.0f, height, 0.0f);
					const float length = glm::distance(from, to);
					Engine::SweepHit hit;

					if (length > 0.01f && world->Sweep(ball, { from, glm::quat(1, 0, 0, 0) }, (to - from) / length, length, hit,
							{ PortalLayers::Props, PortalLayers::World | PortalLayers::Bridges }))
					{
						stopped = edge.Path[i];
						by = ToLocal(chamber, hit.Position) - chamber.Shift;
						facing = hit.Normal;
					}
				}
			}

			paths += edge.Path.size() > 3 ? 1 : 0;
			blocked += stopped ? 1 : 0;

			if (stopped)
			{
				std::cout << "[Chambers] " << Portals::GetName(edge.Kind) << " " << edge.From << " to " << edge.To << " blocked at "
						  << stopped->x << " " << stopped->y << " " << stopped->z << " by what is at " << by.x << " " << by.y << " " << by.z
						  << ", facing " << facing.x << " " << facing.y << " " << facing.z << std::endl;
			}
		}

		std::cout << "[Chambers] check: " << arena.Spots.size() << " spots, " << refused << " refused, " << moved << " moved, " << obstructed
				  << " obstructed; " << paths
				  << " flights, " << blocked << " blocked" << std::endl;
	}

	void PortalEndless::SolveChamber()
	{
		Chamber* chamber = FindChamber(player->GetCenter());

		if (!chamber)
		{
			const auto found = chambers.find(current);
			chamber = found != chambers.end() ? &found->second : nullptr;
		}

		if (!chamber)
		{
			sounds.Play("deny");
			return;
		}

		if (chamber->Helped)
		{
			const Arena::Door& exit = chamber->Plan.Exit;
			player->Spawn(At(*chamber, FromArena(*chamber, chamber->Plan.Middle(exit.Cell))), YawOf(Along(*chamber, Arena::Along(exit.Way))));
			sounds.Play("respawn");

			if (auto* cameras = GetCameraSystem())
			{
				cameras->RequestCameraCut();
			}

			return;
		}

		chamber->Helped = true;
		chamber->Solved = true;
		sounds.Play("solved");
	}

	void PortalEndless::HandleWorldInput(const Swim::Input::InputSystem& device)
	{
		if (device.IsKeyTriggered(Swim::Platform::KeyCode::M))
		{
			SolveChamber();
		}
	}

	// --- Devices ---

	void PortalEndless::RemovePropOf(entt::entity entity, bool dissolve)
	{
		const auto found = std::find_if(props.begin(), props.end(),
			[&](const Prop& prop)
			{
				return prop.Entity == entity;
			});

		if (found == props.end())
		{
			return;
		}

		const auto index = static_cast<std::size_t>(found - props.begin());

		if (dissolve)
		{
			Dissolve(index);
		}
		else
		{
			RemoveProp(index);
		}
	}

	void PortalEndless::UpdateSources(Chamber& chamber, const std::vector<Loose>& loose, float dt)
	{
		std::uint32_t signals = chamber.Pressed;

		for (Plate& plate : chamber.Plates)
		{
			const auto isOn = [&](const glm::vec3& bottom, float reach)
			{
				return std::max(std::abs(bottom.x - plate.Position.x), std::abs(bottom.z - plate.Position.z)) < reach &&
					bottom.y > plate.Position.y - 0.25f && bottom.y < plate.Position.y + 0.28f;
			};
			const bool pressed = (player->IsGrounded() && isOn(player->GetFeet(), PlayerPlate)) ||
				std::any_of(loose.begin(), loose.end(),
					[&](const Loose& thing)
					{
						return thing.Mass >= PlateMass && isOn(thing.Position - glm::vec3(0.0f, thing.Size, 0.0f), PlateHalf);
					});

			if (pressed != plate.Pressed)
			{
				plate.Pressed = pressed;
				sounds.PlayAt(pressed ? "plate_down" : "plate_up", plate.Position);
			}

			signals |= pressed ? 1u << plate.Source : 0u;
		}

		for (Receiver& receiver : chamber.Receivers)
		{
			receiver.SinceHit += dt;
			const bool lit = receiver.SinceHit < ReceiverGrace || (chamber.Pressed >> receiver.Source & 1u) != 0;

			if (lit != receiver.Lit)
			{
				receiver.Lit = lit;
				sounds.PlayAt(lit ? "receiver_on" : "receiver_off", receiver.Position);
			}

			// For good.
			chamber.Pressed |= lit ? 1u << receiver.Source : 0u;
		}

		signals |= chamber.Pressed;

		chamber.Signals = signals;
	}

	void PortalEndless::UpdateDoors(Chamber& chamber, float dt)
	{
		for (Door& door : chamber.Doors)
		{
			const glm::vec3 middle = door.Position + glm::vec3(0.0f, DoorHeight * 0.5f, 0.0f);
			const bool isNear = glm::distance(player->GetCenter(), middle) < DoorReach;
			bool open = false;

			switch (door.Kind)
			{
			case DoorKind::Entry:
				// Nothing is behind it once the last chamber is gone.
				open = isNear && chamber.Ready && (chamber.Index == 0 || chambers.contains(chamber.Index - 1));
				break;
			case DoorKind::Exit:
			{
				const auto next = chambers.find(chamber.Index + 1);
				const bool on = chamber.IsOn(door.Needs);
				open = (on || chamber.Index < current) && next != chambers.end() && next->second.Ready;

				if (on && !chamber.Solved)
				{
					chamber.Solved = true;
					++solved;
					sounds.Play("solved");
				}

				break;
			}
			}

			// It never closes on something.
			if (!open && door.Open > 0.0f)
			{
				const auto isBetween = [&](const glm::vec3& position, float size)
				{
					const glm::vec3 offset = position - middle;
					const float across = std::abs(glm::dot(offset, door.Across));
					const float through = glm::length(glm::vec2(offset.x, offset.z) - glm::vec2(door.Across.x, door.Across.z) * glm::dot(offset, door.Across));
					return across < DoorHalf + size && through < 0.3f + size && std::abs(offset.y) < DoorHeight * 0.5f + size;
				};
				open = isBetween(player->GetCenter(), Engine::PortalCharacter::Radius) ||
					std::any_of(props.begin(), props.end(),
						[&](const Prop& prop)
						{
							return isBetween(GetRegistry().get<Engine::Transform>(prop.Entity).GetPosition(), prop.Scale.y * 0.6f);
						});
			}

			if (open != door.Opening)
			{
				door.Opening = open;
				sounds.PlayAt(open ? "door_open" : "door_close", middle, 0.8f);
			}

			door.Open = std::clamp(door.Open + (open ? 2.4f : -1.6f) * dt, 0.0f, 1.0f);
			const float slide = DoorHalf * 0.5f + (DoorHalf - 0.04f) * glm::smoothstep(0.0f, 1.0f, door.Open);
			GetRegistry().get<Engine::Transform>(door.Halves[0]).SetPosition(middle - door.Across * slide);
			GetRegistry().get<Engine::Transform>(door.Halves[1]).SetPosition(middle + door.Across * slide);

			for (const entt::entity half : door.Halves)
			{
				SetDoorSolid(half, door.Open < DoorPassable);
			}
		}
	}

	bool PortalEndless::IsInUse(const Chamber& chamber, entt::entity cube) const
	{
		if (cube == entt::null || !IsValid(cube) || player->GetHeld() == cube)
		{
			return false;
		}

		const glm::vec3 position = GetRegistry().get<Engine::Transform>(cube).GetPosition();
		const auto isOn = [&](const glm::vec3& place, float reach)
		{
			const glm::vec3 offset = position - place;
			return std::max(std::abs(offset.x), std::abs(offset.z)) < reach && offset.y > 0.0f && offset.y < 1.2f;
		};

		return std::any_of(chamber.Plates.begin(), chamber.Plates.end(),
				   [&](const Plate& plate)
				   {
					   return isOn(plate.Position, PlateHalf);
				   }) ||
			std::any_of(chamber.Baskets.begin(), chamber.Baskets.end(),
				[&](const Basket& basket)
				{
					return isOn(basket.Position, BasketHalf);
				});
	}

	void PortalEndless::UpdateDispenser(Chamber& chamber, Dispenser& dispenser, float dt)
	{
		// A cube that is gone comes back.
		if (dispenser.Made != entt::null && !IsValid(dispenser.Made) && dispenser.Clock < 0.0f)
		{
			dispenser.Missing += dt;

			if (dispenser.Missing > 1.0f && chamber.IsOn(dispenser.Needs))
			{
				dispenser.Made = entt::null;
				dispenser.Clock = 0.0f;
				sounds.PlayAt("hatch_open", dispenser.Position);
			}
		}

		if (dispenser.Clock < 0.0f)
		{
			return;
		}

		if (dispenser.Clock == 0.0f)
		{
			dispenser.Missing = 0.0f;
			dispenser.Dropped = dispenser.Fed = dispenser.Closed = false;
		}

		dispenser.Clock += dt;

		if (dispenser.Clock > CubeDrops && !dispenser.Dropped)
		{
			dispenser.Dropped = true;
			dispenser.Made = props[AddCube(dispenser.Position + glm::vec3(0.0f, CubeRest, 0.0f))].Entity;
			sounds.PlayAt("cube_drop", dispenser.Position);
		}

		if (dispenser.Clock > HatchCloses && !dispenser.Closed)
		{
			dispenser.Closed = true;
			sounds.PlayAt("hatch_close", dispenser.Position);
		}

		if (dispenser.Clock > FeedStarts && !dispenser.Fed)
		{
			dispenser.Fed = true;
			sounds.PlayAt("feed", dispenser.Position);
		}

		if (dispenser.Clock > FeedEnds)
		{
			dispenser.Clock = -1.0f;
		}
	}

	void PortalEndless::UpdateMovers(Chamber& chamber, std::vector<Loose>& loose, float dt)
	{
		auto* world = GetPhysicsWorld();
		const glm::vec3 feet = player->GetFeet();
		const auto bottomOf = [](const Loose& thing)
		{
			return thing.Position - glm::vec3(0.0f, thing.Size, 0.0f);
		};
		const auto throwIt = [&](Loose& thing, const glm::vec3& velocity)
		{
			thing.Velocity = velocity;
			world->SetLinearVelocity(thing.Body, velocity);
		};

		for (Pad& pad : chamber.Pads)
		{
			const auto isOn = [&](const glm::vec3& bottom)
			{
				return Flat(bottom, pad.Position) < pad.Size && bottom.y > pad.Position.y - 0.25f && bottom.y < pad.Position.y + 0.28f;
			};

			if (isOn(feet) && player->GetVelocity().y < 1.0f)
			{
				player->Launch(ArenaArc(feet, pad.Target));
				pad.Value = 1.0f;
				sounds.Play("launch");
			}

			for (Loose& thing : loose)
			{
				if (!isOn(bottomOf(thing)) || thing.Velocity.y > 0.5f)
				{
					continue;
				}

				pad.Value = 1.0f;
				throwIt(thing, ArenaArc(bottomOf(thing), pad.Target));
				sounds.PlayAt("launch", pad.Position, 0.7f, 1.1f);
			}
		}

		for (Updraft& updraft : chamber.Updrafts)
		{
			const bool on = chamber.Ready && chamber.IsOn(updraft.Needs);
			GetRegistry().get<Engine::ParticleEmitter>(updraft.Air).Emitting = on;

			if (!on)
			{
				continue;
			}

			if (Flat(feet, updraft.Position) < updraft.Radius && feet.y > updraft.Position.y - 0.5f && feet.y < updraft.Top)
			{
				player->Lift(UpdraftAt(feet.y, updraft.Top), dt);
			}

			for (Loose& thing : loose)
			{
				if (Flat(thing.Position, updraft.Position) < updraft.Radius && thing.Position.y > updraft.Position.y &&
					thing.Position.y < updraft.Top)
				{
					glm::vec3 velocity = thing.Velocity;
					velocity.y += (UpdraftAt(thing.Position.y, updraft.Top) - velocity.y) * (1.0f - std::exp(-3.0f * dt)) + Gravity * dt;
					throwIt(thing, velocity);
				}
			}
		}
	}

	void PortalEndless::UpdateFields(Chamber& chamber, float dt)
	{
		const auto* world = GetPhysicsWorld();

		for (Field& field : chamber.Fields)
		{
			const float halfWidth = glm::length(field.Right);
			const float halfHeight = glm::length(field.Up);
			const glm::vec3 across = field.Right / halfWidth;
			const glm::vec3 normal = glm::cross(across, glm::vec3(0.0f, 1.0f, 0.0f));
			// Also what is about to be past it.
			const auto touches = [&](const glm::vec3& position, float reach, float tall, const glm::vec3& velocity)
			{
				const glm::vec3 offset = position - field.Center;
				return std::abs(glm::dot(offset, normal)) < reach + std::abs(glm::dot(velocity, normal)) * dt &&
					std::abs(glm::dot(offset, across)) < halfWidth + reach && std::abs(offset.y) < halfHeight + tall;
			};

			if (touches(player->GetCenter(), Engine::PortalCharacter::Radius, player->GetFootOffset(), player->GetVelocity()))
			{
				if (worldTime > fieldAt)
				{
					sounds.Play("field_pass");
					field.Flare = std::max(field.Flare, 0.5f);
				}

				// Once each time through.
				fieldAt = worldTime + 0.4f;
				CloseRifts();
			}

			for (std::size_t i = props.size(); i-- > 0;)
			{
				const auto* rigidbody = GetRegistry().try_get<Engine::Rigidbody>(props[i].Entity);
				Engine::PhysicsPose pose;
				glm::vec3 velocity(0.0f);

				if (world && rigidbody && world->GetBodyPose(rigidbody->body, pose) &&
					world->GetLinearVelocity(rigidbody->body, velocity) &&
					touches(pose.Position, props[i].Scale.y * 0.5f, props[i].Scale.y * 0.5f, velocity))
				{
					field.Flare = 1.0f;
					Dissolve(i);
				}
			}
		}
	}

	std::optional<float> PortalEndless::BlockShot(const glm::vec3& origin, const glm::vec3& direction, float distance) const
	{
		std::optional<float> nearest;

		for (const auto& [index, chamber] : chambers)
		{
			for (const Field& field : chamber.Fields)
			{
				const glm::vec3 normal = glm::normalize(glm::cross(field.Right, field.Up));
				const float facing = glm::dot(direction, normal);

				if (std::abs(facing) < 1.0e-4f)
				{
					continue;
				}

				const float t = glm::dot(field.Center - origin, normal) / facing;
				const glm::vec3 offset = origin + direction * t - field.Center;

				if (t > 0.0f && t < nearest.value_or(distance) && std::abs(glm::dot(offset, field.Right)) < glm::dot(field.Right, field.Right) &&
					std::abs(glm::dot(offset, field.Up)) < glm::dot(field.Up, field.Up))
				{
					nearest = t;
				}
			}
		}

		return nearest;
	}

	// --- Beams ---

	std::vector<PortalEndless::BeamRun> PortalEndless::Trace(Beam& beam) const
	{
		std::vector<BeamRun> runs;
		const bool ray = beam.Kind == BeamKind::Ray;
		beam.HitsPlayer = false;
		beam.HitsSomething = false;
		beam.HitBody = {};
		glm::vec3 from = beam.Position;
		glm::vec3 along = beam.Direction;
		glm::vec3 up(0.0f, 1.0f, 0.0f);
		float start = 0.0f;

		for (std::size_t i = 0; i < MaxRuns; ++i)
		{
			const auto step = portals->TraceRay(from + along * 0.02f, along, BeamLength,
				{ PortalLayers::World, ray ? PortalLayers::World | PortalLayers::Props : PortalLayers::World });
			float length = step.Distance + 0.02f;
			auto crossing = step.Crossing;
			beam.HitsSomething = step.Hit.has_value();
			beam.HitBody = step.Hit ? step.Hit->Body : Engine::BodyHandle{};

			if (ray)
			{
				const float halfHeight = player->GetFootOffset() - Engine::PortalCharacter::Radius;
				const auto [closest, distance] = FindClosest(from, along, length, player->GetCenter(), halfHeight);

				if (distance < Engine::PortalCharacter::Radius)
				{
					length = std::max(closest - std::sqrt(Engine::PortalCharacter::Radius * Engine::PortalCharacter::Radius - distance * distance), 0.0f);
					crossing.reset();
					beam.HitsPlayer = true;
					beam.HitsSomething = true;
					beam.HitBody = {};
				}
			}

			const glm::vec3 to = from + along * length;

			if (length > 0.05f)
			{
				runs.push_back({ from, to, glm::normalize(glm::quat_cast(glm::mat3(glm::cross(along, up), up, -along))), start });
			}

			if (!crossing)
			{
				break;
			}

			const auto warp = portals->GetWarp(*crossing);
			start += length;
			from = warp.Point(to);
			along = glm::normalize(warp.Vector(along));
			up = glm::normalize(warp.Vector(up));
		}

		return runs;
	}

	void PortalEndless::ClearBridge(Beam& beam)
	{
		if (auto* world = GetPhysicsWorld())
		{
			for (const auto body : beam.Bodies)
			{
				world->DestroyBody(body);
			}

			for (const auto shape : beam.Shapes)
			{
				world->DestroyShape(shape);
			}
		}

		beam.Bodies.clear();
		beam.Shapes.clear();
	}

	void PortalEndless::UpdateBeam(Chamber& chamber, Beam& beam, std::vector<Loose>& loose, float dt)
	{
		auto* world = GetPhysicsWorld();

		if (!world || !chamber.Ready)
		{
			return;
		}

		const bool on = chamber.IsOn(beam.Needs);

		if (on != beam.On)
		{
			beam.On = on;

			if (on)
			{
				beam.Front = 0.0f;
				beam.Runs.clear();
			}
			else
			{
				ClearBridge(beam);
				beam.HitsPlayer = beam.HitsSomething = false;
			}
		}

		beam.Power = std::clamp(beam.Power + (on ? 5.0f : -3.5f) * dt, 0.0f, 1.0f);

		if (beam.Sparks != entt::null)
		{
			GetRegistry().get<Engine::ParticleEmitter>(beam.Sparks).Emitting = on && beam.HitsSomething;
			GetRegistry().get<Engine::Light>(beam.Glow).Enabled = on && beam.HitsSomething;
		}

		if (!on)
		{
			return;
		}

		auto runs = Trace(beam);

		// As much of it stays as is where it was.
		float same = 0.0f;
		bool changed = runs.size() != beam.Runs.size();

		for (std::size_t i = 0; i < std::min(runs.size(), beam.Runs.size()); ++i)
		{
			const BeamRun& a = runs[i];
			const BeamRun& b = beam.Runs[i];

			if (glm::distance(a.From, b.From) > 0.02f || std::abs(glm::dot(a.Rotation, b.Rotation)) < 0.9999f)
			{
				changed = true;
				break;
			}

			same += std::min(glm::distance(a.From, a.To), glm::distance(b.From, b.To));

			if (glm::distance(a.To, b.To) > 0.02f)
			{
				changed = true;
				break;
			}
		}

		const float total = runs.empty() ? 0.0f : runs.back().Start + glm::distance(runs.back().From, runs.back().To);
		const float speed = beam.Kind == BeamKind::Bridge ? 30.0f : beam.Kind == BeamKind::Stream ? 20.0f : 1.0e5f;

		if (changed)
		{
			beam.Front = std::min(beam.Front, same);
		}

		beam.Front = std::min(beam.Front + speed * dt, total);

		if (changed)
		{
			beam.Runs = std::move(runs);

			if (beam.Kind == BeamKind::Bridge)
			{
				ClearBridge(beam);

				if (!world->IsMaterialValid(bridgeMaterial))
				{
					bridgeMaterial = world->CreateMaterial({});
				}

				for (const BeamRun& run : beam.Runs)
				{
					Engine::ShapeDesc shape;
					shape.Box.HalfExtents = { BridgeWidth * 0.5f, 0.05f, glm::distance(run.From, run.To) * 0.5f };
					Engine::BodyDesc body;
					body.Motion = Engine::MotionType::Static;
					body.Shape = world->CreateShape(shape, bridgeMaterial);
					body.Pose = { (run.From + run.To) * 0.5f, run.Rotation };
					body.Collision.Layer = PortalLayers::Bridges;
					beam.Shapes.push_back(body.Shape);
					beam.Bodies.push_back(world->CreateBody(body));
				}
			}
		}

		if (beam.Runs.empty())
		{
			return;
		}

		if (beam.Kind == BeamKind::Stream)
		{
			CarryAlong(beam, loose, dt);
		}
		else if (beam.Kind == BeamKind::Ray)
		{
			const BeamRun& last = beam.Runs.back();
			const glm::vec3 along = last.Rotation * glm::vec3(0.0f, 0.0f, -1.0f);
			auto& sparks = GetRegistry().get<Engine::Transform>(beam.Sparks);
			sparks.SetPosition(last.To - along * 0.02f);
			sparks.SetRotation(RotationFromY(-along));
			GetRegistry().get<Engine::Transform>(beam.Glow).SetPosition(last.To - along * 0.2f);

			if (beam.HitsPlayer)
			{
				// Aside, gently enough to walk through it.
				const glm::vec3 offset = player->GetCenter() - last.From;
				glm::vec3 away = offset - along * glm::dot(offset, along);
				away.y = 0.0f;
				away = glm::length(away) > 0.02f ? glm::normalize(away) : glm::normalize(glm::vec3(along.z + 0.001f, 0.0f, -along.x));
				player->Shove(away * (RayPush * dt));

				if (worldTime > sizzleAt)
				{
					sizzleAt = worldTime + 0.35f;
					sounds.Play("ray_hit");
				}
			}
			else if (beam.HitsSomething)
			{
				for (auto& [index, other] : chambers)
				{
					for (Sentry& sentry : other.Sentries)
					{
						const auto* rigidbody = sentry.Entity != entt::null && IsValid(sentry.Entity)
							? GetRegistry().try_get<Engine::Rigidbody>(sentry.Entity)
							: nullptr;
						sentry.Lit = sentry.Lit || (rigidbody && rigidbody->body == beam.HitBody);
					}
				}

				for (Receiver& receiver : chamber.Receivers)
				{
					if (glm::distance(last.To, receiver.Position) < ReceiverReach && glm::dot(along, receiver.Normal) < -0.9f)
					{
						receiver.SinceHit = 0.0f;
					}
				}
			}
		}
	}

	std::optional<Engine::PortalCharacter::Stream> PortalEndless::CarriedBy(const Beam& beam, const glm::vec3& position)
	{
		for (std::size_t i = 0; i < beam.Runs.size(); ++i)
		{
			const BeamRun& run = beam.Runs[i];
			const float length = glm::distance(run.From, run.To);
			const glm::vec3 along = run.Rotation * glm::vec3(0.0f, 0.0f, -1.0f);
			const float t = glm::dot(position - run.From, along);
			const glm::vec3 inward = run.From + along * t - position;
			const float away = glm::length(inward);

			if (t < 0.0f || t > length || run.Start + t > beam.Front || away > StreamRadius + 0.1f)
			{
				continue;
			}

			// Against the end of it things come to rest.
			const bool ends = i + 1 == beam.Runs.size() && beam.HitsSomething;
			const float speed = StreamSpeed * (ends ? std::clamp((length - t - 0.4f) * 1.5f, 0.0f, 1.0f) : 1.0f);
			return Engine::PortalCharacter::Stream{ along * speed, along, inward };
		}

		return std::nullopt;
	}

	std::optional<Engine::PortalCharacter::Stream> PortalEndless::FindStream(const glm::vec3& position) const
	{
		for (const auto& [index, chamber] : chambers)
		{
			for (const Beam& beam : chamber.Beams)
			{
				if (beam.Kind == BeamKind::Stream && beam.On)
				{
					if (const auto stream = CarriedBy(beam, position))
					{
						return stream;
					}
				}
			}
		}

		return std::nullopt;
	}

	void PortalEndless::CarryAlong(const Beam& beam, std::vector<Loose>& loose, float dt)
	{
		if (const auto stream = CarriedBy(beam, player->GetCenter()))
		{
			player->Carry(*stream);
		}

		auto* world = GetPhysicsWorld();

		for (Loose& thing : loose)
		{
			if (const auto stream = CarriedBy(beam, thing.Position))
			{
				thing.Velocity += (stream->Velocity + stream->ToMiddle * ThingPull - thing.Velocity) * (1.0f - std::exp(-6.0f * dt));
				world->SetLinearVelocity(thing.Body, thing.Velocity + glm::vec3(0.0f, Gravity * dt, 0.0f));
			}
		}
	}

	// --- Every step, every frame ---

	void PortalEndless::UpdateChamber(Chamber& chamber, std::vector<Loose>& loose, float dt)
	{
		UpdateSources(chamber, loose, dt);
		UpdateDoors(chamber, dt);
		UpdateMovers(chamber, loose, dt);
		UpdatePlatforms(chamber, dt);
		UpdateWalkways(chamber, dt);

		for (Sentry& sentry : chamber.Sentries)
		{
			UpdateSentry(sentry, dt);
		}

		const bool hasRift = HasRift(chamber);

		for (GelSource& source : chamber.GelSources)
		{
			if (chamber.Ready && chamber.IsOn(source.Needs))
			{
				UpdateGelSource(source, hasRift, dt);
			}
		}

		for (Beam& beam : chamber.Beams)
		{
			UpdateBeam(chamber, beam, loose, dt);
		}

		if (chamber.Ready)
		{
			UpdateVents(chamber, loose, dt);
			UpdateJobs(chamber, loose);
		}
	}

	void PortalEndless::UpdateWorld(float dt)
	{
		worldTime += dt;
		Stream();
		auto* world = GetPhysicsWorld();

		if (!world)
		{
			return;
		}

		poolsAt += dt;

		if (poolsAt > PoolSeconds)
		{
			poolsAt = 0.0f;

			for (const auto& [index, chamber] : chambers)
			{
				for (const Pool& pool : chamber.Pools)
				{
					if (chamber.Ready)
					{
						gel->Splat(pool.Position, pool.Kind, 1.15f, 1.0f);
					}
				}
			}
		}

		std::vector<Loose> loose;

		for (std::size_t i = props.size(); i-- > 0;)
		{
			const Prop prop = props[i];
			const auto* rigidbody = GetRegistry().try_get<Engine::Rigidbody>(prop.Entity);
			Engine::PhysicsPose pose;
			Loose thing;

			if (!rigidbody || prop.Entity == player->GetHeld() || !world->GetBodyPose(rigidbody->body, pose) ||
				!world->GetLinearVelocity(rigidbody->body, thing.Velocity))
			{
				continue;
			}

			// A cube's dispenser makes another, and a sentry is down for good. Toys come back.
			if (prop.Mass >= SentryMass && IsLost(pose.Position, 0.4f))
			{
				Splash(pose.Position, prop.Scale.y);
				Dissolve(i);
				continue;
			}

			thing.Entity = prop.Entity;
			thing.Body = rigidbody->body;
			thing.Position = pose.Position;
			thing.Size = prop.Scale.y * 0.5f;
			thing.Mass = prop.Mass;
			loose.push_back(thing);
		}

		for (auto& [index, chamber] : chambers)
		{
			UpdateChamber(chamber, loose, dt);
		}

		// These add and remove props, so `loose` is no longer right.
		UpdateFires(dt);

		for (auto& [index, chamber] : chambers)
		{
			UpdateFields(chamber, dt);

			for (Dispenser& dispenser : chamber.Dispensers)
			{
				UpdateDispenser(chamber, dispenser, dt);
			}
		}
	}

	void PortalEndless::ShowBeam(Beam& beam, float dt)
	{
		auto& registry = GetRegistry();
		beam.Angle = std::fmod(beam.Angle + dt * (beam.Kind == BeamKind::Stream ? 0.9f : 1.2f) * beam.Power, glm::two_pi<float>());
		const glm::quat facing = RotationFromY(beam.Direction);
		const glm::vec3 axis(0.0f, 1.0f, 0.0f);

		if (beam.Ring != entt::null)
		{
			registry.get<Engine::Transform>(beam.Ring).SetRotation(facing * glm::angleAxis(beam.Angle, axis));
		}

		if (beam.SecondRing != entt::null)
		{
			registry.get<Engine::Transform>(beam.SecondRing).SetRotation(facing * glm::angleAxis(-3.0f * beam.Angle, axis));
		}

		if (beam.Lights[0] != entt::null)
		{
			// Evenly along what there is of it.
			const bool deck = beam.Kind == BeamKind::Bridge;
			const float whole =
				beam.Runs.empty() ? 0.0f : beam.Runs.back().Start + glm::distance(beam.Runs.back().From, beam.Runs.back().To);
			const float shown = std::min(whole, beam.Front);
			const float apart = std::max(whole / float(beam.Lights.size()), 3.5f);

			for (std::size_t i = 0; i < beam.Lights.size(); ++i)
			{
				const float along = apart * (float(i) + 0.4f);
				auto& light = registry.get<Engine::Light>(beam.Lights[i]);
				light.Enabled = beam.Power > 0.01f && along < shown;

				if (!light.Enabled)
				{
					continue;
				}

				light.Intensity = (deck ? 9.0f : 11.0f) * beam.Power * (i == 0 ? 1.4f : 1.0f);

				for (const BeamRun& run : beam.Runs)
				{
					const float length = glm::distance(run.From, run.To);

					if (along >= run.Start && along <= run.Start + length && length > 0.01f)
					{
						registry.get<Engine::Transform>(beam.Lights[i]).SetPosition(
							glm::mix(run.From, run.To, (along - run.Start) / length));
						break;
					}
				}
			}
		}

		if (!energy || beam.Power <= 0.0f)
		{
			return;
		}

		using Surface = Engine::EnergySurfaces::Surface;
		using Kind = Engine::EnergySurfaces::Kind;
		const bool bridge = beam.Kind == BeamKind::Bridge;
		const bool stream = beam.Kind == BeamKind::Stream;
		const float total =
			beam.Runs.empty() ? 0.0f : beam.Runs.back().Start + glm::distance(beam.Runs.back().From, beam.Runs.back().To);

		for (const BeamRun& run : beam.Runs)
		{
			const float across = bridge ? BridgeWidth * 0.5f : stream ? StreamRadius : 0.02f;
			Surface surface;
			surface.Type = bridge ? Kind::Deck : stream ? Kind::Stream : Kind::Ray;
			surface.Center = ToArray((run.From + run.To) * 0.5f);
			surface.Right = ToArray(run.Rotation * glm::vec3(across, 0.0f, 0.0f));
			surface.Up = ToArray(run.Rotation * glm::vec3(0.0f, bridge ? 0.04f : across, 0.0f));
			surface.Forward = ToArray((run.To - run.From) * 0.5f);
			surface.Color = ToArray(bridge ? BridgeColor : stream ? StreamColor : RayColor);
			surface.Accent = ToArray(bridge ? glm::vec3(1.0f, 0.5f, 0.2f)
					: stream				? glm::vec3(1.0f, 0.25f, 0.55f)
											: glm::vec3(0.45f, 0.4f, 1.0f));
			surface.Strength = beam.Power;
			surface.Flow = bridge ? 2.5f : stream ? StreamSpeed : 7.0f;
			surface.Start = run.Start;
			surface.Front = beam.Front < total - 0.01f ? beam.Front : 1.0e6f;
			energy->Surfaces.push_back(surface);
		}
	}

	void PortalEndless::UpdateMood(float dt)
	{
		auto* render = GetRenderServices();
		const Chamber* here = FindChamber(player->GetCenter());
		const auto found = chambers.find(here ? here->Index : current);

		if (!render || !render->Settings || found == chambers.end())
		{
			return;
		}

		const glm::vec3 ambient = LookOf(found->second.Plan.Style).Ambient;
		const float amount = moodSet ? 1.0f - std::exp(-1.5f * dt) : 1.0f;
		auto& now = render->Settings->Ambient;
		moodSet = true;

		for (std::size_t i = 0; i < 3; ++i)
		{
			now[i] += (ambient[glm::length_t(i)] - now[i]) * amount;
		}

		for (const auto& [index, chamber] : chambers)
		{
			if (chamber.Air != entt::null)
			{
				GetRegistry().get<Engine::ParticleEmitter>(chamber.Air).Emitting = index == found->first;
				GetRegistry().get<Engine::Transform>(chamber.Air).SetPosition(player->GetCenter() + glm::vec3(0.0f, 3.0f, 0.0f));
			}
		}
	}

	void PortalEndless::ShowWorld(float dt)
	{
		UpdateMood(dt);
		ShowBolts(dt);

		if (effects)
		{
			effects->Update(dt, ToArray(player->GetEye()));
		}

		auto& registry = GetRegistry();
		const auto place = [&](entt::entity entity, const glm::vec3& position)
		{
			if (entity != entt::null)
			{
				registry.get<Engine::Transform>(entity).SetPosition(position);
			}
		};

		for (auto& [index, chamber] : chambers)
		{
			if (murk)
			{
				const glm::vec3 size(float(chamber.Plan.Width) * Arena::CellSize, 0.0f, float(chamber.Plan.Depth) * Arena::CellSize);
				const Box cells = ToWorld(chamber, FromArena(chamber, glm::vec3(0.0f)), FromArena(chamber, size));
				murk->Pools.push_back({ { cells.Min.x, cells.Min.z }, { cells.Max.x, cells.Max.z }, chamber.Water });
			}

			for (Beam& beam : chamber.Beams)
			{
				ShowBeam(beam, dt);
			}

			for (Field& field : chamber.Fields)
			{
				field.Flare *= std::exp(-dt * 2.5f);

				if (energy)
				{
					Engine::EnergySurfaces::Surface surface;
					surface.Type = Engine::EnergySurfaces::Kind::Field;
					surface.Center = ToArray(field.Center);
					surface.Right = ToArray(field.Right);
					surface.Up = ToArray(field.Up);
					surface.Color = ToArray(FieldColor);
					surface.Accent = ToArray(glm::vec3(1.0f, 0.4f, 0.8f));
					surface.Strength = 1.0f + 1.5f * field.Flare;
					energy->Surfaces.push_back(surface);
				}
			}

			for (Plate& plate : chamber.Plates)
			{
				plate.Sink += ((plate.Pressed ? 1.0f : 0.0f) - plate.Sink) * (1.0f - std::exp(-dt * 14.0f));
				place(plate.Entity, plate.Position + glm::vec3(0.0f, 0.03f - 0.055f * plate.Sink, 0.0f));
				place(plate.Ring, plate.Position + glm::vec3(0.0f, 0.03f + 0.02f * plate.Sink, 0.0f));
			}

			for (Button& button : chamber.Buttons)
			{
				button.Press *= std::exp(-dt * 6.0f);
				// One that works for good stays down.
				const bool stays = button.Source != None && (chamber.Pressed >> button.Source & 1u) != 0;
				button.Sink += ((stays ? 1.0f : button.Press) - button.Sink) * (1.0f - std::exp(-dt * 25.0f));
				place(button.Cap, button.Position + glm::vec3(0.0f, ButtonHeight + 0.05f - 0.07f * button.Sink, 0.0f));
			}

			for (const Dispenser& dispenser : chamber.Dispensers)
			{
				const float clock = dispenser.Clock < 0.0f ? 100.0f : dispenser.Clock;
				// Thrown open with a little too much swing, closed softly.
				const float opening = std::clamp(clock / HatchOpen, 0.0f, 1.0f);
				const float back = opening - 1.0f;
				const float swing = 1.0f + back * back * (2.7f * back + 1.7f);
				const float open = swing * (1.0f - glm::smoothstep(HatchCloses, HatchClosed, clock));

				for (std::size_t i = 0; i < dispenser.Blades.size(); ++i)
				{
					const glm::quat around = glm::angleAxis(glm::radians(60.0f * float(i)), glm::vec3(0, 1, 0));
					auto& blade = registry.get<Engine::Transform>(dispenser.Blades[i]);
					blade.SetPosition(dispenser.Position + around * glm::vec3(0.0f, 0.0f, BladeLength));
					blade.SetRotation(around * glm::angleAxis(glm::radians(-100.0f * open), glm::vec3(1, 0, 0)));
				}

				const float fed = glm::smoothstep(FeedStarts, FeedEnds, clock);
				const bool hidden = clock > CubeDrops && clock < FeedStarts;
				const float height = clock <= CubeDrops ? CubeRest : glm::mix(TubeLength + CubeSize, CubeRest, fed);
				place(dispenser.Next, hidden ? Parked : dispenser.Position + glm::vec3(0.0f, height, 0.0f));
			}

			for (Receiver& receiver : chamber.Receivers)
			{
				receiver.Heat += ((receiver.Lit ? 1.0f : 0.0f) - receiver.Heat) * (1.0f - std::exp(-dt * 4.0f));
				receiver.Angle = std::fmod(receiver.Angle + dt * (0.15f + 7.0f * receiver.Heat), glm::two_pi<float>());
				const bool glows = receiver.Heat > 0.02f;
				place(receiver.Lens, glows ? receiver.Position + receiver.Normal * 0.11f : Parked);
				registry.get<Engine::Transform>(receiver.Lens).SetScale({ 0.55f * receiver.Heat, 0.13f, 0.55f * receiver.Heat });

				if (receiver.Ring != entt::null)
				{
					auto& ring = registry.get<Engine::Transform>(receiver.Ring);
					ring.SetPosition(receiver.Position + receiver.Normal * (0.16f + 0.14f * receiver.Heat));
					ring.SetRotation(RotationFromY(receiver.Normal) * glm::angleAxis(receiver.Angle, glm::vec3(0, 1, 0)));
				}
			}

			for (Lamp& lamp : chamber.Lamps)
			{
				if (const bool lit = chamber.IsOn(1u << lamp.Source); lit != lamp.Lit)
				{
					lamp.Lit = lit;
					place(lamp.On, lit ? lamp.Position : Parked);
					place(lamp.Off, lit ? Parked : lamp.Position);
				}
			}

			for (Pad& pad : chamber.Pads)
			{
				// The flap kicks up as it throws something.
				pad.Value *= std::exp(-dt * 5.0f);
				const float reach = pad.Size * 0.95f;
				const glm::vec3 hinge = pad.Position + pad.Rotation * glm::vec3(0.0f, 0.055f, reach);
				const glm::quat tilt = pad.Rotation * glm::angleAxis(FlapAngle * pad.Value, glm::vec3(1, 0, 0));
				auto& flap = registry.get<Engine::Transform>(pad.Flap);
				flap.SetPosition(hinge + tilt * glm::vec3(0.0f, 0.0f, -reach));
				flap.SetRotation(tilt);
				auto& arrows = registry.get<Engine::Transform>(pad.Arrows);
				arrows.SetPosition(hinge + tilt * glm::vec3(0.0f, 0.032f, -reach));
				arrows.SetRotation(tilt);
			}

			UpdateTrails(chamber, dt);
			ShowMovers(chamber, dt);
		}
	}

	void PortalEndless::ShowRay(
		const glm::vec3& from, const glm::vec3& to, float radius, const glm::vec3& accent, float strength, float flow)
	{
		if (!energy || glm::distance(from, to) < 0.05f)
		{
			return;
		}

		const glm::vec3 along = glm::normalize(to - from);
		const glm::vec3 aside = std::abs(along.y) < 0.9f ? glm::vec3(0.0f, 1.0f, 0.0f) : glm::vec3(1.0f, 0.0f, 0.0f);
		const glm::vec3 right = glm::normalize(glm::cross(along, aside));
		Engine::EnergySurfaces::Surface surface;
		surface.Type = Engine::EnergySurfaces::Kind::Ray;
		surface.Center = ToArray((from + to) * 0.5f);
		surface.Right = ToArray(right * radius);
		surface.Up = ToArray(glm::cross(right, along) * radius);
		surface.Forward = ToArray((to - from) * 0.5f);
		surface.Color = ToArray(SentryColor);
		surface.Accent = ToArray(accent);
		surface.Strength = strength;
		surface.Flow = flow;
		energy->Surfaces.push_back(surface);
	}

	void PortalEndless::ShowBolts(float dt)
	{
		constexpr float Seconds = 0.07f;
		std::erase_if(bolts,
			[](const Bolt& bolt)
			{
				return bolt.Age >= Seconds;
			});

		for (Bolt& bolt : bolts)
		{
			ShowRay(bolt.From, bolt.To, 0.008f, glm::vec3(1.0f, 0.3f, 0.05f), 1.0f - bolt.Age / Seconds, 20.0f);
			bolt.Age += dt;
		}
	}

	void PortalEndless::UpdateWorldSounds()
	{
		// One voice of each: the nearest.
		struct Nearest
		{
			float Distance = 60.0f;
			glm::vec3 Position{ 0.0f };
		};
		Nearest updraft, hazard, field, source, platform, vent;
		std::array<Nearest, 3> beams;
		const glm::vec3 ear = player->GetEye();
		const auto offer = [&](Nearest& nearest, const glm::vec3& position)
		{
			if (const float distance = glm::distance(position, ear); distance < nearest.Distance)
			{
				nearest = { distance, position };
			}
		};

		for (const auto& [index, chamber] : chambers)
		{
			const glm::vec3 nearby = glm::clamp(ear, chamber.Bounds.Min + Margin, chamber.Bounds.Max - Margin);
			offer(hazard, { nearby.x, chamber.Water, nearby.z });

			for (const Vent& one : chamber.Vents)
			{
				if (one.Power > 0.1f)
				{
					offer(vent, one.Mouth);
					offer(vent, one.Out);
				}
			}

			for (const Field& one : chamber.Fields)
			{
				offer(field, one.Center);
			}

			for (const GelSource& one : chamber.GelSources)
			{
				offer(source, one.Position - glm::vec3(0.0f, NozzleHeight * 0.6f, 0.0f));
			}

			for (const Platform& one : chamber.Platforms)
			{
				if (one.Moving)
				{
					offer(platform, GetRegistry().get<Engine::Transform>(one.Entity).GetPosition());
				}
			}

			for (const Updraft& one : chamber.Updrafts)
			{
				if (chamber.IsOn(one.Needs))
				{
					offer(updraft, { one.Position.x, std::clamp(ear.y, one.Position.y, one.Top), one.Position.z });
				}
			}

			for (const Beam& beam : chamber.Beams)
			{
				if (!beam.On)
				{
					continue;
				}

				for (const BeamRun& run : beam.Runs)
				{
					const glm::vec3 whole = run.To - run.From;
					const float t = std::clamp(glm::dot(ear - run.From, whole) / std::max(glm::dot(whole, whole), 0.01f), 0.0f, 1.0f);
					offer(beams[std::size_t(beam.Kind)], run.From + whole * t);
				}
			}
		}

		const auto play = [&](Engine::SceneAudio::LoopId loop, const Nearest& nearest, float volume)
		{
			const bool heard = nearest.Distance < 60.0f;
			sounds.SetLoop(loop, heard ? volume : 0.0f);

			if (heard)
			{
				sounds.MoveLoop(loop, nearest.Position);
			}
		};
		play(updraftLoop, updraft, 0.75f);
		play(hazardLoop, hazard, 0.6f);
		play(fieldLoop, field, 0.5f);
		play(bridgeLoop, beams[std::size_t(BeamKind::Bridge)], 0.55f);
		play(streamLoop, beams[std::size_t(BeamKind::Stream)], 0.65f);
		play(rayLoop, beams[std::size_t(BeamKind::Ray)], 0.45f);
		play(gelLoop, source, 0.5f);
		play(platformLoop, platform, 0.6f);
		play(ventLoop, vent, 0.7f);
	}

	bool PortalEndless::IsLost(const glm::vec3& center, float radius) const
	{
		const glm::vec3 bottom = center - glm::vec3(0.0f, radius, 0.0f);
		float low = 0.0f;
		float high = 0.0f;

		for (const auto& [index, chamber] : chambers)
		{
			low = std::min(low, chamber.Bounds.Min.y);
			high = std::max(high, chamber.Bounds.Max.y);

			if (chamber.Bounds.Contains({ center.x, chamber.Water, center.z }) && bottom.y < chamber.Water - WaterDip
				&& bottom.y > chamber.Bounds.Min.y - 2.0f)
			{
				return true;
			}
		}

		return center.y < low - 10.0f || center.y > high + 40.0f;
	}

	std::optional<float> PortalEndless::FindWater(const glm::vec3& position) const
	{
		for (const auto& [index, chamber] : chambers)
		{
			if (chamber.Bounds.Contains({ position.x, chamber.Water, position.z }) && position.y < chamber.Bounds.Max.y
				&& position.y > chamber.Bounds.Min.y - 2.0f)
			{
				return chamber.Water;
			}
		}

		return std::nullopt;
	}

	bool PortalEndless::IsUsable(entt::entity entity) const
	{
		return std::any_of(chambers.begin(), chambers.end(),
			[&](const auto& entry)
			{
				return std::any_of(entry.second.Buttons.begin(), entry.second.Buttons.end(),
					[&](const Button& button)
					{
						return button.Stand == entity || button.Cap == entity;
					});
			});
	}

	void PortalEndless::Use(entt::entity entity)
	{
		for (auto& [index, chamber] : chambers)
		{
			for (Button& button : chamber.Buttons)
			{
				if (button.Stand != entity && button.Cap != entity)
				{
					continue;
				}

				button.Press = 1.0f;
				sounds.PlayAt("button", button.Position + glm::vec3(0.0f, ButtonHeight, 0.0f));

				if (button.Source != None)
				{
					chamber.Pressed |= 1u << button.Source;
				}
				else if (button.Dispenser < chamber.Dispensers.size())
				{
					Dispenser& dispenser = chamber.Dispensers[button.Dispenser];

					if (dispenser.Clock >= 0.0f || !chamber.IsOn(dispenser.Needs))
					{
						sounds.Play("deny");
						return;
					}

					// What holds something down stays, and there is one more. There is never more than
					// that needs.
					if (IsInUse(chamber, dispenser.Made))
					{
						dispenser.InUse.push_back(dispenser.Made);
					}
					else
					{
						RemovePropOf(dispenser.Made, true);
					}

					dispenser.Made = entt::null;
					std::erase_if(dispenser.InUse,
						[&](entt::entity cube)
						{
							const bool stays = IsInUse(chamber, cube);

							if (!stays)
							{
								RemovePropOf(cube, true);
							}

							return !stays;
						});

					if (dispenser.InUse.size() > chamber.Plates.size() + chamber.Baskets.size())
					{
						RemovePropOf(dispenser.InUse.front(), true);
						dispenser.InUse.erase(dispenser.InUse.begin());
					}

					dispenser.Clock = 0.0f;
					sounds.PlayAt("hatch_open", dispenser.Position);
				}

				return;
			}
		}
	}

	const char* PortalEndless::GetBodyStepSound(Engine::BodyHandle ground) const
	{
		for (const auto& [index, chamber] : chambers)
		{
			for (const Beam& beam : chamber.Beams)
			{
				if (std::find(beam.Bodies.begin(), beam.Bodies.end(), ground) != beam.Bodies.end())
				{
					return "step_light";
				}
			}
		}

		return "step_metal";
	}

} // namespace Portals

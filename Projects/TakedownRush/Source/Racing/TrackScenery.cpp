#include "Racing/TrackScenery.h"

#include "Engine/Components/Light.h"
#include "Engine/Components/Transform.h"
#include "Engine/Systems/Physics/PhysicsWorld.h"
#include "Engine/Systems/Renderer/Runtime/MaterialLibrary.h"
#include "Engine/Systems/Renderer/Runtime/MeshLibrary.h"
#include "Engine/Systems/Renderer/Runtime/RenderServices.h"
#include "Engine/Systems/Scene/Scene.h"
#include "Engine/Systems/SceneFile/SceneContent.h"
#include "Racing/CourseFile.h"
#include "Racing/RaceFiles.h"
#include "Racing/RacingContent.h"

#include <glm/gtc/constants.hpp>
#include <glm/gtc/quaternion.hpp>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <iostream>
#include <set>
#include <stdexcept>
#include <string_view>
#include <utility>

namespace TakedownRush
{

	namespace
	{

		// The materials that are a few pictures, one after another.
		constexpr std::array<std::pair<const char*, int>, 3> Films{ { { "Screen", ScreenFrames }, { "Arrow", ArrowFrames }, { "Crowd", CrowdFrames } } };

		// What lies flat or glows takes no part in the shadows.
		// What can be smashed, the same models in every place.
		constexpr const char* LooseFolder = "Models/Props";

		std::string LooseMaterial(const std::string& place, bool print) { return "Materials/" + place + (print ? "/Smash Target.swimmat" : "/Props.swimmat"); }

		std::vector<Engine::MeshRendererPart> Painted(std::vector<Engine::MeshRendererPart> parts, std::uint32_t material)
		{
			for (Engine::MeshRendererPart& part : parts)
			{
				part.MaterialSet = material;
			}

			return parts;
		}

		bool CastsShadow(std::string_view node)
		{
			constexpr std::string_view flat[] = { "Road", "Branch", "Verge", "Barrier", "Tunnel", "Terrain", "Horizon", "River", "Sea", "Screens", "Arrows", "Board Print" };
			return std::none_of(std::begin(flat), std::end(flat), [&](std::string_view name) { return node.starts_with(name); });
		}

		bool HasRenderer(const Engine::Scene& scene)
		{
			const auto* render = scene.GetRenderServices();
			return render && render->HasRenderer() && scene.GetContent();
		}

	} // namespace

	// What there is of it in a scene.
	struct TrackScenery::Runtime
	{
		struct Moving
		{
			std::size_t Mover = 0;
			int Index = 0;
			entt::entity Entity = entt::null;
			bool Shown = true;
		};

		struct Flicker
		{
			entt::entity Entity = entt::null;
			std::size_t Part = 0;
			std::size_t Of = 0; // Films.
			int Offset = 0;		// Which picture it starts at.
		};

		// How far Spawn has got.
		std::size_t Models = 0;
		std::size_t Pieces = 0; // Of the model.
		std::size_t Movers = 0;
		std::size_t ParkedCars = 0;
		std::size_t Lamps = 0;
		std::size_t Colliders = 0;

		std::vector<std::array<entt::entity, 2>> Loose; // Of each thing its body and (a board's) print.
		std::vector<Moving> Parts;
		std::array<std::vector<std::uint32_t>, Films.size()> Pictures; // Material sets.
		std::vector<Flicker> Flickers;
		std::size_t Searched = 0; // How many things there were when Flickers was filled.
		std::vector<SceneryBurst> Thrown;
		int Playing = -1;	// The stunt whose show is on,
		float Clock = 0.0f; // where it is,
		float Heard = 0.0f; // and up to when its bursts are out.
		bool Asked = false;
		double Time = 0.0;
		int Picture = -1;
		const Engine::ModelKit* Smashed = nullptr; // The loose things and their pieces,
		std::uint32_t LoosePaint = 0;			   // in this place's colours.
		std::uint32_t PrintPaint = 0;
	};

	TrackScenery::TrackScenery() = default;
	TrackScenery::~TrackScenery() = default;
	TrackScenery::TrackScenery(TrackScenery&&) noexcept = default;
	TrackScenery& TrackScenery::operator=(TrackScenery&&) noexcept = default;

	void TrackScenery::Load(const Track& track, int route, bool raced)
	{
		const CourseDesign& design = track.GetDesign();
		const std::string path = GetCourseDataPath(design, route);
		const auto files = GetRaceFiles();
		const auto bytes = files ? files->Read("Assets/" + path) : std::nullopt;

		if (!bytes)
		{
			throw std::runtime_error("the models of " + design.Name + " have not been made yet (no Assets/" + path + "): Build > Make Assets");
		}

		data = ReadCourseData(*bytes);
		extras = PlaceExtras(track);
		stale = data.Design != HashDesign(design);

		if (raced && data.Road != HashRoad(design))
		{
			throw std::runtime_error("the road of " + design.Name + " has been changed since its models were made: save the scene, then Build > Make Assets");
		}

		if (raced && stale)
		{
			std::cerr << "[Racing] " << design.Name << " has been changed since its models were made: Build > Make Assets\n";
		}

		runtime = std::make_unique<Runtime>();
	}

	bool TrackScenery::Prepare(Engine::Scene& scene, const std::vector<std::string>& models)
	{
		if (!runtime || !HasRenderer(scene))
		{
			return true;
		}

		Engine::SceneContent& content = *scene.GetContent();
		const auto& library = *scene.GetRenderServices()->Meshes;
		bool all = true;
		std::set<std::string> files(models.begin(), models.end());
		std::set<std::uint32_t> materials;

		for (const CourseData::Model& model : data.Models)
		{
			files.insert(model.File);
		}

		for (const CourseData::Mover& mover : data.Movers)
		{
			files.insert(mover.File);
		}

		if (!extras.Things.empty())
		{
			files.insert(LooseFolder);
		}

		// The last ones first: they are the ones still on their way.
		for (auto file = files.rbegin(); file != files.rend(); ++file)
		{
			const Engine::ModelKit* kit = content.GetKit(*file);
			all = all && (kit || content.GetPendingCount() == 0); // One that cannot be read is no reason to wait.

			for (const Engine::ModelPiece& piece : all ? kit ? kit->Pieces : std::vector<Engine::ModelPiece>{} : std::vector<Engine::ModelPiece>{})
			{
				for (const Engine::MeshRendererPart& part : piece.Parts)
				{
					all = all && library.IsResident(part.Mesh);
					materials.insert(part.MaterialSet);
				}
			}
		}

		for (std::size_t film = 0; film < Films.size(); ++film)
		{
			for (int k = 1; k <= Films[film].second; ++k)
			{
				Engine::MaterialDesc desc;
				const std::string path = "Materials/" + data.Place + "/" + Films[film].first + " " + std::to_string(k) + ".swimmat";
				all = (content.GetMaterialDesc(path, desc) ? HasPictures(scene, desc) : content.GetPendingCount() == 0) && all;
			}
		}

		for (const std::string& path : { LooseMaterial(data.Place, false), LooseMaterial(data.Place, true) })
		{
			Engine::MaterialDesc desc;
			all = (extras.Things.empty() || (content.GetMaterialDesc(path, desc) ? HasPictures(scene, desc) : content.GetPendingCount() == 0)) && all;
		}

		for (const std::uint32_t set : materials)
		{
			const Engine::MaterialDesc* desc = all ? scene.GetRenderServices()->Materials->Find(set) : nullptr;
			all = all && (!desc || HasPictures(scene, *desc));
		}

		return all && content.GetPendingCount() == 0;
	}

	bool TrackScenery::Spawn(Engine::Scene& scene, double seconds)
	{
		if (!runtime)
		{
			return true;
		}

		Runtime& c = *runtime;
		const auto began = std::chrono::steady_clock::now();
		const auto late = [&] { return std::chrono::duration<double>(std::chrono::steady_clock::now() - began).count() > seconds; };

		if (HasRenderer(scene))
		{
			using Flags = Swim::Render::RenderObjectFlags;
			Engine::SceneContent& content = *scene.GetContent();
			const auto need = [&](const std::string& file)
			{
				if (!content.GetKit(file))
				{
					content.Finish(scene);
				}

				return content.GetKit(file);
			};
			const auto add = [&](const std::string& name, const Engine::Transform& transform, std::vector<Engine::MeshRendererPart> parts, bool shadows, bool fixed = true)
			{
				const entt::entity entity = scene.CreateEntity(name);
				scene.AddComponent<Engine::Transform>(entity, transform);
				Engine::MeshRenderer renderer;
				renderer.Parts = std::move(parts);
				renderer.Flags = Flags::Visible | (fixed ? Flags::Static : Flags::None) | (shadows ? Flags::CastShadows : Flags::None);
				scene.AddComponent<Engine::MeshRenderer>(entity, std::move(renderer));
				entities.push_back(entity);
			};
			const auto turned = [](const glm::vec3& at, float yaw)
			{
				Engine::Transform transform(at, glm::vec3(1.0f));
				transform.SetRotation(glm::angleAxis(yaw, glm::vec3(0, 1, 0)));
				return transform;
			};

			if (c.Pictures[0].empty())
			{
				for (std::size_t film = 0; film < Films.size(); ++film)
				{
					for (int k = 1; k <= Films[film].second; ++k)
					{
						c.Pictures[film].push_back(content.GetMaterial("Materials/" + data.Place + "/" + Films[film].first + " " + std::to_string(k) + ".swimmat"));
					}
				}
			}

			for (; c.Models < data.Models.size(); ++c.Models, c.Pieces = 0)
			{
				const CourseData::Model& model = data.Models[c.Models];
				const Engine::ModelKit* kit = need(model.File);

				for (; kit && c.Pieces < kit->Pieces.size(); ++c.Pieces)
				{
					if (late())
					{
						return false;
					}

					const Engine::ModelPiece& piece = kit->Pieces[c.Pieces];

					if (!piece.Parts.empty())
					{
						Engine::Transform transform = turned(model.At, model.Yaw);
						transform.SetPosition(transform.GetPosition() + transform.GetRotation() * glm::vec3(piece.Rest[3]));
						transform.SetRotation(transform.GetRotation() * glm::quat_cast(glm::mat3(piece.Rest)));
						add(piece.Name, transform, piece.Parts, CastsShadow(piece.Name));

						if (piece.Name.starts_with("Sea"))
						{
							seaSheet = entities.back();
						}
					}
				}
			}

			for (; c.Movers < data.Movers.size(); ++c.Movers)
			{
				if (late())
				{
					return false;
				}

				const CourseData::Mover& mover = data.Movers[c.Movers];
				const Engine::ModelKit* kit = need(mover.File);
				const Engine::ModelPiece* piece = kit ? kit->Find(mover.Node) : nullptr;

				for (int k = 0; piece && k < mover.What.Count; ++k)
				{
					add(mover.What.Name, Engine::Transform(mover.What.At, glm::vec3(1.0f)), piece->Parts, true, false);
					c.Parts.push_back({ c.Movers, k, entities.back() });
				}
			}

			if (!extras.Things.empty())
			{
				c.Smashed = need(LooseFolder);
				c.LoosePaint = content.GetMaterial(LooseMaterial(data.Place, false));
				c.PrintPaint = content.GetMaterial(LooseMaterial(data.Place, true));
			}

			for (; c.Smashed && c.Loose.size() < extras.Things.size();)
			{
				if (late())
				{
					return false;
				}

				const LooseThing& thing = extras.Things[c.Loose.size()];
				std::array<entt::entity, 2> parts{ entt::null, entt::null };
				const std::string name = LooseName(thing.Kind);

				for (std::size_t k = 0; k < parts.size(); ++k)
				{
					if (const Engine::ModelPiece* piece = c.Smashed->Find(k == 0 ? name : name + " Print"))
					{
						add(name, turned(thing.At, thing.Yaw), Painted(piece->Parts, k == 0 ? c.LoosePaint : c.PrintPaint), k == 0);
						parts[k] = entities.back();
					}
				}

				c.Loose.push_back(parts);
			}

			for (; c.ParkedCars < data.ParkedCars.size(); ++c.ParkedCars)
			{
				if (late())
				{
					return false;
				}

				const CourseData::Parked& car = data.ParkedCars[c.ParkedCars];
				const TrafficModel& model = GetTrafficModel(scene, car.Style);
				// On the bottom of its wheels, as its model file has them.
				const Engine::Transform transform = turned(car.Position - glm::vec3(0.0f, model.Bottom, 0.0f), car.Yaw);
				const std::uint32_t paint = GetTrafficMaterial(scene, car.Paint);
				add("Parked car", transform, { { model.Body, paint } }, true);
				const auto wheels = WheelPositions(car.Style);

				for (std::size_t w = 0; w < wheels.size(); ++w)
				{
					Engine::Transform wheel(transform.GetPosition() + transform.GetRotation() * wheels[w], glm::vec3(1.0f));
					wheel.SetRotation(transform.GetRotation() * glm::angleAxis(wheels[w].x < 0.0f ? glm::pi<float>() : 0.0f, glm::vec3(0, 1, 0)));
					add("Parked wheel", wheel, { { w < 2 ? model.WheelFront : model.WheelRear, paint } }, true);
				}
			}
		}

		for (; c.Lamps < data.Lamps.size(); ++c.Lamps)
		{
			const CourseData::Lamp& lamp = data.Lamps[c.Lamps];
			const entt::entity entity = scene.CreateEntity("Racing light");
			scene.AddComponent<Engine::Transform>(entity, Engine::Transform(lamp.Position, glm::vec3(1.0f)));
			Engine::Light light;
			light.Kind = Engine::LightKind::Point;
			light.Color = lamp.Color;
			light.Intensity = lamp.Intensity;
			light.Range = lamp.Range;
			scene.AddComponent<Engine::Light>(entity, light);
			entities.push_back(entity);
		}

		if (auto* world = scene.GetPhysicsWorld())
		{
			if (c.Colliders == 0)
			{
				physicsMaterial = world->CreateMaterial({ 0.9f, 0.8f, 0.05f });
				wallMaterial = world->CreateMaterial({ 0.15f, 0.1f, 0.1f });
			}

			while (c.Colliders < data.Colliders.size())
			{
				if (late())
				{
					return false;
				}

				const CourseData::Collider& collider = data.Colliders[c.Colliders++];
				Engine::ShapeDesc shape;

				if (collider.Points.empty())
				{
					shape.Type = Engine::ShapeType::Box;
					shape.Box.HalfExtents = collider.Half;
				}
				else
				{
					shape.Type = Engine::ShapeType::ConvexMesh;
					shape.Mesh.ConvexPoints = collider.Points;
				}

				const auto shapeHandle = world->CreateShape(shape, collider.Wall ? wallMaterial : physicsMaterial);

				if (!shapeHandle)
				{
					continue;
				}

				Engine::BodyDesc body;
				body.Motion = Engine::MotionType::Static;
				body.Shape = shapeHandle;
				body.Pose.Position = collider.Centre;
				body.Collision.Layer = collider.Layer;
				body.UserData = collider.Tag;
				shapes.push_back(shapeHandle);
				bodies.push_back(world->CreateBody(body));
			}
		}

		return true;
	}

	float TrackScenery::ShowStart(int stunt) const
	{
		float first = -2.0f;

		for (const CourseData::Mover& mover : data.Movers)
		{
			first = mover.What.Cue == stunt ? std::min(first, mover.What.Begin) : first;
		}

		for (const SceneryBurst& burst : data.Bursts)
		{
			first = burst.Cue == stunt ? std::min(first, burst.At) : first;
		}

		return first;
	}

	void TrackScenery::Show(int stunt, float seconds)
	{
		if (!runtime)
		{
			return;
		}

		Runtime& c = *runtime;

		if (c.Playing != stunt || seconds < c.Clock - 1.0f)
		{
			c.Playing = stunt;
			c.Heard = seconds - 0.05f;
		}

		c.Clock = seconds;
		c.Asked = true;

		for (const SceneryBurst& burst : data.Bursts)
		{
			if (burst.Cue == stunt && burst.At > c.Heard && burst.At <= seconds)
			{
				c.Thrown.push_back(burst);
			}
		}

		c.Heard = seconds;
	}

	void TrackScenery::SetBroken(Engine::Scene& scene, int thing, bool broken)
	{
		if (!runtime || thing < 0 || thing >= static_cast<int>(runtime->Loose.size()))
		{
			return;
		}

		const auto& parts = runtime->Loose[static_cast<std::size_t>(thing)];

		for (std::size_t k = 0; k < parts.size(); ++k)
		{
			if (scene.GetRegistry().valid(parts[k]))
			{
				scene.GetRegistry().patch<Engine::MeshRenderer>(parts[k], [&](Engine::MeshRenderer& renderer)
					{
						using Flags = Swim::Render::RenderObjectFlags;
						renderer.Flags = broken ? Flags::None : k == 0 ? Flags::Visible | Flags::Static | Flags::CastShadows : Flags::Visible | Flags::Static;
					});
			}
		}
	}

	std::vector<Engine::MeshRendererPart> TrackScenery::GetPiece(int piece) const
	{
		const Engine::ModelPiece* found = runtime && runtime->Smashed ? runtime->Smashed->Find("Piece " + std::to_string(piece + 1)) : nullptr;
		return found ? Painted(found->Parts, runtime->LoosePaint) : std::vector<Engine::MeshRendererPart>();
	}

	std::vector<SceneryBurst> TrackScenery::TakeBursts()
	{
		return runtime ? std::exchange(runtime->Thrown, {}) : std::vector<SceneryBurst>();
	}

	// Everything in the scene that shows the first picture of a film, whoever put it there.
	void TrackScenery::FindPictures(Engine::Scene& scene)
	{
		Runtime& c = *runtime;
		auto& registry = scene.GetRegistry();

		if (const std::size_t count = registry.storage<Engine::MeshRenderer>().size(); c.Pictures[0].empty() || count == c.Searched)
		{
			return;
		}
		else
		{
			c.Searched = count;
		}

		std::set<entt::entity> known;

		for (const Runtime::Flicker& flicker : c.Flickers)
		{
			known.insert(flicker.Entity);
		}

		for (const auto [entity, renderer] : registry.view<Engine::MeshRenderer>().each())
		{
			for (std::size_t part = 0; part < renderer.Parts.size() && !known.contains(entity); ++part)
			{
				for (std::size_t film = 0; film < Films.size(); ++film)
				{
					if (renderer.Parts[part].MaterialSet == c.Pictures[film].front())
					{
						// The rows of a crowd do not all jump at once.
						const int offset = film == 2 ? static_cast<int>(c.Flickers.size()) * 3 : 0;
						c.Flickers.push_back({ entity, part, film, offset });
					}
				}
			}
		}
	}

	void TrackScenery::Animate(Engine::Scene& scene, float dt)
	{
		if (!runtime)
		{
			return;
		}

		Runtime& c = *runtime;
		c.Time += dt;
		auto& registry = scene.GetRegistry();
		const int picture = static_cast<int>(c.Time * 9.0) % (ScreenFrames * ArrowFrames * CrowdFrames);

		if (picture != c.Picture)
		{
			c.Picture = picture;
			FindPictures(scene);

			for (const Runtime::Flicker& what : c.Flickers)
			{
				if (registry.valid(what.Entity))
				{
					const std::vector<std::uint32_t>& pictures = c.Pictures[what.Of];
					registry.patch<Engine::MeshRenderer>(what.Entity,
						[&](Engine::MeshRenderer& renderer) { renderer.Parts[what.Part].MaterialSet = pictures[static_cast<std::size_t>(picture + what.Offset) % pictures.size()]; });
				}
			}
		}

		if (!c.Asked)
		{
			c.Playing = -1;
		}

		c.Asked = false;

		for (Runtime::Moving& part : c.Parts)
		{
			if (!registry.valid(part.Entity))
			{
				continue;
			}

			const CourseData::Mover& mover = data.Movers[part.Mover];
			const SceneryMotion& what = mover.What;

			if (what.Cue >= 0)
			{
				const float at = (c.Clock - what.Begin - (part.Index > 0 ? what.Lag : 0.0f) - what.Gap * static_cast<float>(part.Index)) / what.Step;
				const int last = static_cast<int>(mover.Line.size()) - 1;
				const bool on = c.Playing == what.Cue && at >= 0.0f && at < static_cast<float>(last);

				if (on != part.Shown)
				{
					part.Shown = on;
					registry.patch<Engine::MeshRenderer>(part.Entity,
						[&](Engine::MeshRenderer& renderer)
						{ renderer.Flags = on ? Swim::Render::RenderObjectFlags::Visible | Swim::Render::RenderObjectFlags::CastShadows : Swim::Render::RenderObjectFlags::None; });
				}

				if (!on)
				{
					continue;
				}

				const std::size_t k = static_cast<std::size_t>(at);
				const float t = at - static_cast<float>(k);
				glm::quat turn = glm::angleAxis(what.Yaw, glm::vec3(0, 1, 0));

				if (!what.Fixed)
				{
					const auto way = [&](std::size_t n) { return mover.Line[std::min(n + 1, mover.Line.size() - 1)] - mover.Line[n > 0 ? n - 1 : 0]; };
					glm::vec3 ahead = glm::mix(way(k), way(k + 1), t);

					if (glm::dot(what.Facing, what.Facing) > 0.5f)
					{
						ahead = what.Facing * glm::length(glm::vec2(ahead.x, ahead.z)) + glm::vec3(0, ahead.y, 0);
					}

					if (glm::length(ahead) > 1e-4f)
					{
						ahead = glm::normalize(ahead);
						turn = glm::angleAxis(std::atan2(-ahead.x, -ahead.z), glm::vec3(0, 1, 0)) * glm::angleAxis(std::asin(std::clamp(ahead.y, -1.0f, 1.0f)), glm::vec3(1, 0, 0));
					}
				}

				if (!what.Turns.empty())
				{
					turn = turn * glm::angleAxis(glm::mix(what.Turns[k], what.Turns[k + 1], t), what.Axis);
				}
				else if (what.Spin != 0.0f)
				{
					turn = turn * glm::angleAxis(std::fmod(at * what.Step * what.Spin, glm::two_pi<float>()), what.Axis);
				}

				auto& transform = registry.get<Engine::Transform>(part.Entity);
				transform.SetPosition(glm::mix(mover.Line[k], mover.Line[k + 1], t));
				transform.SetRotation(turn);
				// Nothing is there from one picture to the next: it grows in, far away or under water.
				const float in = std::min(at, static_cast<float>(last) - at) * what.Step / 0.35f;
				transform.SetScale(glm::vec3(std::max(glm::smoothstep(0.0f, 1.0f, in), 0.02f)));
				continue;
			}

			glm::vec3 at = what.At;
			glm::quat turn = glm::angleAxis(what.Yaw, glm::vec3(0, 1, 0));

			if (mover.Line.size() > 1 && what.Speed != 0.0f)
			{
				// Where it is now. The ones that run from end to end wait out of sight for the last of
				// them, then start again.
				const float length = mover.Along.back();
				const float lap = what.Closed ? length : length + what.Gap * static_cast<float>(what.Count);
				float along = static_cast<float>(std::fmod(c.Time * what.Speed + 0.31 * lap, static_cast<double>(lap))) - what.Gap * static_cast<float>(part.Index);
				along = what.Closed && along < 0.0f ? along + length : along;
				along = std::clamp(along, 0.0f, length);
				const std::size_t k = std::min(static_cast<std::size_t>(std::max<std::ptrdiff_t>(std::upper_bound(mover.Along.begin(), mover.Along.end(), along) - mover.Along.begin(), 1)), mover.Line.size() - 1);
				const float span = std::max(mover.Along[k] - mover.Along[k - 1], 1e-3f);
				const auto along2 = [&](std::size_t n)
				{
					const std::size_t from = n > 0 ? n - 1 : 0;
					const std::size_t to = std::min(n + 1, mover.Line.size() - 1);
					return mover.Line[to] - mover.Line[from];
				};
				const float t = (along - mover.Along[k - 1]) / span;
				at = glm::mix(mover.Line[k - 1], mover.Line[k], t);
				glm::vec3 ahead = glm::mix(glm::normalize(along2(k - 1)), glm::normalize(along2(k)), t);
				ahead.y = what.Upright ? 0.0f : ahead.y;

				if (glm::length(glm::vec2(ahead.x, ahead.z)) > 1e-3f)
				{
					ahead = glm::normalize(ahead);
					turn = glm::angleAxis(std::atan2(-ahead.x, -ahead.z), glm::vec3(0, 1, 0)) * glm::angleAxis(std::asin(std::clamp(ahead.y, -1.0f, 1.0f)), glm::vec3(1, 0, 0));
				}
			}

			at.y += what.Lift + what.Bob * std::sin(static_cast<float>(std::fmod(c.Time * 0.7, 6.283185307179586)) + what.At.x);

			if (what.Spin != 0.0f)
			{
				turn = turn * glm::angleAxis(static_cast<float>(std::fmod(c.Time * what.Spin, 6.283185307179586)), what.Axis);
			}

			auto& transform = registry.get<Engine::Transform>(part.Entity);
			transform.SetPosition(at);
			transform.SetRotation(turn);
		}
	}

	void TrackScenery::Destroy(Engine::Scene& scene)
	{
		auto& registry = scene.GetRegistry();

		for (const entt::entity entity : entities)
		{
			if (registry.valid(entity))
			{
				scene.DestroyEntity(entity);
			}
		}

		entities.clear();
		seaSheet = entt::null;

		if (runtime)
		{
			runtime = std::make_unique<Runtime>();
		}

		if (auto* world = scene.GetPhysicsWorld())
		{
			for (const auto body : bodies)
			{
				world->DestroyBody(body);
			}

			for (const auto shape : shapes)
			{
				world->DestroyShape(shape);
			}

			if (physicsMaterial)
			{
				world->DestroyMaterial(physicsMaterial);
			}

			if (wallMaterial)
			{
				world->DestroyMaterial(wallMaterial);
			}
		}

		bodies.clear();
		shapes.clear();
		physicsMaterial = {};
		wallMaterial = {};
	}

	void TrackScenery::Release(Engine::SceneContent& content)
	{
		if (!data.Place.empty())
		{
			for (const char* folder : { "Models/", "Materials/", "Textures/" })
			{
				content.Release(folder + data.Place + "/");
			}
		}
	}

} // namespace TakedownRush

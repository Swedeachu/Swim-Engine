#include "CourseBuilder.h"

#include "Engine/Components/MeshRenderer.h"
#include "Engine/Components/Transform.h"
#include "Engine/Platform/FileSystem.h"
#include "Engine/Platform/Thread.h"
#include "Engine/Runtime/LoadingScreen.h"
#include "Engine/Systems/Project/ProjectFiles.h"
#include "Engine/Systems/Renderer/Runtime/MaterialLibrary.h"
#include "Engine/Systems/Renderer/Runtime/MeshLibrary.h"
#include "Engine/Systems/Renderer/Runtime/ProceduralMeshes.h"
#include "Engine/Systems/Renderer/Runtime/RenderServices.h"
#include "Engine/Systems/Scene/Scene.h"
#include "Engine/Systems/SceneFile/SceneContent.h"
#include "Engine/Systems/SceneFile/SceneDocument.h"
#include "Racing/CourseAudit.h"
#include "Racing/CourseData.h"
#include "Racing/CourseScene.h"
#include "Racing/RaceFiles.h"
#include "Racing/RaceTypes.h"

#include <algorithm>
#include <iostream>

namespace TakedownRush
{

	namespace
	{

		constexpr double QuietSeconds = 0.35; // Until nobody drags any more.
		constexpr double LookSeconds = 1.0;	  // How often a course that has changed looks for new models.
		constexpr double SliceSeconds = 0.003; // A frame, on the main thread.
		constexpr float RoadLift = 0.12f;	   // Over the road that was made.

		// The roads as plain strips with bright edges, all in one mesh.
		Swim::Assets::MeshAsset MakeStrip(const Track& track)
		{
			Engine::ProceduralMeshes::MeshData mesh;
			const auto strip = [&](const TrackPath& path, float from, float to, float lift)
			{
				const std::size_t count = path.Samples.size();

				for (std::size_t i = 0; i < count; ++i)
				{
					const TrackSample& s = path.Samples[i];
					const glm::vec3 right = glm::normalize(glm::cross(s.Forward, s.Up));

					for (const float side : { from, to })
					{
						const glm::vec3 at = s.Position + right * (side * s.HalfWidth) + s.Up * (RoadLift + lift);
						mesh.AddVertex({ at.x, at.y, at.z }, { s.Up.x, s.Up.y, s.Up.z }, { side, 0.0f });
					}
				}
			};
			const auto fill = [&](std::uint32_t first, std::size_t count, bool closed)
			{
				for (std::uint32_t i = 0; i + (closed ? 0 : 1) < count; ++i)
				{
					const std::uint32_t a = first + i * 2;
					const std::uint32_t b = first + ((i + 1) % static_cast<std::uint32_t>(count)) * 2;
					mesh.AddQuad(a, a + 1, b + 1, b);
				}
			};

			for (int p = 0; p < track.GetPathCount(); ++p)
			{
				const TrackPath& path = track.GetPath(p);
				const auto first = static_cast<std::uint32_t>(mesh.Vertices.size());
				strip(path, -1.0f, 1.0f, 0.0f);
				fill(first, path.Samples.size(), p == 0);
			}

			return Engine::ProceduralMeshes::ToMeshAsset(mesh);
		}

	} // namespace

	CoursePreview::CoursePreview(const Engine::TypeContext& context) : scene(context.Target), path(context.ScenePath)
	{

		if (context.Content && context.Content->GetFiles()) // Not yet while a project opens.
		{
			SetRaceFiles(context.Content->GetFiles(), &context.Content->GetData());
		}

		CourseLoader::Drop(scene); // One course at a time is enough for the graphics card.
	}

	CoursePreview::~CoursePreview()
	{
		roadTask.Stop();
		madeTask.Stop();
	}

	void CoursePreview::Read(const Engine::SceneDocument& document)
	{
		error.clear();
		courseEntity = 0;

		for (const Engine::EntityRecord& record : document.GetEntities())
		{
			if (record.Find("Race Course"))
			{
				courseEntity = record.Id;
				break;
			}
		}

		if (courseEntity == 0)
		{
			wanted.reset(); // Another kind of scene, or an empty one.
			return;
		}

		std::string wrong;
		Design design = ReadCourse(document, wrong);

		if (design)
		{
			design->File = path;
		}

		if (design && wrong.empty())
		{
			wrong = CheckRoutes(*design);
		}

		if (!design || !wrong.empty())
		{
			error = wrong; // What is shown stays: it is most likely half way to something that works.
			return;
		}

		courseWidth = 2.0f * (static_cast<float>(design->Theme.LanesPerSide) * design->Theme.LaneWidth + 3.6f);

		if (wanted && IsSameCourse(*design, *wanted, false))
		{
			return;
		}

		if (!wanted || !IsSameCourse(*design, *wanted, true))
		{
			quiet = wanted ? 0.0 : QuietSeconds;
		}

		wanted = std::move(design);
	}

	void CoursePreview::Update(const Engine::SceneDocument& document, std::uint64_t revision, double dt)
	{
		if (revision != readRevision)
		{
			readRevision = revision;
			Read(document);
		}

		if (!wanted)
		{
			if (shown || looked || road)
			{
				HideRoad();
				Free(shown);
				road.reset();
				looked.reset();
				raceLook.Remove(scene);
				look.Leave(scene);
			}

			return;
		}

		// The road, at once and each time something moved. One is made at a time; the last wins.
		const Design& newest = roadTask.IsActive() ? roadMaking : road ? road->From : nullptr;

		if (!roadTask.IsActive() && (!newest || !IsSameCourse(*newest, *wanted, true)))
		{
			roadMaking = wanted;
			roadTask.Start("Course road",
				[from = wanted](const std::atomic<bool>&)
				{
					auto made = std::make_unique<Road>();
					made->From = from;
					made->Track.Generate(*from);
					made->Mesh = MakeStrip(made->Track);
					made->Problems = AuditCourse(made->Track).Problems;
					return made;
				});
		}

		if (roadTask.IsReady())
		{
			try
			{
				road = roadTask.Take();
				ShowRoad();
			}
			catch (const std::exception& problem)
			{
				error = problem.what();
				road = std::make_unique<Road>();
				road->From = roadMaking; // Not tried again before something changes.
				HideRoad();
			}
		}

		UpdateMade(dt);

		if (relook || looked != wanted)
		{
			ApplyLook(*wanted);
			looked = wanted;
			relook = false;
		}

		const Engine::GameGraphics::FrameScope graphics(scene);
		raceLook.Update(scene, static_cast<float>(GetMotion(dt)));

		if (shown)
		{
			shown->Scenery.Animate(scene, static_cast<float>(GetMotion(dt)));
		}
	}

	void CoursePreview::UpdateMade(double dt)
	{
		quiet += dt;
		sinceLook += dt;

		if (madeTask.IsReady())
		{
			auto made = madeTask.Take();

			if (IsSameCourse(*made->From, *wanted, true))
			{
				Free(next);
				next = std::move(made);
			}

			return;
		}

		if (madeTask.IsActive())
		{
			return;
		}

		if (next)
		{
			if (!next->Scenery.Prepare(scene))
			{
				return;
			}

			if (!next->Scenery.Spawn(scene, SliceSeconds))
			{
				return;
			}

			Free(shown);
			shown = std::move(next);
			relook = true; // The sea and the weather are its own.
			ShowRoad();
			return;
		}

		const bool same = shown && IsSameCourse(*shown->From, *wanted, true);

		if (quiet < QuietSeconds || (same && !shown->Scenery.IsStale() && shown->Problem.empty()))
		{
			return;
		}

		if (same)
		{
			// Made anew by now?
			if (sinceLook < LookSeconds)
			{
				return;
			}

			sinceLook = 0.0;
			const auto bytes = GetRaceFiles() ? GetRaceFiles()->Read("Assets/" + GetCourseDataPath(*wanted, 0)) : std::nullopt;

			if (!bytes || GetMadeFrom(*bytes) == shown->Scenery.Data().Design)
			{
				return;
			}

			if (Engine::SceneContent* content = scene.GetContent())
			{
				for (const CourseData::Model& model : shown->Scenery.Data().Models)
				{
					content->Reload(model.File);
				}

				for (const CourseData::Mover& mover : shown->Scenery.Data().Movers)
				{
					content->Reload(mover.File);
				}
			}
		}

		madeTask.Start("Course preview",
			[from = wanted](const std::atomic<bool>&)
			{
				Swim::Platform::SetCurrentThreadBackground();
				auto made = std::make_unique<Made>();
				made->From = from;

				try
				{
					made->Track.Generate(*from);
					made->Scenery.Load(made->Track, 0, false);
				}
				catch (const std::exception& problem)
				{
					made->Problem = problem.what();
				}

				return made;
			});
	}

	void CoursePreview::ApplyLook(const CourseDesign& design)
	{
		if (looked)
		{
			raceLook.Remove(scene);
		}
		else
		{
			look.Enter(scene);
		}

		const Engine::GameGraphics::FrameScope graphics(scene);
		static const TrackScenery none;
		raceLook.Apply(scene, design.Theme, shown ? shown->Scenery : none);
	}

	void CoursePreview::ShowRoad()
	{
		HideRoad();
		auto* render = scene.GetRenderServices();

		const bool made = shown && shown->Problem.empty() && !shown->Scenery.IsStale() && IsSameCourse(*shown->From, *wanted, true);

		if (made || !render || !render->HasRenderer() || !road || road->Mesh.VertexBytes.empty())
		{
			return;
		}

		if (roadMaterial == 0)
		{
			Engine::MaterialDesc desc;
			desc.Name = "Course road";
			desc.BaseColor = { 0.02f, 0.05f, 0.09f, 1.0f };
			desc.Emissive = { 0.0f, 0.10f, 0.28f };
			desc.Roughness = 0.8f;
			desc.DoubleSided = true;
			roadMaterial = render->Materials->GetOrCreate(desc);
		}

		roadMesh = "Racing/Preview/Road" + std::to_string(roads++ % 3);
		const auto mesh = render->Meshes->Register(roadMesh, road->Mesh);
		roadEntity = scene.CreateEntity("Course road");
		scene.AddComponent<Engine::Transform>(roadEntity, Engine::Transform());
		Engine::MeshRenderer renderer;
		renderer.Parts = { { mesh, roadMaterial } };
		renderer.Flags = Swim::Render::RenderObjectFlags::Visible;
		scene.AddComponent<Engine::MeshRenderer>(roadEntity, std::move(renderer));
	}

	void CoursePreview::HideRoad()
	{
		if (scene.IsValid(roadEntity))
		{
			scene.DestroyEntity(roadEntity);

			if (auto* render = scene.GetRenderServices(); render && render->HasRenderer())
			{
				render->Meshes->Unregister(roadMesh);
			}
		}

		roadEntity = entt::null;
	}

	void CoursePreview::Free(std::unique_ptr<Made>& course)
	{
		if (course)
		{
			course->Scenery.Destroy(scene);
		}

		course.reset();
	}

	void CoursePreview::Leave()
	{
		roadTask.Stop();
		madeTask.Stop();
		HideRoad();
		Free(next);

		if (looked)
		{
			raceLook.Remove(scene);
		}

		Free(shown);

		if (looked)
		{
			look.Leave(scene);
			looked.reset();
		}
	}

	std::string CoursePreview::GetStatus() const
	{
		if (!wanted || !error.empty())
		{
			return {};
		}

		if (!shown)
		{
			return "Reading the course";
		}

		if (!shown->Problem.empty() || shown->Scenery.IsStale() || !IsSameCourse(*shown->From, *wanted, true))
		{
			return "The course is not as its models were made: save the scene, then Build > Make Assets";
		}

		return {};
	}

	std::vector<std::string> CoursePreview::GetProblems() const
	{
		if (!error.empty())
		{
			return { error };
		}

		return wanted && road ? road->Problems : std::vector<std::string>();
	}

	std::optional<float> CoursePreview::GetGround(float x, float z) const
	{
		const Track* track = road && road->Track.GetRoadCount() > 0 ? &road->Track : shown ? &shown->Track : nullptr;

		if (track)
		{
			float halfWidth = 0.0f;
			float height = 0.0f;

			if (track->DistanceToRoad({ x, 0.0f, z }, &halfWidth, &height) <= halfWidth)
			{
				return height;
			}
		}

		return shown && shown->Problem.empty() ? std::optional(shown->Scenery.GroundHeight(x, z)) : std::nullopt;
	}

	float CoursePreview::GetSplineWidth(std::uint64_t entity) const { return entity != 0 && entity == courseEntity ? courseWidth : 0.0f; }

	// --- Played -----------------------------------------------------------------------

	CourseRace::CourseRace(const Engine::TypeContext& context)
		: scene(context.Target), content(context.Content), number(Engine::GetFileNumber(context.ScenePath))
	{
		if (content && content->GetFiles())
		{
			SetRaceFiles(content->GetFiles(), &content->GetData()); // They may have been saved since.

			if (const std::string wrong = ReloadCars(); !wrong.empty())
			{
				std::cerr << "[Racing] " << wrong << '\n';
			}
		}
	}

	void CourseRace::Update(const Engine::SceneDocument& document, std::uint64_t, double)
	{
		if (started || !HasCourse(document))
		{
			return;
		}

		started = true;
		std::string error;
		auto course = ReadCourse(document, error);
		const int slot = number >= 0 && number < TrackCount ? number : 0;

		if (course)
		{
			error = SetCourse(slot, std::move(course), std::make_shared<const Engine::SceneDocument>(document));
		}

		if (error.empty())
		{
			try
			{
				Track track;
				track.Generate(GetCourse(slot));
				TrackScenery().Load(track, 0);
			}
			catch (const std::exception& problem)
			{
				error = problem.what();
			}
		}

		if (!error.empty())
		{
			std::cerr << "[Racing] This course cannot be raced on: " << error << '\n';
			return;
		}

		const RaceRules rules = ReadRules(document);
		Session& session = CurrentSession();
		session.Track = slot;
		session.Route = 0;
		session.Cup.On = false;
		session.Laps = rules.Laps;
		session.Opponents = rules.Opponents;
		session.TakedownTarget = rules.TakedownTarget;
		session.TrafficDensity = rules.Traffic;
		Engine::LoadingScreen::CoverAtOnce();
		scene.DispatchCommand("load RacingRace");
	}

} // namespace TakedownRush

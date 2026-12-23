#include "Game/Racing/Showreel.h"

#include "Engine/Components/MeshRenderer.h"
#include "Engine/Jobs/BackgroundTask.h"
#include "Engine/Components/Transform.h"
#include "Engine/Platform/FileSystem.h"
#include "Engine/Platform/Thread.h"
#include "Engine/Runtime/UiRuntime.h"
#include "Engine/Systems/Camera/CameraSystem.h"
#include "Engine/Systems/Renderer/Runtime/MaterialLibrary.h"
#include "Engine/Systems/Renderer/Runtime/MeshLibrary.h"
#include "Engine/Systems/Renderer/Runtime/RenderServices.h"
#include "Engine/Systems/Renderer/Runtime/RenderSettings.h"
#include "Engine/Systems/Scene/Scene.h"
#include "Game/Racing/CarModel.h"
#include "Game/Racing/RaceCommands.h"
#include "Game/Racing/RacingTextures.h"
#include "Game/Racing/RacingWork.h"
#include "Game/Racing/SceneryProps.h"
#include "Game/Racing/TrackScenery.h"
#include "Game/Racing/UvMesh.h"

#include <glm/gtc/constants.hpp>
#include <glm/gtc/quaternion.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <string>

namespace Game::Racing
{

	namespace
	{

		constexpr float HeroSpeed = 70.0f; // m/s: about 250 km/h.
		constexpr float LaneWidth = 3.6f;
		constexpr float RoadHalf = 7.2f;
		constexpr float KerbWidth = 4.5f;
		constexpr float FrontX = RoadHalf + KerbWidth; // Building fronts.
		constexpr float TileLength = 24.0f;
		constexpr int TileCount = 46;
		constexpr float Ring = TileLength * static_cast<float>(TileCount);
		constexpr float Behind = 480.0f; // Tiles further behind the car than this leap ahead: as far as a camera facing the car sees.
		constexpr int TrafficCount = 11;
		constexpr float Lanes[4] = { -1.5f * LaneWidth, -0.5f * LaneWidth, 0.5f * LaneWidth, 1.5f * LaneWidth };
		constexpr float LoadingShot = 10.0f;
		constexpr float TitleShot = 5.5f;

		enum Shot
		{
			FrontLow,
			Side,
			HighChase,
			LowRear,
			Orbit,
			Wheel,
			TopDown,
			HighSide,
			Close, // Procedural: a close angle on the car (see Plan).
			ShotCount
		};

		// No far or high shots (the helicopter and high chase stay in the code, unused): the car fills the frame.
		constexpr int LoadingShots[] = { FrontLow, Side, LowRear, Orbit, Wheel, Close, Close, Close, Close };
		// Lanes keep their own pace, so traffic never runs through traffic in the same lane.
		constexpr float LaneSpeeds[4] = { 22.0f, 17.0f, 24.0f, 18.5f };

		float Noise(float t, float seed)
		{
			return 0.5f * std::sin(t * 13.1f + seed) + 0.3f * std::sin(t * 23.7f + seed * 2.3f) + 0.2f * std::sin(t * 41.3f + seed * 4.1f);
		}

		std::uint32_t Hash(std::uint32_t a, std::uint32_t b)
		{
			std::uint32_t h = a * 0x9e3779b1u ^ (b + 0x7f4a7c15u + (a << 6) + (a >> 2));
			h ^= h >> 15;
			h *= 0x2c1b3c6du;
			h ^= h >> 12;
			return h;
		}

		// Which facade quadrants an environment's streets are lined with (glass tower 0, brick 1,
		// stucco 2, eastern timber 3), and how tall they get (in 14 m storeys).
		void Streetscape(Scenery kind, int& styleA, int& styleB, int& tallest)
		{
			switch (kind)
			{
			case Scenery::City:
			case Scenery::Freeway:
				styleA = 0, styleB = 1, tallest = 3;
				return;
			case Scenery::Harbor:
			case Scenery::Refinery:
				styleA = 1, styleB = 1, tallest = 2;
				return;
			case Scenery::Eastern:
				styleA = 3, styleB = 3, tallest = 2;
				return;
			case Scenery::Tropical:
			case Scenery::Italian:
				styleA = 2, styleB = 2, tallest = 2;
				return;
			case Scenery::Canyon:
				styleA = 2, styleB = 1, tallest = 1;
				return;
			case Scenery::Alpine:
			case Scenery::Forest:
				styleA = 1, styleB = 2, tallest = 1;
				return;
			}

			styleA = 0, styleB = 1, tallest = 3;
		}

		// Places lined with houses; the others get their own trees, rocks and works.
		bool IsStreet(Scenery kind) { return kind == Scenery::City || kind == Scenery::Eastern || kind == Scenery::Freeway; }

		struct LandscapeMeshes
		{
			UvMesh Facade;
			UvMesh Rock;
			UvMesh Leaf;
			FlatMesh Flat;
		};

		// Ready to publish, the land's material last: once that is there, all of it is.
		struct LandscapeParts
		{
			std::vector<PreparedMaterial> Materials;
			std::vector<PreparedMesh> Meshes;
		};

		LandscapeParts MakeLandscape(const std::string& prefix, const TrackTheme& theme)
		{
			LoadTimer timer("loading place, made");
			LandscapeParts out;
			out.Materials = PrepareLandscape(prefix, theme);
			std::reverse(out.Materials.begin(), out.Materials.end());
			timer.Mark("materials");

			for (int k = 0; k < RoadsideVariants; ++k)
			{
				LandscapeMeshes tile;
				UvMesh unused;
				PropSink sink;
				sink.Flat = [&](const glm::vec3&) -> FlatMesh& { return tile.Flat; };
				sink.Facade = [&](const glm::vec3&) -> UvMesh& { return tile.Facade; };
				sink.Rock = [&](const glm::vec3&) -> UvMesh& { return tile.Rock; };
				sink.Leaf = [&](const glm::vec3&) -> UvMesh& { return tile.Leaf; };
				sink.Sign = sink.Crowd = sink.Screen = [&](const glm::vec3&) -> UvMesh& { return unused; };
				sink.Move = [](SceneryMover&&) {};
				sink.Burst = [](const SceneryBurst&) {};
				sink.Light = [](const glm::vec3&, const glm::vec3&, float, float) { return false; };
				sink.Ground = [](float, float) { return 0.0f; };
				sink.Clear = [](const glm::vec3&, float) { return true; };
				BuildRoadside(theme.Kind, k, sink);
				tile.Flat.SmoothNormals(38.0f);
				const std::string name = prefix + std::to_string(k);

				for (const auto& [letter, uv] : { std::pair{ "f", &tile.Facade }, std::pair{ "r", &tile.Rock }, std::pair{ "l", &tile.Leaf } })
				{
					if (!uv->Empty())
					{
						out.Meshes.push_back({ name + letter, Engine::ProceduralMeshes::ToMeshAsset(uv->ToMeshData()) });
					}
				}

				if (tile.Flat.TriangleCount() > 0)
				{
					out.Meshes.push_back(PrepareMesh(name + "p", tile.Flat, 2.4f));
				}
			}

			return out;
		}

		std::string PlacePrefix(Scenery kind) { return "Reel/" + std::to_string(static_cast<int>(kind)) + "/"; }

		// The places beside the road, one made at a time.
		struct LandscapeJob
		{
			int Kind = -1;
			Swim::Jobs::BackgroundTask<LandscapeParts> Task;
			LandscapeParts Made; // Of Kind, not all published yet.
			bool Publishing = false;
			TrackTheme Theme{}; // Of Kind.
			// On their way to the GPU, of any place, each with its kind.
			std::vector<std::pair<int, MeshHandle>> Meshes;
			std::vector<std::pair<int, TextureHandle>> Textures;
			std::uint64_t Serial = 0; // Of the UI (and renderer) they went to.

			bool Busy() const { return Task.IsActive() || Publishing; }
		};

		LandscapeJob& LandscapeWork()
		{
			static LandscapeJob job;
			static const bool stops = (AtShutdown([] { job.Task.Stop(); }), true);
			(void)stops;
			return job;
		}

		bool PlaceRegistered(Engine::RenderServices& render, Scenery kind)
		{
			return IsStreet(kind) || render.Materials->FindByName(PlacePrefix(kind) + "land") != 0; // 0: there is none.
		}

		// Goes on making and publishing a place. True once all of it can be drawn.
		bool WarmPlace(Engine::RenderServices& render, const TrackTheme& theme, double seconds = 0.002)
		{
			LandscapeJob& job = LandscapeWork();
			const int kind = static_cast<int>(theme.Kind);

			// Another renderer has none of what the last one was given.
			if (const std::uint64_t serial = render.Ui ? render.Ui->GetSerial() : 0; serial != job.Serial)
			{
				job.Serial = serial;
				job.Meshes.clear();
				job.Textures.clear();

				if (job.Publishing)
				{
					job.Publishing = false;
					job.Made = {};
				}
			}
			const auto start = std::chrono::steady_clock::now();
			const auto spent = [&] { return std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count() > seconds; };

			if (!PlaceRegistered(render, theme.Kind))
			{
				if (job.Kind != kind || !job.Busy())
				{
					job.Task.Stop();
					job.Made = {};
					job.Publishing = false;
					job.Kind = kind;
					job.Theme = theme;
					job.Task.Start("Racing loading place",
						[prefix = PlacePrefix(theme.Kind), theme](const std::atomic<bool>&)
						{
							Swim::Platform::SetCurrentThreadBackground();
							return MakeLandscape(prefix, theme);
						});
				}

				if (!job.Publishing)
				{
					if (!job.Task.IsReady())
					{
						return false;
					}

					job.Made = job.Task.Take();
					job.Publishing = true;
				}

				while (!spent() && (!job.Made.Meshes.empty() || !job.Made.Materials.empty()))
				{
					if (!job.Made.Meshes.empty())
					{
						PreparedMesh& mesh = job.Made.Meshes.back();
						job.Meshes.emplace_back(kind, render.Meshes->Register(mesh.Name, std::move(mesh.Asset)));
						job.Made.Meshes.pop_back();
						continue;
					}

					PreparedMaterial material = std::move(job.Made.Materials.front());
					job.Made.Materials.erase(job.Made.Materials.begin());
					const std::string name = material.Desc.Name;
					RegisterMaterial(render, std::move(material));

					for (const char* part : { "/color", "/surface", "/emissive", "/normal" })
					{
						if (const auto texture = render.Meshes->FindTexture(name + part))
						{
							job.Textures.emplace_back(kind, texture);
						}
					}
				}

				if (!job.Made.Meshes.empty() || !job.Made.Materials.empty())
				{
					return false;
				}

				job.Publishing = false;
			}

			std::erase_if(job.Meshes, [&](const auto& mesh) { return render.Meshes->IsResident(mesh.second); });
			std::erase_if(job.Textures, [&](const auto& texture) { return render.Meshes->IsResident(texture.second); });
			// Its own only: the next place may be on its way already.
			const auto its = [&](const auto& item) { return item.first == kind; };
			return std::ranges::none_of(job.Meshes, its) && std::ranges::none_of(job.Textures, its);
		}

		// All of it can be drawn now.
		bool PlaceThere(Engine::RenderServices& render, Scenery kind)
		{
			const LandscapeJob& job = LandscapeWork();
			const auto its = [&](const auto& item) { return item.first == static_cast<int>(kind); };
			return PlaceRegistered(render, kind) && std::ranges::none_of(job.Meshes, its) && std::ranges::none_of(job.Textures, its);
		}

		const TrackScenery& NoScenery()
		{
			static const TrackScenery none;
			return none;
		}

	} // namespace

	std::vector<PreparedMaterial> Showreel::PrepareMaterials(int part)
	{
		constexpr std::uint32_t seed = 9001u;

		switch (part)
		{
		case 0:
		{
			const glm::vec3 white(0.88f, 0.87f, 0.82f);
			const glm::vec3 yellow(0.95f, 0.72f, 0.12f);
			const float width = 2.0f * RoadHalf;
			std::vector<RoadLine> lines;
			lines.push_back({ 0.5f, 0.32f / width, yellow, false, true });

			for (const float side : { -1.0f, 1.0f })
			{
				lines.push_back({ 0.5f + side * LaneWidth / width, 0.14f / width, white, true, false });
				lines.push_back({ 0.5f + side * (RoadHalf - 0.3f) / width, 0.15f / width, white, false, false });
			}

			const TextureImage road = MakeRoadTexture(lines, glm::vec3(0.25f, 0.25f, 0.255f), 0.7f, seed, width, TileLength);
			const TextureImage surface = MakeRoadSurface(road, 0.0f, seed + 3u);
			MaterialSpec spec;
			spec.Name = "Reel/road";
			spec.Color = &road;
			spec.Surface = &surface;
			spec.Roughness = 1.0f;
			return { PrepareMaterial(spec) };
		}
		case 1:
		{
			const TextureImage concrete = MakeGroundTexture(GroundKind::Pavement, glm::vec3(0.85f, 0.83f, 0.8f), seed + 20u);
			const TextureImage surface = MakeSurfaceFromColor(concrete, 0.75f, 0.35f, false, seed + 21u);
			MaterialSpec spec;
			spec.Name = "Reel/kerb";
			spec.Color = &concrete;
			spec.Surface = &surface;
			spec.Roughness = 1.0f;
			return { PrepareMaterial(spec) };
		}
		default:
		{
			const FacadeImages facade = MakeFacades(glm::vec3(0.88f, 0.8f, 0.66f), 0.42f, seed + 30u);
			MaterialSpec spec;
			spec.Name = "Reel/facade";
			spec.Color = &facade.Color;
			spec.Normal = &facade.Normal;
			spec.Surface = &facade.Surface;
			spec.Roughness = 1.0f;
			spec.Metallic = 1.0f;
			std::vector<PreparedMaterial> out;
			out.push_back(PrepareMaterial(spec));
			spec.Name = "Reel/facade night";
			spec.Emissive = &facade.Emissive;
			spec.EmissiveFactor = glm::vec3(3.0f);
			out.push_back(PrepareMaterial(spec));
			return out;
		}
		}
	}

	void Showreel::MakeContent(Engine::Scene& scene)
	{
		auto* render = scene.GetRenderServices();

		if (!render || !render->HasRenderer())
		{
			return;
		}

		// Made with the cars, on helper threads (VehicleContent).
		roadMaterial = render->Materials->FindByName("Reel/road");
		kerbMaterial = render->Materials->FindByName("Reel/kerb");
		facadeDay = render->Materials->FindByName("Reel/facade");
		facadeNight = render->Materials->FindByName("Reel/facade night");
		steelMaterial = MakeColorMaterial(*render, "Reel/steel", glm::vec3(0.32f, 0.33f, 0.34f), 0.8f, 0.45f);
		lampMaterial = MakeColorMaterial(*render, "Reel/lamp", glm::vec3(0.2f), 0.0f, 0.5f, glm::vec3(9.0f, 7.0f, 4.2f));
		signMaterial = MakeColorMaterial(*render, "Reel/sign", glm::vec3(0.05f, 0.32f, 0.16f), 0.0f, 0.55f);
		groundMaterial = MakeColorMaterial(*render, "Reel/ground", glm::vec3(0.18f, 0.17f, 0.15f), 0.0f, 0.95f);

		const auto mesh = [&](const std::string& name, const UvMesh& uv)
		{
			if (const auto found = render->Meshes->Find(name))
			{
				return found;
			}

			return render->Meshes->Register(name, uv.ToMeshData());
		};
		const glm::mat3 I(1.0f);
		const glm::vec3 up(0, 1, 0);
		{
			UvMesh m;
			m.Quad({ -RoadHalf, 0.0f, TileLength * 0.5f }, { RoadHalf, 0.0f, TileLength * 0.5f }, { RoadHalf, 0.0f, -TileLength * 0.5f }, { -RoadHalf, 0.0f, -TileLength * 0.5f },
				{ 0, 1 }, { 1, 1 }, { 1, 0 }, { 0, 0 }, up);
			roadMesh = mesh("Reel/road", m);
		}
		{
			UvMesh m;
			m.Quad({ -260.0f, -0.04f, TileLength * 0.5f }, { 260.0f, -0.04f, TileLength * 0.5f }, { 260.0f, -0.04f, -TileLength * 0.5f },
				{ -260.0f, -0.04f, -TileLength * 0.5f }, { 0, 1 }, { 40, 1 }, { 40, 0 }, { 0, 0 }, up);
			groundMesh = mesh("Reel/ground", m);
		}
		{
			UvMesh m;
			m.Box({ 0.0f, 0.08f, 0.0f }, { KerbWidth * 0.5f, 0.08f, TileLength * 0.5f }, I, 4.0f);
			kerbMesh = mesh("Reel/kerb", m);
		}
		{
			// A street lamp for the right-hand kerb: the arm reaches out over the road (-X).
			UvMesh m;
			m.Box({ 0.0f, 4.5f, 0.0f }, { 0.12f, 4.5f, 0.12f }, I, 1.0f);
			m.Box({ -1.4f, 8.9f, 0.0f }, { 1.45f, 0.08f, 0.08f }, I, 1.0f);
			lampMesh = mesh("Reel/lamp", m);
			UvMesh head;
			head.Box({ -2.55f, 8.78f, 0.0f }, { 0.5f, 0.09f, 0.22f }, I, 1.0f);
			lampHeadMesh = mesh("Reel/lamp head", head);
		}
		{
			UvMesh frame;
			UvMesh sign;

			for (const float side : { -1.0f, 1.0f })
			{
				frame.Box({ side * (RoadHalf + 1.6f), 3.7f, 0.0f }, { 0.25f, 3.7f, 0.25f }, I, 1.0f);
				sign.Box({ side * 3.4f, 6.1f, 0.35f }, { 2.7f, 1.05f, 0.1f }, I, 1.0f);
			}

			frame.Box({ 0.0f, 7.3f, 0.0f }, { RoadHalf + 1.9f, 0.32f, 0.32f }, I, 1.0f);
			gantryMesh = mesh("Reel/gantry", frame);
			signMesh = mesh("Reel/gantry sign", sign);
		}

		// Buildings for the right-hand side of the street: the front (facing -X, the road) at
		// x = 0, one tile long, made of whole facade cells so the atlas never repeats across a
		// quadrant's edge.
		for (int style = 0; style < 4; ++style)
		{
			const glm::vec2 o = FacadeOrigin(style);
			const glm::vec2 q = FacadeSpan();

			for (int storeys = 1; storeys <= 4; ++storeys)
			{
				const std::string name = "Reel/building" + std::to_string(style) + "_" + std::to_string(storeys);
				UvMesh m;
				const float depth = 18.0f;
				const float h = FacadeTileHeight * 0.5f; // Half a module: four floors.
				const float w = FacadeTileWidth;
				const float z0 = -TileLength * 0.5f;

				for (int f = 0; f < storeys; ++f)
				{
					const float y0 = static_cast<float>(f) * h;
					const float y1 = y0 + h;
					const glm::vec2 lo = o + glm::vec2(0.0f, f % 2 == 0 ? q.y * 0.5f : 0.0f);
					const glm::vec2 size(q.x, q.y * 0.5f);
					m.Quad({ 0, y0, -z0 }, { 0, y0, z0 }, { 0, y1, z0 }, { 0, y1, -z0 }, lo + glm::vec2(0, size.y), lo + size, lo + glm::vec2(size.x, 0), lo, glm::vec3(-1, 0, 0));

					// The ends (seen past a shorter neighbour).
					for (const float z : { z0, -z0 })
					{
						const glm::vec3 out(0, 0, z < 0.0f ? -1.0f : 1.0f);
						const float part = depth / w;
						m.Quad({ 0, y0, z }, { depth, y0, z }, { depth, y1, z }, { 0, y1, z }, lo + glm::vec2(0, size.y), lo + glm::vec2(size.x * part, size.y),
							lo + glm::vec2(size.x * part, 0), lo, out);
					}
				}

				const float top = static_cast<float>(storeys) * h;
				const glm::vec2 roof = o + glm::vec2(0.0005f, 0.0005f); // A dark sliver of the quadrant.
				m.Quad({ 0, top, z0 }, { 0, top, -z0 }, { depth, top, -z0 }, { depth, top, z0 }, roof, roof + glm::vec2(0.0005f, 0), roof + glm::vec2(0.0005f, 0.0005f),
					roof + glm::vec2(0, 0.0005f), up);
				buildingMeshes[static_cast<std::size_t>(style * 4 + storeys - 1)] = mesh(name, m);
			}
		}
	}

	void Showreel::Build(Engine::Scene& scene, Mode value, const glm::vec3& at, int carType, const CarLook& look, int theme)
	{
		Destroy(scene);
		mode = value;
		origin = at;
		themeIndex = std::clamp(theme, 0, TrackCount - 1);
		random.seed(static_cast<std::uint32_t>(std::chrono::steady_clock::now().time_since_epoch().count()) ^ static_cast<std::uint32_t>(themeIndex * 7919 + carType * 31 + look.Paint));
		auto* render = scene.GetRenderServices();

		if (!render || !render->HasRenderer())
		{
			return;
		}

		heroType = std::clamp(carType, 0, CarTypeCount - 1);
		heroLook = look;
		this->theme = GetTrackTheme(themeIndex);
		this->theme.Rain = this->theme.Snow = 0.0f;
		lookOn = false;
		pending = true;
		ShowLook(scene, true);
		VehicleContent::Start(*render, scene.GetFileSystem().ResolveAssetPath("Textures/Racing"),
			{ [] { return PrepareMaterials(0); }, [] { return PrepareMaterials(1); }, [] { return PrepareMaterials(2); } });
		Finish(scene);
	}

	void Showreel::WarmAll(Engine::Scene& scene)
	{
		auto* render = scene.GetRenderServices();

		if (!render || !render->HasRenderer() || !VehicleContent::IsReady())
		{
			return;
		}

		// The one under way first, whoever asked for it: starting another would throw it away.
		if (const LandscapeJob& job = LandscapeWork(); job.Busy() && !WarmPlace(*render, TrackTheme(job.Theme)))
		{
			return;
		}

		for (int k = 0; k < TrackCount; ++k)
		{
			if (!WarmPlace(*render, GetTrackTheme(k)))
			{
				return; // One after another.
			}
		}
	}

	bool Showreel::Warm(Engine::Scene& scene, int theme)
	{
		auto* render = scene.GetRenderServices();

		if (!render || !render->HasRenderer())
		{
			return true;
		}

		VehicleContent::Start(*render, scene.GetFileSystem().ResolveAssetPath("Textures/Racing"),
			{ [] { return PrepareMaterials(0); }, [] { return PrepareMaterials(1); }, [] { return PrepareMaterials(2); } });
		const bool place = WarmPlace(*render, GetTrackTheme(std::clamp(theme, 0, TrackCount - 1)));
		return VehicleContent::Update(*render) && VehicleContent::IsResident(*render) && place;
	}

	bool Showreel::Landscape(Engine::Scene& scene)
	{
		roadside.clear();
		auto* render = scene.GetRenderServices();

		if (!render || !render->HasRenderer() || IsStreet(theme.Kind))
		{
			return true;
		}

		if (!WarmPlace(*render, theme))
		{
			return false;
		}

		const std::string prefix = PlacePrefix(theme.Kind);
		landMaterial = render->Materials->FindByName(prefix + "land");
		const std::uint32_t materials[] = { theme.Night ? facadeNight : facadeDay, render->Materials->FindByName(prefix + "rock"), render->Materials->FindByName(prefix + "foliage"),
			render->Materials->FindByName(prefix + "props") };

		for (int k = 0; k < RoadsideVariants; ++k)
		{
			auto& parts = roadside.emplace_back();

			for (int m = 0; m < 4; ++m)
			{
				if (const MeshHandle found = render->Meshes->Find(prefix + std::to_string(k) + "frlp"[m]))
				{
					parts.push_back({ found, materials[m] });
				}
			}
		}

		return true;
	}

	void Showreel::Finish(Engine::Scene& scene)
	{
		auto* render = scene.GetRenderServices();

		// The cars and the street may still be in the making.
		if (!pending || !render || !VehicleContent::Update(*render))
		{
			return;
		}

		pending = false;
		MakeContent(scene);
		const auto spawn = [&](const char* name, std::vector<Engine::MeshRendererPart> parts, bool shadows)
		{
			const entt::entity entity = scene.CreateEntity(name);
			// Out of sight until the reel puts it somewhere.
			scene.AddComponent<Engine::Transform>(entity, Engine::Transform(origin - glm::vec3(0.0f, 500.0f, 0.0f), glm::vec3(1.0f)));
			Engine::MeshRenderer renderer;
			renderer.Parts = std::move(parts);
			renderer.Flags = Swim::Render::RenderObjectFlags::Visible;

			if (shadows)
			{
				renderer.Flags = renderer.Flags | Swim::Render::RenderObjectFlags::CastShadows;
			}

			scene.AddComponent<Engine::MeshRenderer>(entity, std::move(renderer));
			return entity;
		};

		tiles.assign(TileCount, Tile{});

		for (int i = 0; i < TileCount; ++i)
		{
			Tile& tile = tiles[static_cast<std::size_t>(i)];
			tile.Index = i;
			tile.Road = spawn("Reel road", { { roadMesh, roadMaterial } }, false);
			tile.Ground = spawn("Reel ground", { { groundMesh, groundMaterial } }, false);

			for (int s = 0; s < 2; ++s)
			{
				tile.Kerb[static_cast<std::size_t>(s)] = spawn("Reel kerb", { { kerbMesh, kerbMaterial } }, true);
				tile.Building[static_cast<std::size_t>(s)] = spawn("Reel building", { { buildingMeshes[0], facadeDay } }, true);
			}

			tile.Lamp = spawn("Reel lamp", { { lampMesh, steelMaterial } }, true);
			tile.LampHead = spawn("Reel lamp head", { { lampHeadMesh, lampMaterial } }, false);

			if (i % 11 == 5)
			{
				tile.Gantry = spawn("Reel gantry", { { gantryMesh, steelMaterial }, { signMesh, signMaterial } }, true);
			}
		}

		traffic.assign(TrafficCount, Traffic{});
		const BodyStyle styles[] = { BodyStyle::Sedan, BodyStyle::Taxi, BodyStyle::Van, BodyStyle::Sedan, BodyStyle::Bus, BodyStyle::Truck };

		for (int i = 0; i < TrafficCount; ++i)
		{
			Traffic& car = traffic[static_cast<std::size_t>(i)];
			car.Style = styles[i % 6];
			const TrafficMeshes& meshes = GetTrafficMeshes(*render, car.Style);
			const std::uint32_t paint = GetTrafficMaterial(*render, i);
			car.Entity = spawn("Reel traffic", { { meshes.Bare, paint } }, true);

			for (int w = 0; w < 4; ++w)
			{
				car.Wheels[static_cast<std::size_t>(w)] = spawn("Reel traffic wheel", { { w < 2 ? meshes.WheelFront : meshes.WheelRear, paint } }, true);
			}
		}

		const int type = heroType;
		const CarLook coat = heroLook;
		heroType = -1;
		SetCar(scene, type, coat);
		fx.Start(scene);
		built = true;
		Setup(scene, true);
	}

	void Showreel::SetCar(Engine::Scene& scene, int carType, const CarLook& look)
	{
		if (carType == heroType && look == heroLook && hero.Valid())
		{
			return;
		}

		heroType = std::clamp(carType, 0, CarTypeCount - 1);
		heroLook = look;
		hero.Spawn(scene, GetCarType(heroType).Style, heroLook);
	}

	void Showreel::Destroy(Engine::Scene& scene)
	{
		pending = false;
		ShowLook(scene, false);

		if (!built)
		{
			return;
		}

		auto& registry = scene.GetRegistry();
		const auto kill = [&](entt::entity& entity)
		{
			if (registry.valid(entity))
			{
				scene.DestroyEntity(entity);
			}

			entity = entt::null;
		};

		for (Tile& tile : tiles)
		{
			kill(tile.Road);
			kill(tile.Ground);
			kill(tile.Kerb[0]);
			kill(tile.Kerb[1]);
			kill(tile.Building[0]);
			kill(tile.Building[1]);
			kill(tile.Lamp);
			kill(tile.LampHead);
			kill(tile.Gantry);
		}

		for (Traffic& car : traffic)
		{
			kill(car.Entity);

			for (entt::entity& wheel : car.Wheels)
			{
				kill(wheel);
			}
		}

		tiles.clear();
		traffic.clear();
		fx.Stop(scene);
		hero.Destroy(scene);
		rival.Destroy(scene);
		heroType = -1;
		built = false;
	}

	void Showreel::ShowLook(Engine::Scene& scene, bool on)
	{
		if (on == lookOn)
		{
			return;
		}

		lookOn = on;

		if (on)
		{
			look.Apply(scene, theme.Name ? theme : GetTrackTheme(themeIndex), NoScenery());
			cut = true;
			return;
		}

		look.Remove(scene);

		if (auto* render = scene.GetRenderServices(); render && render->Settings)
		{
			render->Settings->MotionBlur.Enabled = false;
			render->Settings->Effects.ZoomBlur = 0.0f;
			render->Settings->Effects.Flash = 0.0f;
		}
	}

	const char* Showreel::PlaceName() const
	{
		return theme.Name ? theme.Name : "";
	}

	void Showreel::Setup(Engine::Scene& scene, bool first)
	{
		if (!first && TrackCount > 1)
		{
			// The title travels, to the places that are there to be seen; loading shows the one being loaded.
			std::vector<int> places;

			for (int k = 0; k < TrackCount && mode == Mode::Title; ++k)
			{
				if (auto* services = scene.GetRenderServices(); k != themeIndex && services && services->HasRenderer() && PlaceThere(*services, GetTrackTheme(k).Kind))
				{
					places.push_back(k);
				}
			}

			themeIndex = places.empty() ? themeIndex : places[random() % places.size()];
		}

		theme = GetTrackTheme(themeIndex);
		theme.Rain = 0.0f; // Dry: the weather effect wants the track it was made for.
		theme.Snow = 0.0f;
		++setupCount;

		waiting = !Landscape(scene);

		if (lookOn)
		{
			look.Remove(scene);
			look.Apply(scene, theme, NoScenery());
		}

		if (auto* render = scene.GetRenderServices(); render && render->HasRenderer())
		{
			groundMaterial = MakeColorMaterial(*render, "Reel/ground", theme.Ground * 0.6f, 0.0f, 0.95f);

			// A different car and paint every cut.
			const int lastType = heroType;
			const int lastPaint = heroLook.Paint;
			heroType = static_cast<int>(random() % CarTypeCount);
			heroType = heroType == lastType ? (heroType + 1 + static_cast<int>(random() % (CarTypeCount - 1))) % CarTypeCount : heroType;
			int heroPaint = static_cast<int>(random() % PaintCount);
			heroPaint = heroPaint == lastPaint ? (heroPaint + 1 + static_cast<int>(random() % (PaintCount - 1))) % PaintCount : heroPaint;
			heroLook = CarLook{ heroPaint };
			hero.Spawn(scene, GetCarType(heroType).Style, heroLook);

			// A rival alongside, in another car.
			int rivalType = static_cast<int>(random() % CarTypeCount);
			rivalType = rivalType == heroType ? (rivalType + 3) % CarTypeCount : rivalType;
			int rivalPaint = static_cast<int>(random() % PaintCount);
			rivalPaint = rivalPaint == heroPaint ? (rivalPaint + 5) % PaintCount : rivalPaint;
			rival.Spawn(scene, GetCarType(rivalType).Style, CarLook{ rivalPaint });
		}

		distance = 0.0f;

		for (Tile& tile : tiles)
		{
			tile.Z = Behind - TileLength * 0.5f - TileLength * static_cast<float>(tile.Index);
			PlaceTile(scene, tile);
		}

		heroDrive = {};
		heroDrive.X = heroDrive.Target = Lanes[2 + static_cast<int>(random() % 2)];
		rivalDrive = {};
		rivalDrive.X = rivalDrive.Target = heroDrive.X > 3.0f ? Lanes[2] : Lanes[3];
		float ahead = -30.0f;

		for (Traffic& car : traffic)
		{
			Respawn(car, ahead);
			ahead = car.Z;
		}

		// The next camera setup: the set pieces mixed with procedural close ones (never the
		// same set piece twice in a row).
		const int count = static_cast<int>(std::size(LoadingShots));
		int next = LoadingShots[static_cast<int>(random() % static_cast<std::uint32_t>(count))];

		for (int tries = 0; tries < 8 && next == shot && next != Close; ++tries)
		{
			next = LoadingShots[static_cast<int>(random() % static_cast<std::uint32_t>(count))];
		}

		shot = ReelShot() >= 0 ? ReelShot() : next;

		if (shot == Close)
		{
			PlanClose();
		}

		shotTime = 0.0f;
		shotLength = mode == Mode::Title ? TitleShot : LoadingShot;
		kick = 0.6f;
		cut = true;
	}

	void Showreel::PlanClose()
	{
		const auto between = [&](float lo, float hi) { return lo + (hi - lo) * static_cast<float>(random() % 1001u) / 1000.0f; };
		// Kinds: 0 a 45-degree corner, 1 riding on the flank, 2 high over a corner, 3 low at a
		// corner by the bumper, 4 dead ahead (it bears down on the lens), 5 tight behind. A kind
		// and corner seen in the last three shots is not used again.
		int kind = 0;
		int corner = 0;

		for (int tries = 0; tries < 32; ++tries)
		{
			kind = static_cast<int>(random() % 6u);
			corner = static_cast<int>(random() % 4u);

			if (kind == 1)
			{
				corner = corner % 2 == 0 ? 1 : 3; // The flanks: right (1) or left (3).
			}
			else if (kind >= 4)
			{
				corner = kind == 4 ? 2 : 0; // Straight ahead / straight behind.
			}

			const int signature = kind * 4 + corner;

			if (std::find(recentShots.begin(), recentShots.end(), signature) == recentShots.end())
			{
				break;
			}
		}

		std::rotate(recentShots.rbegin(), recentShots.rbegin() + 1, recentShots.rend());
		recentShots[0] = kind * 4 + corner;
		// Corners at 45, 135, 225, 315 degrees (rear right, front right, front left, rear left).
		const float base = static_cast<float>(corner) * 90.0f + (kind == 1 || kind >= 4 ? 0.0f : 45.0f);
		const float spin = random() % 2u ? 1.0f : -1.0f;

		switch (kind)
		{
		case 0:
			plan = { base + between(-10.0f, 10.0f), spin * between(10.0f, 28.0f), between(18.0f, 32.0f), between(4.2f, 5.4f), between(42.0f, 50.0f), 0.5f,
				between(-0.8f, 0.4f) };
			break;
		case 1:
			plan = { base + between(-12.0f, 12.0f), spin * between(4.0f, 12.0f), between(4.0f, 12.0f), between(2.9f, 3.6f), between(52.0f, 60.0f), 0.55f,
				between(-1.6f, 1.2f) };
			break;
		case 2:
			plan = { base + between(-8.0f, 8.0f), spin * between(15.0f, 35.0f), between(48.0f, 62.0f), between(5.0f, 6.4f), between(44.0f, 50.0f), 0.3f,
				between(-0.6f, 0.3f) };
			break;
		case 3:
			plan = { base + between(-12.0f, 12.0f), spin * between(8.0f, 20.0f), between(3.0f, 8.0f), between(3.6f, 4.6f), between(54.0f, 62.0f), 0.65f,
				between(-0.5f, 0.5f) };
			break;
		case 4:
			plan = { base + between(-18.0f, 18.0f), spin * between(6.0f, 24.0f), between(6.0f, 30.0f), between(4.6f, 6.2f), between(44.0f, 54.0f), 0.55f,
				between(-0.3f, 0.6f) };
			break;
		default:
			plan = { base + between(-12.0f, 12.0f), spin * between(4.0f, 16.0f), between(12.0f, 30.0f), between(4.4f, 5.6f), between(44.0f, 52.0f), 0.5f,
				between(-1.0f, 0.0f) };
			break;
		}
	}

	void Showreel::Pose(Engine::Scene& scene, entt::entity entity, const glm::vec3& position, const glm::quat& rotation)
	{
		auto& registry = scene.GetRegistry();

		if (!registry.valid(entity))
		{
			return;
		}

		registry.patch<Engine::Transform>(entity,
			[&](Engine::Transform& transform)
			{
				transform.SetPosition(position);
				transform.SetRotation(rotation);
			});
	}

	void Showreel::PlaceTile(Engine::Scene& scene, Tile& tile)
	{
		const glm::quat same(1.0f, 0.0f, 0.0f, 0.0f);
		const glm::quat turned = glm::angleAxis(glm::pi<float>(), glm::vec3(0, 1, 0));
		const glm::vec3 at = origin + glm::vec3(0.0f, 0.0f, tile.Z);
		Pose(scene, tile.Road, at, same);
		Pose(scene, tile.Ground, at, same);
		Pose(scene, tile.Kerb[0], at + glm::vec3(RoadHalf + KerbWidth * 0.5f, 0.0f, 0.0f), same);
		Pose(scene, tile.Kerb[1], at - glm::vec3(RoadHalf + KerbWidth * 0.5f, 0.0f, 0.0f), turned);
		Pose(scene, tile.Building[0], at + glm::vec3(FrontX, 0.0f, 0.0f), same);
		Pose(scene, tile.Building[1], at - glm::vec3(FrontX, 0.0f, 0.0f), turned);
		const bool right = tile.Index % 2 == 0;
		const glm::vec3 lamp = at + glm::vec3(right ? RoadHalf + 1.0f : -RoadHalf - 1.0f, 0.0f, 0.0f);
		Pose(scene, tile.Lamp, lamp, right ? same : turned);
		Pose(scene, tile.LampHead, lamp, right ? same : turned);
		Pose(scene, tile.Gantry, at, same);

		// A new skyline every time the tile comes round.
		int styleA = 0;
		int styleB = 1;
		int tallest = 3;
		Streetscape(theme.Kind, styleA, styleB, tallest);
		auto& registry = scene.GetRegistry();
		const std::uint32_t facade = theme.Night ? facadeNight : facadeDay;

		for (int s = 0; s < 2; ++s)
		{
			const entt::entity building = tile.Building[static_cast<std::size_t>(s)];

			if (!registry.valid(building))
			{
				continue;
			}

			const std::uint32_t h = Hash(static_cast<std::uint32_t>(tile.Index * 2 + s), static_cast<std::uint32_t>(setupCount * 977 + static_cast<int>(-tile.Z / Ring) * 31));
			const int style = (h & 1u) ? styleA : styleB;
			const int storeys = 1 + static_cast<int>((h >> 3) % static_cast<std::uint32_t>(tallest));
			const MeshHandle mesh = buildingMeshes[static_cast<std::size_t>(style * 4 + storeys - 1)];
			using Flags = Swim::Render::RenderObjectFlags;
			registry.patch<Engine::MeshRenderer>(building,
				[&](Engine::MeshRenderer& renderer)
				{
					renderer.Flags = Flags::Visible | Flags::CastShadows;

					if (!roadside.empty())
					{
						renderer.Parts = roadside[(h >> 5) % roadside.size()];
					}
					else if (IsStreet(theme.Kind))
					{
						renderer.Parts = { { mesh, facade } };
					}
					else
					{
						renderer.Flags = Flags::None; // Open country until its trees are made.
					}
				});
		}

		if (registry.valid(tile.Ground))
		{
			registry.patch<Engine::MeshRenderer>(tile.Ground,
				[&](Engine::MeshRenderer& renderer)
				{
					if (!renderer.Parts.empty())
					{
						renderer.Parts[0].MaterialSet = roadside.empty() ? groundMaterial : landMaterial;
					}
				});
		}
	}

	void Showreel::Respawn(Traffic& car, float aheadOf)
	{
		car.Loose = false;
		car.Y = 0.0f;
		car.LastHit = -1.0f;
		const int lane = static_cast<int>(random() % 4u);
		car.X = car.Target = Lanes[lane];
		car.Vx = 0.0f;
		car.Yielded = false;
		car.Oncoming = car.X < 0.0f;
		car.Speed = LaneSpeeds[lane];
		car.Z = aheadOf - 40.0f - static_cast<float>(random() % 500u) * 0.1f;
	}

	void Showreel::Knock(Traffic& car, const glm::vec3& velocity, const glm::vec3& at)
	{
		const auto between = [&](float lo, float hi) { return lo + (hi - lo) * static_cast<float>(random() % 1001u) / 1000.0f; };

		if (clock - car.LastHit > 0.25f)
		{
			fx.Sparks(at, glm::vec3(0.0f, 1.0f, 0.0f), 1.2f, velocity * 0.7f);
			fx.Burst(at, velocity * 0.7f, 0.8f);
			kick = std::max(kick, 0.7f);
		}

		if (!car.Loose)
		{
			car.Turn = car.Oncoming ? glm::angleAxis(glm::pi<float>(), glm::vec3(0, 1, 0)) : glm::quat(1.0f, 0.0f, 0.0f, 0.0f);
		}

		car.LastHit = clock;
		car.Loose = true;
		car.Velocity = velocity;
		car.Tumble = { between(-3.0f, 3.0f), between(-5.0f, 5.0f), (velocity.x > 0.0f ? -1.0f : 1.0f) * between(2.0f, 6.0f) };
	}

	void Showreel::Collide(float dt)
	{
		// The two racers: metal on metal, both thrown off line, never into each other.
		const glm::vec3 a = BodyHalfExtents(hero.Style());
		const glm::vec3 b = BodyHalfExtents(rival.Style());
		const float apart = rivalDrive.X - heroDrive.X;
		const float reach = a.x + b.x + 0.06f;

		if (std::abs(rivalDrive.Z - heroDrive.Z) < a.z + b.z && std::abs(apart) < reach)
		{
			const float side = apart >= 0.0f ? 1.0f : -1.0f;
			const float closing = std::max((heroDrive.Vx - rivalDrive.Vx) * side, 0.0f);
			const float overlap = reach - std::abs(apart);
			heroDrive.X -= side * overlap * 0.5f;
			rivalDrive.X += side * overlap * 0.5f;
			heroDrive.Vx = -side * (1.5f + closing * 0.7f);
			rivalDrive.Vx = side * (1.5f + closing * 0.7f);

			if (clock - lastShunt > 0.3f)
			{
				lastShunt = clock;
				kick = std::max(kick, 0.6f);
				const glm::vec3 at = origin + glm::vec3(heroDrive.X + side * a.x, 0.7f, (heroDrive.Z + rivalDrive.Z) * 0.5f);
				fx.Sparks(at, glm::vec3(0.0f, 1.0f, 0.4f), 1.3f, glm::vec3(0.0f, 0.0f, -HeroSpeed));
				fx.Burst(at, glm::vec3(0.0f, 0.0f, -HeroSpeed), 0.8f);
			}
		}

		for (Racer* racer : { &heroDrive, &rivalDrive })
		{
			const float edge = RoadHalf - (racer == &heroDrive ? a.x : b.x);
			racer->X = std::clamp(racer->X, -edge, edge);
			const glm::vec3 half = racer == &heroDrive ? a : b;

			for (Traffic& car : traffic)
			{
				const glm::vec3 he = BodyHalfExtents(car.Style);

				if (std::abs(car.X - racer->X) > half.x + he.x || std::abs(car.Z - racer->Z) > half.z + he.z || car.Y > half.y * 2.0f)
				{
					continue;
				}

				// Up the road and off to the side it is on; a bus or truck goes lower and slower, and
				// shoves back.
				const bool heavy = car.Style == BodyStyle::Bus || car.Style == BodyStyle::Truck;
				float side = car.X - racer->X;
				side = std::abs(side) > 0.3f ? (side > 0.0f ? 1.0f : -1.0f) : (car.X > 0.0f ? 1.0f : -1.0f);
				const glm::vec3 at = origin + glm::vec3((car.X + racer->X) * 0.5f, 0.8f, racer->Z - half.z);
				Knock(car, { side * (heavy ? 8.0f : 11.0f), heavy ? 3.5f : 6.5f, -HeroSpeed * (heavy ? 1.08f : 1.18f) }, at);
				racer->Vx -= side * (heavy ? 5.0f : 2.0f);
			}
		}

		for (Traffic& car : traffic)
		{
			const glm::vec3 he = BodyHalfExtents(car.Style);

			if (car.Loose)
			{
				car.Velocity.y -= 22.0f * dt;
				car.X += car.Velocity.x * dt;
				car.Y += car.Velocity.y * dt;
				car.Z += car.Velocity.z * dt;
				const float spin = glm::length(car.Tumble);

				if (spin > 1e-3f)
				{
					car.Turn = glm::normalize(glm::angleAxis(spin * dt, car.Tumble / spin) * car.Turn);
				}

				// How much room it needs as it lies: a car on its side stands higher than one on its wheels.
				const glm::mat3 m = glm::mat3_cast(car.Turn);
				const float low = std::abs(m[0].y) * he.x + std::abs(m[1].y) * he.y + std::abs(m[2].y) * he.z - he.y - BodyClearance(car.Style);

				if (car.Y < low)
				{
					car.Y = low;
					car.Velocity.y = std::abs(car.Velocity.y) > 2.0f ? std::abs(car.Velocity.y) * 0.35f : 0.0f;
					const float drag = std::exp(-dt * 0.9f);
					car.Velocity.x *= drag;
					car.Velocity.z *= drag;
					car.Tumble *= std::exp(-dt * 1.6f);
				}

				const float wall = FrontX - he.z * 0.6f;

				if (std::abs(car.X) > wall)
				{
					car.X = std::clamp(car.X, -wall, wall);
					car.Velocity.x *= -0.35f;
				}
			}

			for (Traffic& other : traffic)
			{
				if (&other == &car)
				{
					continue;
				}

				const glm::vec3 half = BodyHalfExtents(other.Style);
				const float dx = other.X - car.X;
				const float dz = other.Z - car.Z;

				if (car.Loose)
				{
					if (!other.Loose && std::abs(dx) < half.x + he.x && std::abs(dz) < half.z + he.z && car.Y < half.y * 2.0f)
					{
						const float side = dx >= 0.0f ? 1.0f : -1.0f;
						Knock(other, { side * 7.0f + car.Velocity.x * 0.3f, 4.5f, car.Velocity.z * 0.75f }, origin + glm::vec3(other.X, 0.8f, other.Z));
						car.Velocity *= glm::vec3(0.6f, 1.0f, 0.75f);
					}
				}
				else if (!other.Loose && car.Oncoming == other.Oncoming && std::min(std::abs(dx), std::abs(other.X - car.Target)) < half.x + he.x + 0.2f)
				{
					// In its lane and ahead of it: no faster than that one.
					const float ahead = car.Oncoming ? dz : -dz;

					if (ahead > 0.0f && ahead < half.z + he.z + 9.0f)
					{
						car.Speed = std::min(car.Speed, other.Speed);
					}
				}
			}
		}
	}

	void Showreel::Yield(Traffic& car, float dt)
	{
		// Seconds until a racer heading for `lane` reaches this car (99: none coming).
		const auto contact = [&](float lane, float within)
		{
			float soonest = 99.0f;

			for (const Racer* racer : { &heroDrive, &rivalDrive })
			{
				if (std::abs(racer->X - lane) > within && std::abs(racer->Target - lane) > within)
				{
					continue;
				}

				const float closing = HeroSpeed + (car.Oncoming ? car.Speed : -car.Speed);
				const float gap = racer->Z - car.Z - 5.0f; // The racer runs toward -Z, onto cars ahead of it.

				if (closing > 1.0f && gap > -4.0f)
				{
					soonest = std::min(soonest, std::max(gap, 0.0f) / closing);
				}
			}

			return soonest;
		};

		// Moves over once, and only when it is early enough to finish the swerve well before the
		// racer gets there. Too late, it holds its lane and the racer goes round it (a late swerve
		// is what jumped about).
		if (!car.Yielded)
		{
			const float t = contact(car.Target, 2.4f);

			if (t > 1.4f && t < 2.8f)
			{
				const float other = car.Oncoming ? (car.Target < -3.0f ? Lanes[1] : Lanes[0]) : (car.Target > 3.0f ? Lanes[2] : Lanes[3]);
				bool free = contact(other, 2.4f) > 3.5f;

				for (const Traffic& near : traffic)
				{
					if (&near != &car && (std::abs(near.X - other) < 2.4f || std::abs(near.Target - other) < 1.0f) && std::abs(near.Z - car.Z) < 18.0f)
					{
						free = false;
					}
				}

				if (free)
				{
					car.Target = other;
					car.Yielded = true;
				}
			}
		}

		// A smooth lane change: eased in and out, never a step.
		const float accel = (car.Target - car.X) * 6.0f - car.Vx * 4.9f;
		car.Vx = std::clamp(car.Vx + accel * dt, -3.5f, 3.5f);
		car.X += car.Vx * dt;
	}

	float Showreel::TimeToHit(float x, float z) const
	{
		float soonest = 99.0f;

		for (const Traffic& car : traffic)
		{
			if (car.Loose && car.Velocity.z < -HeroSpeed)
			{
				continue; // Flying on ahead.
			}

			if (std::min(std::abs(car.X - x), std::abs(car.Target - x)) > 2.6f || car.Z > z + 6.0f)
			{
				continue;
			}

			// Seconds until we are on it.
			const float closing = HeroSpeed + (car.Oncoming ? car.Speed : -car.Speed);
			soonest = std::min(soonest, (z - car.Z) / std::max(closing, 1.0f));
		}

		return soonest;
	}

	void Showreel::Drive(Racer& racer, float dt, float z, bool isRival)
	{
		racer.Seek -= dt;
		racer.Lock -= dt;
		const Racer& other = isRival ? heroDrive : rivalDrive;
		// Side by side (the rival within a few car lengths): the other racer's lane is off limits.
		const bool alongside = std::abs(rivalOffset) < 8.0f;
		const auto taken = [&](float lane) { return alongside && (std::abs(other.X - lane) < 2.6f || std::abs(other.Target - lane) < 1.0f); };
		const auto clear = [&](float lane) { return taken(lane) ? 0.0f : TimeToHit(lane, z); };
		const float now = clear(racer.Target);

		// Re-thinks only when its lane is closing up (not again for a moment once it has chosen,
		// unless it is about to hit something), or now and then just because.
		if ((now < 1.7f && racer.Lock <= 0.0f) || now < 0.6f || racer.Seek <= 0.0f)
		{
			const bool wander = racer.Seek <= 0.0f;
			float best = racer.Target;
			float bestScore = 1e9f;

			for (const float lane : Lanes)
			{
				// Staying put wins ties, so it never flicks between two equal lanes.
				const float score = -std::min(clear(lane), 2.5f) * 4.0f + std::abs(lane - racer.X) * 0.35f + (lane == racer.Target ? -1.0f : 0.0f) +
					static_cast<float>(random() % 100u) * (wander ? 0.03f : 0.0f);

				if (score < bestScore)
				{
					bestScore = score;
					best = lane;
				}
			}

			racer.Lock = best != racer.Target ? 0.8f : 0.2f;
			racer.Target = best;
			racer.Seek = 1.8f + static_cast<float>(random() % 25u) * 0.1f;
		}

		// Sprung toward the lane, near critically damped: a clean arc across, no snap.
		const float accel = (racer.Target - racer.X) * 10.0f - racer.Vx * 6.0f;
		racer.Vx = std::clamp(racer.Vx + accel * dt, -8.0f, 8.0f);
		racer.X += racer.Vx * dt;
		// Nose into the swerve, body leaning out of it.
		racer.Yaw += (-std::atan2(racer.Vx, HeroSpeed) * 2.2f - racer.Yaw) * (1.0f - std::exp(-dt * 10.0f));
		racer.Roll += (std::clamp(accel * 0.0035f, -0.07f, 0.07f) - racer.Roll) * (1.0f - std::exp(-dt * 8.0f));
	}

	void Showreel::Update(Engine::Scene& scene, float dt, bool ownsCamera)
	{
		if (!built)
		{
			Finish(scene);
			return;
		}

		dt = std::clamp(dt, 0.0f, 0.05f);
		clock += dt;
		shotTime += dt;

		if (shotTime >= shotLength)
		{
			Setup(scene, false);
		}
		else if (waiting && Landscape(scene))
		{
			// The trees and rocks are here: under a cut.
			waiting = false;

			for (Tile& tile : tiles)
			{
				PlaceTile(scene, tile);
			}

			cut = true;
		}

		distance += HeroSpeed * dt;
		const float heroZ = -distance;

		for (Tile& tile : tiles)
		{
			if (tile.Z > heroZ + Behind)
			{
				tile.Z -= Ring;
				PlaceTile(scene, tile);
			}
		}

		float furthest = heroZ;

		for (const Traffic& car : traffic)
		{
			furthest = std::min(furthest, car.Z);
		}

		for (Traffic& car : traffic)
		{
			if (!car.Loose)
			{
				car.Z += (car.Oncoming ? car.Speed : -car.Speed) * dt;
			}

			// A car flashing past the hero shakes the camera.
			if (std::abs(car.Z - heroZ) < 2.5f && std::abs(car.X - heroDrive.X) < 3.4f)
			{
				kick = std::max(kick, car.Oncoming ? 0.55f : 0.4f);
			}

			if (car.Z > heroZ + (car.Loose ? 150.0f : 260.0f))
			{
				Respawn(car, std::min(furthest, heroZ - 260.0f));
				furthest = car.Z;
			}

			if (!car.Loose)
			{
				Yield(car, dt);
			}
		}

		Drive(heroDrive, dt, heroZ, false);
		heroDrive.Z = heroZ;
		// The rival surges up alongside and drops back again.
		{
			// It never shares the hero's road space: while their lanes overlap it holds a car
			// length clear, ahead or behind, whichever side it is on.
			float wanted = 6.0f + 10.0f * std::sin(clock * 0.33f + static_cast<float>(setupCount));

			if (std::abs(rivalDrive.X - heroDrive.X) < 2.6f && std::abs(wanted) < 7.0f)
			{
				wanted = rivalOffset >= 0.0f ? 7.0f : -7.0f;
			}

			// Eased, never snapped (the old hard stop jumped the rival a car length in a frame);
			// while it is alongside, neither racer takes the other's lane (Drive).
			rivalOffset += (wanted - rivalOffset) * (1.0f - std::exp(-dt * 2.5f));

			rivalDrive.Z = heroZ + rivalOffset;
		}

		Drive(rivalDrive, dt, rivalDrive.Z, true);
		Collide(dt);

		const auto place = [&](ShowCar& car, const Racer& racer)
		{
			const glm::quat rotation = glm::angleAxis(racer.Yaw, glm::vec3(0, 1, 0)) * glm::angleAxis(racer.Roll, glm::vec3(0, 0, 1));
			car.Place(scene, origin + glm::vec3(racer.X, 0.0f, racer.Z), rotation, racer.Spin);
		};
		heroDrive.Spin = SpinWheel(heroDrive.Spin, HeroSpeed, BodyWheelRadius(hero.Style()), dt);
		rivalDrive.Spin = SpinWheel(rivalDrive.Spin, HeroSpeed, BodyWheelRadius(rival.Style()), dt);
		place(hero, heroDrive);
		place(rival, rivalDrive);

		for (Traffic& car : traffic)
		{
			car.Spin = SpinWheel(car.Spin, car.Speed, BodyWheelRadius(car.Style), dt);
			const glm::vec3 he = BodyHalfExtents(car.Style);
			// Nose into its swerve.
			const float swerve = std::clamp((car.Target - car.X) * 0.08f, -0.12f, 0.12f) * (car.Oncoming ? -1.0f : 1.0f);
			const glm::quat rotation = car.Loose ? car.Turn : (car.Oncoming ? glm::angleAxis(glm::pi<float>(), glm::vec3(0, 1, 0)) : glm::quat(1.0f, 0.0f, 0.0f, 0.0f)) *
				glm::angleAxis(-swerve, glm::vec3(0, 1, 0));
			const glm::vec3 centre = origin + glm::vec3(car.X, he.y + BodyClearance(car.Style) + car.Y, car.Z);
			Pose(scene, car.Entity, centre, rotation);
			static std::array<std::vector<glm::vec3>, static_cast<std::size_t>(BodyStyle::Count)> layouts;
			auto& local = layouts[static_cast<std::size_t>(car.Style)];

			if (local.empty())
			{
				local = WheelPositions(car.Style);
			}

			for (std::size_t w = 0; w < 4 && w < local.size(); ++w)
			{
				const bool left = local[w].x < 0.0f;
				glm::quat wheel = left ? rotation * glm::angleAxis(glm::pi<float>(), glm::vec3(0, 1, 0)) : rotation;
				wheel = wheel * glm::angleAxis(left ? car.Spin : -car.Spin, glm::vec3(1, 0, 0));
				Pose(scene, car.Wheels[w], centre + rotation * local[w], wheel);
			}
		}

		kick = std::max(0.0f, kick - dt * 1.4f);

		if (mode == Mode::Title && random() % 1000u < static_cast<std::uint32_t>(dt * 1600.0f))
		{
			kick = std::max(kick, 0.4f + static_cast<float>(random() % 40u) * 0.01f); // Bumps, seams and kerbs.
		}

		if (ownsCamera)
		{
			Film(scene, dt);
		}
	}

	glm::vec3 Showreel::Clear(glm::vec3 eye, float dt)
	{
		glm::vec3 local = eye - origin;

		// The street: inside the building fronts and the lamp posts and gantry legs (which
		// stand just off the road), above the road and kerbs.
		local.x = std::clamp(local.x, -(RoadHalf + 0.5f), RoadHalf + 0.5f);
		local.y = std::max(local.y, 0.4f);

		// Over the road hang lamp arms (8.7..9.0 m), gantry beams and signs (5..7.6 m): the
		// camera stays under or over that band, on the side the shot started on (deciding
		// every frame flicked a shaking camera from one side to the other).
		constexpr float BandLow = 4.6f;
		constexpr float BandHigh = 9.8f;

		if (cut)
		{
			bandAbove = local.y > (BandLow + BandHigh) * 0.5f;
		}

		if (local.y > BandLow && local.y < BandHigh)
		{
			local.y = bandAbove ? BandHigh : BandLow;
		}

		// Cars: the camera rises over any car about to reach it, easing up as the car closes
		// in (starting early enough for a fast one) and back down once it has gone. Everything
		// moves relative to a camera that keeps pace with the hero.
		const float camZ = local.z;
		float demand = 0.0f;
		// `lane`: where the car is heading across the road; a car changing lanes is avoided along
		// its whole way over, so the camera is already up when it arrives.
		const auto avoid = [&](BodyStyle style, float x, float lane, float z, float yaw, float relative)
		{
			const glm::vec3 he = BodyHalfExtents(style);
			const float margin = 0.9f;
			const float halfX = he.x + std::abs(std::sin(yaw)) * he.z + margin;
			const float halfZ = he.z + margin;
			const float roof = he.y * 2.0f + BodyClearance(style);
			// Well over the roof (which otherwise fills the lens), but under the sign band the
			// camera may not rise into, so a tall truck is cleared too, not run into at the cap.
			const float top = std::max(roof + 0.4f, std::min(roof + 2.0f, 4.4f));

			if (local.y >= top)
			{
				return;
			}

			const float lo = std::min(x, lane);
			const float hi = std::max(x, lane);
			const float across = local.x < lo ? lo - local.x : (local.x > hi ? local.x - hi : 0.0f);
			const float side = 1.0f - glm::smoothstep(halfX, halfX + 1.6f, across);
			const float gap = std::max(std::abs(camZ - z) - halfZ, 0.0f);
			// Coming at the camera (behind it moving +Z, or ahead moving -Z): look further out.
			const bool closing = (z < camZ && relative > 0.0f) || (z > camZ && relative < 0.0f);
			const float window = closing ? std::abs(relative) * 0.75f + 2.0f : 2.0f;
			const float along = 1.0f - glm::smoothstep(0.0f, window, gap);
			demand = std::max(demand, (top - local.y) * side * along);
		};

		for (const Traffic& car : traffic)
		{
			avoid(car.Style, car.X, car.Target, car.Z, 0.0f, car.Oncoming ? car.Speed + HeroSpeed : HeroSpeed - car.Speed);
		}

		avoid(rival.Style(), rivalDrive.X, rivalDrive.Target, rivalDrive.Z, rivalDrive.Yaw, 0.0f);

		if (shot != Wheel) // The wheel camera is bolted to the hero's flank on purpose.
		{
			avoid(hero.Style(), heroDrive.X, heroDrive.Target, heroDrive.Z, heroDrive.Yaw, 0.0f);
		}

		// Eased both ways: up briskly, down slowly.
		if (cut)
		{
			cameraLift = demand;
		}
		else
		{
			cameraLift += (demand - cameraLift) * (1.0f - std::exp(-dt * (demand > cameraLift ? 7.0f : 1.8f)));
		}

		const float ceiling = bandAbove ? 1e6f : std::max(local.y, BandLow);
		local.y = std::min(local.y + cameraLift, ceiling);
		return origin + local;
	}

	void Showreel::Film(Engine::Scene& scene, float dt)
	{
		auto* cameras = scene.GetCameraSystem();

		if (!cameras)
		{
			return;
		}

		glm::vec3 car = origin + glm::vec3(heroDrive.X, 0.0f, heroDrive.Z);

		// The title's close shots trail the car's swerves a little, so it slews about the frame.
		if (cut)
		{
			eyeSmooth = car;
		}

		eyeSmooth.x += (car.x - eyeSmooth.x) * (1.0f - std::exp(-dt * 3.0f));
		eyeSmooth.y = car.y;
		eyeSmooth.z = car.z;

		if (mode == Mode::Title)
		{
			car = eyeSmooth;
		}

		const float u = std::clamp(shotTime / shotLength, 0.0f, 1.0f);
		const glm::quat yaw = glm::angleAxis(heroDrive.Yaw, glm::vec3(0, 1, 0));
		glm::vec3 eye(0.0f);
		glm::vec3 target(0.0f);
		float fov = 50.0f;

		switch (shot)
		{
		case Close:
		{
			// On a sphere round the car, turning with it: azimuth from behind (+Z) toward the
			// right flank, drifting through the shot.
			const float az = glm::radians(plan.Azimuth + plan.Drift * (u - 0.5f));
			const float el = glm::radians(plan.Elevation);
			const glm::vec3 offset(std::sin(az) * std::cos(el), std::sin(el), std::cos(az) * std::cos(el));
			// Big cars (trucks, the monster) get the same framing from further out.
			const glm::vec3 he = BodyHalfExtents(hero.Style());
			const float size = std::max(1.0f, he.z / 2.2f);
			glm::vec3 reachOut = offset * plan.Distance * size;

			// Never into the car: low shots stay outside a box round it (well clear of the nose
			// and tail, which the long lenses run right up to).
			if (reachOut.y < he.y * 2.0f + 1.4f)
			{
				const float needX = std::abs(reachOut.x) > 1e-3f ? (he.x + 1.6f) / std::abs(reachOut.x) : 1e9f;
				const float needZ = std::abs(reachOut.z) > 1e-3f ? (he.z + 2.4f) / std::abs(reachOut.z) : 1e9f;
				const float grow = std::min(needX, needZ);

				if (grow > 1.0f)
				{
					reachOut.x *= grow;
					reachOut.z *= grow;
				}
			}

			eye = car + yaw * (reachOut + glm::vec3(0.0f, 0.35f, 0.0f));
			target = car + yaw * glm::vec3(0.0f, plan.Height, plan.Lead);
			fov = plan.Fov;
			break;
		}
		case FrontLow: // Ahead of the car, low, looking back at it as it bears down.
			eye = car + glm::vec3(1.6f + 0.8f * std::sin(clock * 0.5f), 0.55f, -8.5f + 2.0f * u);
			target = car + glm::vec3(0.0f, 0.75f, 0.0f);
			fov = 48.0f;
			break;
		case Side: // Tracking alongside at door height, sliding forward along the car.
			eye = car + glm::vec3(5.4f, 1.0f, 3.0f - 6.0f * u);
			target = car + glm::vec3(0.0f, 0.7f, -1.5f);
			fov = 42.0f;
			break;
		case HighChase: // High and behind, the street opening out ahead.
			eye = car + glm::vec3(0.0f, 9.5f, 12.5f);
			target = car + glm::vec3(0.0f, 0.4f, -10.0f);
			fov = 55.0f;
			break;
		case LowRear: // Down by the rear bumper, the road pouring away under it.
			eye = car + glm::vec3(-1.5f, 0.5f, 6.0f);
			target = car + glm::vec3(0.0f, 1.0f, -14.0f);
			fov = 62.0f;
			break;
		case Orbit:
		{
			const float a = -1.0f + 2.6f * u;
			eye = car + glm::vec3(std::sin(a) * 8.0f, 2.4f + 1.2f * u, std::cos(a) * 8.0f);
			target = car + glm::vec3(0.0f, 0.7f, 0.0f);
			fov = 45.0f;
			break;
		}
		case Wheel: // Bolted to the flank by the front wheel, looking back down the side.
			eye = car + yaw * glm::vec3(BodyHalfExtents(hero.Style()).x + 0.55f, 0.42f, -2.0f);
			target = car + yaw * glm::vec3(BodyHalfExtents(hero.Style()).x + 0.7f, 0.35f, 9.0f);
			fov = 72.0f;
			break;
		case TopDown: // Almost straight down, a helicopter keeping up.
			eye = car + glm::vec3(0.6f, 48.0f, 11.0f);
			target = car + glm::vec3(0.0f, 0.0f, 1.5f);
			fov = 30.0f; // Long lens: high above the roofs, the car still big.
			break;
		case HighSide:
		default:
			eye = car + glm::vec3(-9.0f + 3.0f * u, 10.0f, 8.0f);
			target = car + glm::vec3(0.0f, 0.0f, -6.0f);
			fov = 50.0f;
			break;
		}

		// Shake: the camera rig can barely hold on. Angular (scaled by distance, so high shots
		// rattle as hard as close ones) plus a high-frequency rumble.
		const float base = mode == Mode::Title ? 0.8f : 0.2f;
		const float trauma = std::min(1.0f, base + kick);
		const float shake = trauma * trauma;
		const float dist = glm::length(target - eye);
		const glm::vec3 forward = glm::normalize(target - eye);
		const glm::vec3 right = glm::normalize(glm::cross(forward, glm::vec3(0, 1, 0)));
		const glm::vec3 upAxis = glm::cross(right, forward);
		// The original rig shake toned down 15% (there are no far shots to swing wildly).
		const float angle = (mode == Mode::Title ? 0.0425f : 0.0187f) * shake;
		const float rumble = (mode == Mode::Title ? 0.136f : 0.0595f);
		// Mostly a bob: the rig bouncing on the suspension, up and down far more than sideways.
		const float bob = (mode == Mode::Title ? 0.9f : 0.4f) * (0.6f * std::sin(clock * 8.7f) + 0.4f * std::sin(clock * 13.9f + 0.7f));
		target += (right * Noise(clock, 1.0f) * 0.6f + upAxis * (Noise(clock, 7.0f) + bob)) * dist * angle;
		eye += (right * Noise(clock * 2.1f, 3.0f) * 0.6f + upAxis * (Noise(clock * 2.1f, 5.0f) + bob * 0.6f)) * rumble * shake;
		eye = Clear(eye, dt);
		fx.Update(dt, eye);

		auto& camera = cameras->GetCamera();
		camera.SetFieldOfView(fov + 4.0f * kick);
		camera.LookAt(eye, target);

		if (cut)
		{
			cameras->RequestCameraCut();
			cut = false;
		}

		if (auto* render = scene.GetRenderServices(); render && render->Settings)
		{
			auto& blur = render->Settings->MotionBlur;
			blur.Enabled = true;
			blur.Mode = Swim::Render::MotionBlurMode::Objects;
			blur.Exposure = 0.5f;
			blur.CameraShare = shot == Wheel || shot == LowRear || shot == Close ? 0.45f : 0.65f;
			blur.Strength = 0.95f;
			blur.MaxBlur = 48.0f;
			blur.Samples = 8;
			auto& effects = render->Settings->Effects;
			// The edges streak toward the middle, where the car is.
			effects.ZoomBlur = mode == Mode::Title ? 0.17f : 0.12f;
			effects.ZoomCenter = { 0.5f, 0.55f };
			effects.Flash = 0.0f; // Clean cuts: white laid over the picture read as washed-out frames.
			effects.Letterbox = 0.0f;
			effects.ChromaticAberration = 0.0012f + 0.002f * kick;
			effects.Vignette = 0.45f;
			render->Settings->Grade.GrainSeed = static_cast<std::uint32_t>(clock * 30.0f);
		}
	}

} // namespace Game::Racing

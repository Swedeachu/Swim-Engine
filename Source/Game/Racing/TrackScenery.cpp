#include "Game/MeshDetail.h"
#include "Game/Racing/TrackScenery.h"
#include "Game/Racing/Tunnels.h"
#include "Game/Racing/CourseFile.h"
#include "Game/Racing/ClipCheck.h"
#include "Game/Racing/FlickerCheck.h"
#include "Game/Racing/DriveCheck.h"

#include "Engine/Components/Light.h"
#include "Engine/Components/MeshRenderer.h"
#include "Engine/Components/Transform.h"
#include "Engine/Platform/FileSystem.h"
#include "Engine/Systems/Physics/PhysicsWorld.h"
#include "Engine/Systems/Renderer/Runtime/MeshLibrary.h"
#include "Engine/Systems/Renderer/Runtime/RenderServices.h"
#include "Engine/Systems/Scene/Scene.h"
#include "Game/Racing/CarModel.h"
#include "Game/Racing/RacingContent.h"
#include "Game/Racing/RacingTextures.h"
#include "Game/Racing/RacingWork.h"
#include "Game/Racing/SceneryProps.h"
#include "Game/Racing/SceneryTextures.h"

#include <glm/gtc/constants.hpp>
#include <glm/gtc/quaternion.hpp>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <functional>
#include <future>
#include <map>
#include <string>
#include <utility>

namespace Game::Racing
{

	namespace
	{

		constexpr float ChunkSize = 192.0f;
		constexpr float RoadRepeat = 24.0f; // Metres of road per texture repeat.
		constexpr float TunnelHeight = 7.0f;
		constexpr int NightLightBudget = 260;
		constexpr int DayLightBudget = 90;

		std::int64_t ChunkKey(const glm::vec3& p)
		{
			const auto cx = static_cast<std::int64_t>(std::floor(p.x / ChunkSize));
			const auto cz = static_cast<std::int64_t>(std::floor(p.z / ChunkSize));
			return (cx + 100000) * 1000003 + (cz + 100000);
		}

		glm::quat FrameRotation(const glm::vec3& forward, const glm::vec3& upHint)
		{
			const glm::vec3 f = glm::normalize(forward);
			const glm::vec3 r = glm::normalize(glm::cross(f, upHint));
			const glm::vec3 u = glm::cross(r, f);
			return glm::quat_cast(glm::mat3(r, u, -f));
		}

		struct ThemeGround
		{
			GroundKind Primary;
			GroundKind Secondary;
			GroundKind Steep;
			glm::vec3 Tint{ 1.0f };
			float Tile = 8.0f;
		};

		ThemeGround GroundFor(const TrackTheme& theme)
		{
			switch (theme.Kind)
			{
			case Scenery::City:
				return { GroundKind::Pavement, GroundKind::Grass, GroundKind::Rock, { 1.0f, 1.0f, 1.0f }, 6.0f };
			case Scenery::Harbor:
				return { GroundKind::Pavement, GroundKind::Gravel, GroundKind::Rock, { 0.7f, 0.72f, 0.74f }, 6.0f };
			case Scenery::Canyon:
				return { GroundKind::Sand, GroundKind::Dirt, GroundKind::RedRock, { 1.0f, 0.88f, 0.75f }, 10.0f };
			case Scenery::Alpine:
				return { GroundKind::Grass, GroundKind::Snow, GroundKind::Rock, { 0.86f, 0.9f, 0.93f }, 8.0f };
			case Scenery::Eastern:
				return { GroundKind::Pavement, GroundKind::Grass, GroundKind::Rock, { 0.78f, 0.74f, 0.72f }, 5.0f };
			case Scenery::Tropical:
				return { GroundKind::Grass, GroundKind::Sand, GroundKind::Rock, { 1.05f, 1.1f, 0.9f }, 8.0f };
			case Scenery::Refinery:
				return { GroundKind::Dirt, GroundKind::Gravel, GroundKind::Rock, { 1.0f, 0.88f, 0.75f }, 8.0f };
			case Scenery::Forest:
				return { GroundKind::Grass, GroundKind::Dirt, GroundKind::Rock, { 0.85f, 1.0f, 0.85f }, 8.0f };
			case Scenery::Italian:
				return { GroundKind::Grass, GroundKind::DryGrass, GroundKind::Rock, { 1.05f, 1.0f, 0.82f }, 8.0f };
			case Scenery::Freeway:
				return { GroundKind::DryGrass, GroundKind::Gravel, GroundKind::Rock, { 0.7f, 0.75f, 0.7f }, 8.0f };
			}

			return {};
		}

		// Barrier look by environment.
		enum class BarrierKind
		{
			Jersey,
			Guardrail,
			Stone,
		};

		BarrierKind BarrierFor(Scenery kind)
		{
			switch (kind)
			{
			case Scenery::City:
			case Scenery::Harbor:
			case Scenery::Refinery:
			case Scenery::Freeway:
				return BarrierKind::Jersey;
			case Scenery::Italian:
			case Scenery::Eastern:
				return BarrierKind::Stone;
			default:
				return BarrierKind::Guardrail;
			}
		}

		struct ChunkGeometry
		{
			FlatMesh Flat;
			UvMesh Facade;
			UvMesh Rock;
			UvMesh Leaf;
			UvMesh Sign;
			UvMesh Screen;
			UvMesh Crowd;
			UvMesh Arrows;
			glm::vec3 Anchor{ 0.0f };
		};

	} // namespace

	// What Prepare worked out, until and after it is registered and spawned.
	struct TrackScenery::Content
	{
		enum Material : std::size_t
		{
			Road,
			Branch,
			Ground, // Three: primary, secondary, steep.
			Concrete = Ground + 3,
			Tunnel,
			Facade,
			Rock,
			Props,
			Foliage,
			Signs,
			River,
			Sea,
			Screens, // One for each picture.
			Arrows = Screens + ScreenFrames,
			People = Arrows + ArrowFrames,
			Ways = People + CrowdFrames, // The ground of each shortcut that is no street.
			MaterialCount = Ways + 3,
		};

		struct Mesh
		{
			std::string Name;
			Swim::Assets::MeshAsset Asset; // Empty once registered.
			std::size_t Material = Road;
			bool Shadows = false;
			MeshHandle Handle{};
		};

		struct Lamp
		{
			glm::vec3 Position;
			glm::vec3 Color;
			float Intensity = 0.0f;
			float Range = 0.0f;
		};

		struct Parked
		{
			glm::vec3 Position;
			float Yaw = 0.0f;
			BodyStyle Style = BodyStyle::Sedan;
			int Paint = 0;
		};

		struct Mover
		{
			SceneryMover What; // Without its mesh.
			std::size_t Mesh = 0;
			// Its path, and how far along it each point is.
			std::vector<glm::vec3> Line;
			std::vector<float> Along;
		};

		struct Moving
		{
			std::size_t Mover = 0;
			int Index = 0;
			entt::entity Entity = entt::null;
			bool Shown = true;
		};

		struct Collider
		{
			glm::vec3 Centre;
			glm::vec3 Half{ 0.0f };		   // A box...
			std::vector<glm::vec3> Points; // ...or, with points, their hull.
			std::uint32_t Layer = 0;
			std::uint64_t Tag = 0;
			bool Wall = false;
		};

		bool Visuals = false;
		std::array<PreparedMaterial, MaterialCount> Materials;
		std::array<std::uint32_t, MaterialCount> MaterialIds{};
		std::array<std::vector<std::string>, MaterialCount> TextureNames;
		std::size_t RegisteredMaterials = 0;
		std::vector<Mesh> Meshes;
		std::size_t RegisteredMeshes = 0;
		std::vector<Lamp> Lamps;
		std::vector<Parked> ParkedCars;
		std::vector<Collider> Colliders;
		std::vector<Mover> Movers;
		std::vector<SceneryBurst> Bursts;
		std::vector<SceneryBurst> Thrown;
		int Playing = -1; // The stunt whose show is on,
		float Clock = 0.0f; // where it is,
		float Heard = 0.0f; // and up to when its bursts are out.
		bool Asked = false;
		// Of each kind of loose thing its body and (a board's) print; no mesh: the highest number.
		static constexpr std::size_t NoMesh = static_cast<std::size_t>(-1);
		std::array<std::array<std::size_t, 2>, static_cast<std::size_t>(LooseKind::Count)> LooseMeshes{};
		std::array<std::size_t, LoosePieceCount> PieceMeshes{};
		// While it is in a scene:
		std::vector<std::array<entt::entity, 2>> Loose;
		std::vector<Moving> Parts;
		struct Flicker
		{
			entt::entity Entity = entt::null;
			std::size_t First = Screens; // Its pictures' materials,
			int Pictures = ScreenFrames; // how many,
			int Offset = 0;				 // and which one it starts at.
		};
		std::vector<Flicker> Flickers;
		double Time = 0.0;
		int Picture = -1;
	};

	TrackScenery::TrackScenery() = default;
	TrackScenery::~TrackScenery() = default;
	TrackScenery::TrackScenery(TrackScenery&&) noexcept = default;
	TrackScenery& TrackScenery::operator=(TrackScenery&&) noexcept = default;

	const TrackScenery::Cell& TrackScenery::CellAt(float x, float z) const
	{
		const int ix = std::clamp(static_cast<int>(std::round((x - fieldOrigin.x) / fieldCell)), 0, fieldW - 1);
		const int iz = std::clamp(static_cast<int>(std::round((z - fieldOrigin.y) / fieldCell)), 0, fieldH - 1);
		return field[static_cast<std::size_t>(iz * fieldW + ix)];
	}

	void TrackScenery::Prepare(const Track& t, int trackIndex, bool visuals, const std::filesystem::path& textures, const std::atomic<bool>* cancelled)
	{
		const auto stopped = [cancelled] { return cancelled && cancelled->load(std::memory_order_relaxed); };
		content = std::make_unique<Content>();
		content->Visuals = visuals;
		track = &t;
		kind = t.GetTheme().Kind;
		stats = {};
		const TrackTheme& theme = t.GetTheme();
		const std::string prefix = "Racing/T" + std::to_string(trackIndex) + "/";
		const std::uint32_t seed = theme.Seed;
		BuildField(t);

		// --- Materials -----------------------------------------------------------------------
		const ThemeGround ground = GroundFor(theme);
		const float wet = std::clamp(theme.Rain, 0.0f, 1.0f);

		// The images are drawn on helper threads while this one works out the geometry.
		std::vector<std::function<void()>> pictures;
		std::future<void> painting;

		if (visuals && !inspecting)
		{
			// The gritty detail tiles (Tools/RacingTextures); without them the procedural grain stays.
			LoadTextureDetail(textures);

			const auto lanes = t.GetLanesPerSide();
			const float laneWidth = t.GetLaneWidth();
			const float hw = t.Main().Samples.front().HalfWidth;
			const auto lineSet = [laneWidth](float halfWidth, int lanesPerSide, bool centreDouble)
			{
				std::vector<RoadLine> lines;
				const float width = 2.0f * halfWidth;
				const float edge = std::min(static_cast<float>(lanesPerSide) * laneWidth + 0.3f, halfWidth - 0.4f);
				const glm::vec3 white(0.92f, 0.92f, 0.88f);
				const glm::vec3 yellow(0.95f, 0.72f, 0.1f);
				lines.push_back({ 0.5f - edge / width, 0.18f / width, white, false, false });
				lines.push_back({ 0.5f + edge / width, 0.18f / width, white, false, false });

				for (int k = 1; k < lanesPerSide; ++k)
				{
					const float off = static_cast<float>(k) * laneWidth / width;
					lines.push_back({ 0.5f - off, 0.14f / width, white, true, false });
					lines.push_back({ 0.5f + off, 0.14f / width, white, true, false });
				}

				lines.push_back({ 0.5f, centreDouble ? 0.32f / width : 0.15f / width, centreDouble ? yellow : white, !centreDouble, centreDouble });
				return lines;
			};
			const glm::vec3 asphalt = theme.Night ? glm::vec3(0.17f, 0.17f, 0.18f) : kind == Scenery::Canyon ? glm::vec3(0.5f, 0.42f, 0.34f) : kind == Scenery::Refinery ? glm::vec3(0.42f, 0.375f, 0.32f) : glm::vec3(0.405f, 0.395f, 0.37f); // Dust lies on a desert's.
			pictures.push_back([=, this]
			{
				const TextureImage road = MakeRoadTexture(lineSet(hw, lanes, true), asphalt * (1.0f - 0.25f * wet), 0.6f, seed, 2.0f * hw, RoadRepeat);
				MaterialSpec spec;
				spec.Name = prefix + "road";
				spec.Color = &road;
				const TextureImage surface = MakeRoadSurface(road, wet, seed + 3u);
				const TextureImage normal = MakeNormalFromColor(road, 0.7f);
				spec.Surface = &surface;
				spec.Normal = &normal;
				spec.Roughness = 1.0f;
				content->Materials[Content::Road] = PrepareMaterial(spec);
			});
			pictures.push_back([=, this, &t, &theme]
			{
				const float bhw = t.GetPathCount() > 1 ? t.GetPath(1).Samples.front().HalfWidth : hw;
				const TextureImage road = MakeRoadTexture(lineSet(bhw, 1, false), asphalt * 1.08f * (1.0f - 0.25f * wet), 0.9f, seed + 1u, 2.0f * bhw, RoadRepeat);
				MaterialSpec spec;
				spec.Name = prefix + "branch";
				spec.Color = &road;
				const TextureImage surface = MakeRoadSurface(road, wet, seed + 4u);
				const TextureImage normal = MakeNormalFromColor(road, 0.7f);
				spec.Surface = &surface;
				spec.Normal = &normal;
				spec.Roughness = 1.0f;
				content->Materials[Content::Branch] = PrepareMaterial(spec);
			});
			const GroundKind kinds[3] = { ground.Primary, ground.Secondary, ground.Steep };

			for (int i = 0; i < 3; ++i)
			{
				pictures.push_back([=, this]
				{
					TextureImage image = MakeGroundTexture(kinds[i], ground.Tint, seed + 10u + static_cast<std::uint32_t>(i));

					if (i == 1 && kind != Scenery::Alpine && kind != Scenery::Tropical)
					{
						// Patches of the second ground sit in the first one, they are not another country:
						// most of the way to its colour.
						const auto mean = [](const TextureImage& of)
						{
							glm::vec3 sum(0.0f);

							for (int y = 0; y < of.Height; y += 8)
							{
								for (int x = 0; x < of.Width; x += 8)
								{
									sum += of.Get(x, y);
								}
							}

							return sum / static_cast<float>((of.Height / 8) * (of.Width / 8));
						};
						const glm::vec3 shift = (mean(MakeGroundTexture(kinds[0], ground.Tint, seed + 10u)) - mean(image)) * 0.65f;

						for (int y = 0; y < image.Height; ++y)
						{
							for (int x = 0; x < image.Width; ++x)
							{
								image.Set(x, y, glm::clamp(image.Get(x, y) + shift, glm::vec3(0.0f), glm::vec3(1.0f)));
							}
						}
					}

					MaterialSpec spec;
					spec.Name = prefix + "ground" + std::to_string(i);
					spec.Color = &image;
					const TextureImage surface = MakeSurfaceFromColor(image,
						kinds[i] == GroundKind::Pavement && wet > 0.3f ? 0.35f : (kinds[i] == GroundKind::Snow ? 0.55f : 0.88f), 0.25f, false, seed + 60u + static_cast<std::uint32_t>(i));
					const TextureImage normal = MakeNormalFromColor(image, 1.5f);
					spec.Surface = &surface;
					spec.Normal = &normal;
					spec.Roughness = 1.0f;
					// Paving keeps its slabs square to the mesh; everything that grew or fell there does not repeat.
					spec.LandTile = kinds[i] == GroundKind::Pavement ? 0.0f : i == 2 ? 14.0f : ground.Tile;
					content->Materials[Content::Ground + static_cast<std::size_t>(i)] = PrepareMaterial(spec);
				});
			}
			pictures.push_back([=, this, &t, &theme]
			{
				const bool tags = kind == Scenery::City || kind == Scenery::Harbor || kind == Scenery::Freeway || kind == Scenery::Refinery || kind == Scenery::Eastern;
				const TextureImage concrete = MakeConcreteTexture(glm::vec3(1.0f), theme.Accent, seed + 20u, tags);
				MaterialSpec spec;
				spec.Name = prefix + "concrete";
				spec.Color = &concrete;
				const TextureImage concreteSurface = MakeSurfaceFromColor(concrete, wet > 0.3f ? 0.4f : 0.72f, 0.35f, false, seed + 64u);
				spec.Surface = &concreteSurface;
				const TextureImage concreteNormal = MakeNormalFromColor(concrete, 2.0f, false);
				spec.Normal = &concreteNormal;
				spec.Roughness = 1.0f;
				content->Materials[Content::Concrete] = PrepareMaterial(spec);
			});
			pictures.push_back([=, this, &theme]
			{
				MaterialSpec spec;
				const TunnelImages images = MakeTunnelTextures(TunnelStyleFor(kind), theme.Accent, kind == Scenery::Canyon ? glm::vec3(0.74f, 0.38f, 0.21f) : glm::vec3(0.5f, 0.46f, 0.4f), seed + 21u);
				const TextureImage& tunnel = images.Color;
				spec.Name = prefix + "tunnel";
				spec.Color = &tunnel;
				const TextureImage tunnelSurface = MakeSurfaceFromColor(tunnel, images.Roughness, 0.25f, false, seed + 65u);
				spec.Surface = &tunnelSurface;
				const TextureImage tunnelNormal = MakeNormalFromColor(tunnel, 2.5f, false);
				spec.Emissive = &images.Glow;
				spec.EmissiveFactor = glm::vec3(theme.Night ? 0.55f : 1.1f);
				spec.Normal = &tunnelNormal;
				spec.Roughness = 1.0f;
				content->Materials[Content::Tunnel] = PrepareMaterial(spec);
			});
			pictures.push_back([=, this, &t, &theme]
			{
				glm::vec3 stucco(0.92f, 0.85f, 0.7f);

				if (kind == Scenery::Tropical)
				{
					stucco = glm::vec3(0.98f, 0.7f, 0.62f);
				}
				else if (kind == Scenery::Italian)
				{
					stucco = glm::vec3(0.92f, 0.72f, 0.45f);
				}
				else if (kind == Scenery::City || kind == Scenery::Freeway)
				{
					stucco = glm::vec3(0.75f, 0.74f, 0.72f);
				}

				FacadeImages facade = MakeFacades(stucco, theme.Night ? 0.42f : 0.0f, seed + 30u);

				if (wet > 0.3f)
				{
					// Rain on the walls: everything shines a little.
					for (std::size_t i = 1; i < facade.Surface.Pixels.size(); i += 4)
					{
						facade.Surface.Pixels[i] = static_cast<std::uint8_t>(static_cast<float>(facade.Surface.Pixels[i]) * (1.0f - 0.4f * wet));
					}
				}

				MaterialSpec spec;
				spec.Name = prefix + "facade";
				spec.Color = &facade.Color;
				spec.Normal = &facade.Normal;
				spec.Surface = &facade.Surface;
				spec.Emissive = &facade.Emissive;
				spec.EmissiveFactor = glm::vec3(theme.Night ? 1.5f : 0.0f);
				spec.Roughness = 1.0f;
				spec.Metallic = 1.0f;
				content->Materials[Content::Facade] = PrepareMaterial(spec);
			});
			pictures.push_back([=, this, &t, &theme]
			{
				const TextureImage rock = MakeGroundTexture(kind == Scenery::Canyon ? GroundKind::RedRock : GroundKind::Rock, glm::vec3(1.0f), seed + 40u);
				MaterialSpec spec;
				spec.Name = prefix + "rock";
				spec.Color = &rock;
				const TextureImage rockSurface = MakeSurfaceFromColor(rock, 0.85f, 0.3f, false, seed + 67u);
				spec.Surface = &rockSurface;
				const TextureImage rockNormal = MakeNormalFromColor(rock, 4.0f);
				spec.Normal = &rockNormal;
				spec.Roughness = 1.0f;
				spec.LandTile = 9.0f;
				content->Materials[Content::Rock] = PrepareMaterial(spec);
			});
			pictures.push_back([=, this, &t, &theme]
			{
				const PaletteImages palette = MakeEnvPalette(theme);
				MaterialSpec spec;
				spec.Name = prefix + "props";
				spec.Color = &palette.Color;
				spec.Cells = PaletteGrid;
				spec.Surface = &palette.Surface;
				spec.Emissive = &palette.Emissive;
				spec.EmissiveFactor = glm::vec3(theme.Night ? 6.0f : 3.0f);
				spec.Metallic = 1.0f;
				spec.Roughness = 1.0f;
				content->Materials[Content::Props] = PrepareMaterial(spec);
			});
			pictures.push_back([=, this, &t, &theme]
			{
				const TextureImage leaves = MakeFoliageAtlas(theme, seed + 90u);
				MaterialSpec spec;
				spec.Name = prefix + "foliage";
				spec.Color = &leaves;
				spec.Roughness = wet > 0.3f ? 0.45f : 0.72f;
				spec.Masked = true;
				spec.Cutoff = 0.32f; // Under a half: the leaves keep their cover in the distance.
				spec.DoubleSided = true;
				content->Materials[Content::Foliage] = PrepareMaterial(spec);
			});
			pictures.push_back([=, this, &t, &theme]
			{
				const TextureImage signs = MakeSignAtlas(theme, seed + 91u);
				MaterialSpec spec;
				spec.Name = prefix + "signs";
				spec.Color = &signs;
				spec.Emissive = theme.Night ? &signs : nullptr;
				spec.EmissiveFactor = glm::vec3(theme.Night ? 1.3f : 0.0f);
				spec.Roughness = 0.55f;
				content->Materials[Content::Signs] = PrepareMaterial(spec);
			});
			for (int frame = 0; frame < ScreenFrames; ++frame)
			{
				pictures.push_back([=, this, &t, &theme]
				{
					const TextureImage picture = MakeScreenFrame(theme, frame);
					MaterialSpec spec;
					spec.Name = prefix + "screen" + std::to_string(frame);
					spec.Emissive = &picture;
					spec.EmissiveFactor = glm::vec3(theme.Night ? 3.0f : 3.6f);
					spec.Tint = glm::vec3(0.03f);
					spec.Roughness = 0.4f;
					content->Materials[static_cast<std::size_t>(Content::Screens + frame)] = PrepareMaterial(spec);
				});
			}
			for (int frame = 0; frame < ArrowFrames; ++frame)
			{
				pictures.push_back([=, this]
				{
					const TextureImage picture = MakeArrowFrame(frame);
					MaterialSpec spec;
					spec.Name = prefix + "arrows" + std::to_string(frame);
					spec.Color = &picture;
					spec.Emissive = &picture;
					spec.EmissiveFactor = glm::vec3(theme.Night ? 5.0f : 7.0f);
					spec.Tint = glm::vec3(0.25f);
					spec.Roughness = 0.5f;
					spec.Masked = true;
					spec.Cutoff = 0.2f;
					spec.DoubleSided = true;
					content->Materials[static_cast<std::size_t>(Content::Arrows + frame)] = PrepareMaterial(spec);
				});
			}
			for (int frame = 0; frame < CrowdFrames; ++frame)
			{
				pictures.push_back([=, this, &theme]
				{
					const TextureImage picture = MakeCrowdFrame(theme, seed + 90u, frame);
					MaterialSpec spec;
					spec.Name = prefix + "crowd" + std::to_string(frame);
					spec.Color = &picture;
					spec.Roughness = 0.8f;
					spec.Masked = true;
					spec.Cutoff = 0.35f;
					spec.DoubleSided = true;
					content->Materials[static_cast<std::size_t>(Content::People + frame)] = PrepareMaterial(spec);
				});
			}

			for (const bool sea : { false, true })
			{
				MaterialSpec spec;
				spec.Name = prefix + (sea ? "sea" : "river");
				spec.Tint = kind == Scenery::Tropical ? glm::vec3(0.02f, 0.25f, 0.32f) : kind == Scenery::Alpine ? glm::vec3(0.05f, 0.2f, 0.24f)
					: kind == Scenery::Canyon													  ? glm::vec3(0.09f, 0.13f, 0.1f)
																								  : glm::vec3(0.03f, 0.1f, 0.12f);
				spec.Roughness = 0.09f;
				spec.Water = true;
				spec.NormalScale = sea ? 1.25f : 1.0f;
				spec.Flow = sea ? 0.35f : kind == Scenery::Alpine || kind == Scenery::Canyon ? 5.0f : 2.2f;
				content->Materials[sea ? Content::Sea : Content::River] = PrepareMaterial(spec);
			}
			for (int w = 0; w < 3; ++w)
			{
				const WayStyle style = w + 1 < t.GetPathCount() ? t.GetPath(w + 1).Style : WayStyle::Street;
				pictures.push_back([=, this]
				{
					const std::uint32_t own = seed + 700u + static_cast<std::uint32_t>(w);
					const bool boards = style == WayStyle::Boardwalk;
					const bool dirt = style == WayStyle::Dirt;
					const bool paved = style == WayStyle::Market || style == WayStyle::Stairs;
					const TextureImage image = style == WayStyle::Street ? TextureImage(4, 4)
						: boards									 ? MakePlankTexture(glm::vec3(kind == Scenery::Tropical ? 1.15f : 0.85f), own)
						: dirt										 ? MakeGroundTexture(kind == Scenery::Alpine ? GroundKind::Snow : kind == Scenery::Canyon ? GroundKind::Sand : GroundKind::Dirt, kind == Scenery::Canyon ? glm::vec3(1.0f, 0.72f, 0.52f) : ground.Tint, own)
						: paved										 ? MakeGroundTexture(GroundKind::Pavement, kind == Scenery::Italian ? glm::vec3(1.1f, 0.95f, 0.78f) : glm::vec3(0.95f, 0.9f, 0.86f), own)
																	 : MakeGroundTexture(GroundKind::Gravel, glm::vec3(0.8f, 0.76f, 0.7f), own);
					MaterialSpec spec;
					spec.Name = prefix + "way" + std::to_string(w);
					spec.Color = &image;
					const TextureImage surface = MakeSurfaceFromColor(image, wet > 0.3f && !dirt ? 0.4f : 0.86f, 0.25f, false, own + 5u);
					const TextureImage normal = MakeNormalFromColor(image, 1.4f);
					spec.Surface = &surface;
					spec.Normal = &normal;
					spec.Roughness = 1.0f;
					spec.LandTile = dirt ? ground.Tile : 0.0f;
					content->Materials[Content::Ways + static_cast<std::size_t>(w)] = PrepareMaterial(spec);
				});
			}

			painting = std::async(std::launch::async,
				[&pictures, stopped]
				{
					// Few at a time: each one spreads its own rows over more threads.
					ForEachTask(static_cast<int>(pictures.size()),
						[&](int i)
						{
							if (!stopped())
							{
								pictures[static_cast<std::size_t>(i)]();
							}
						},
						4);
				});
		}

		// Meshes are collected here and turned into assets together, on several threads.
		struct Shape
		{
			std::string Name;
			UvMesh Uv;
			FlatMesh Flat;
			std::size_t Material = Content::Road;
			bool Shadows = false;
		};
		std::vector<Shape> geometry;
		int meshCounter = 0;
		// Where two roads run as one, one of them builds the edge (both have its collider).
		const auto built = [&](int pi, const glm::vec3& e, bool wall)
		{
			for (int q = 0; q < pi; ++q)
			{
				const TrackPath& other = t.GetPath(q);
				const TrackLocation on = t.LocateNear(q, e);

				if (!on.Valid || std::abs(on.Height) > 0.4f)
				{
					continue;
				}

				const TrackSample& there = other.Samples[static_cast<std::size_t>(on.Index)];

				if (std::abs(std::abs(on.Lateral) - there.HalfWidth) < (wall ? 0.25f : 0.6f) && !(wall && (there.Flags & (on.Lateral > 0.0f ? TrackNoWallRight : TrackNoWallLeft))))
				{
					return true;
				}
			}

			return false;
		};

		const auto addUv = [&](const std::string& name, UvMesh& mesh, std::size_t material, bool shadows)
		{
			if (!visuals || mesh.Empty())
			{
				return;
			}

			stats.Triangles += static_cast<int>(mesh.TriangleCount());
			geometry.push_back({ prefix + name + std::to_string(meshCounter++), std::move(mesh), {}, material, shadows });
			mesh = UvMesh();
		};
		const auto addFlat = [&](const std::string& name, FlatMesh& mesh, bool shadows)
		{
			if (!visuals || mesh.TriangleCount() == 0)
			{
				return;
			}

			stats.Triangles += static_cast<int>(mesh.TriangleCount());
			geometry.push_back({ prefix + name + std::to_string(meshCounter++), {}, std::move(mesh), Content::Props, shadows });
			mesh = FlatMesh();
		};

		// --- Physics -------------------------------------------------------------------------
		const auto staticHull = [&](const glm::vec3& centre, std::vector<glm::vec3> points, std::uint32_t layer, std::uint64_t tag, bool wall)
		{
			content->Colliders.push_back({ centre, glm::vec3(0.0f), std::move(points), layer, tag, wall });
		};

		extras = PlaceExtras(t);
		faults.insert(faults.end(), extras.Faults.begin(), extras.Faults.end());

		// --- Road, barriers and tunnels per path -----------------------------------------------
		const BarrierKind barrier = BarrierFor(kind);
		std::map<std::int64_t, ChunkGeometry> chunks;
		const auto chunk = [&](const glm::vec3& p) -> ChunkGeometry&
		{
			auto& c = chunks[ChunkKey(p)];
			c.Anchor = p;
			return c;
		};
		int lights = 0;
		const int lightBudget = theme.Night ? NightLightBudget : DayLightBudget;
		const auto addLight = [&](const glm::vec3& position, const glm::vec3& color, float intensity, float range)
		{
			if (lights >= lightBudget)
			{
				return false;
			}

			content->Lamps.push_back({ position, color, intensity, range });
			++lights;
			return true;
		};

		for (int pi = 0; pi < t.GetRoadCount() && !stopped(); ++pi)
		{
			const TrackPath& path = t.GetPath(pi);
			const auto& samples = path.Samples;
			const int n = static_cast<int>(samples.size());
			const int last = path.Closed ? n : n - 1;
			constexpr float lift = 0.0f;
			const bool way = pi > 0 && pi <= 3 && !path.Shut && path.Style != WayStyle::Street;
			const std::size_t material = way ? Content::Ways + static_cast<std::size_t>(pi - 1) : pi == 0 || path.Shut ? Content::Road : Content::Branch;
			const auto at = [&](int i) -> const TrackSample&
			{
				return samples[static_cast<std::size_t>(((i % n) + n) % n)];
			};
			const auto isTunnel = [&](int i)
			{
				return (at(i).Flags & TrackTunnel) != 0;
			};
			// Against a cliff the outer side is a gallery: pillars, and the view between them.
			const auto isGallery = [&](int i, float side)
			{
				const float corner = pi == 0 ? t.CornerAt(at(i).Distance) : 0.0f;
				return pi == 0 && theme.Kind != Scenery::Tropical && ZoneAt(t.GetDesign(), corner, -side) == ZoneKind::Cliff && ZoneAt(t.GetDesign(), corner, side) != ZoneKind::Cliff;
			};

			// Road surface (chunks of 40 samples), the kerb verge and a skirt down to the ground.
			UvMesh road;
			UvMesh verge;
			int inChunk = 0;

			for (int i = 0; i < last; ++i)
			{
				const TrackSample& a = at(i);
				const TrackSample& b = at(i + 1);
				const float va = a.Distance / RoadRepeat;
				float vb = b.Distance / RoadRepeat;

				if (vb < va)
				{
					vb = va + path.Spacing / RoadRepeat; // Across the loop's seam.
				}

				// Only what is its own: where it runs into the main road that road is drawn.
				const glm::vec3 la = a.Position + a.Right * a.OpenLeft;
				const glm::vec3 ra = a.Position + a.Right * a.OpenRight;
				const glm::vec3 lb = b.Position + b.Right * b.OpenLeft;
				const glm::vec3 rb = b.Position + b.Right * b.OpenRight;
				const auto u = [](const TrackSample& s, float side) { return 0.5f + 0.5f * side / s.HalfWidth; };

				if ((a.Flags & b.Flags & TrackGap) == 0 && std::max(a.OpenRight - a.OpenLeft, b.OpenRight - b.OpenLeft) > 0.05f)
				{
					// Counter-clockwise from above: left-a, right-a... forward is -Z-ish; order la, lb, rb, ra.
					constexpr float Tile = 4.0f; // Of paving, boards and dirt.
					const float slope = (b.Position.y - a.Position.y) / path.Spacing;

					if (way && path.Style == WayStyle::Stairs && std::abs(slope) > 0.03f && a.OpenRight - a.OpenLeft > a.HalfWidth * 1.9f)
					{
						// Steps, half above and half below the slope the cars drive on.
						constexpr int Steps = 2;
						const float rise = slope * path.Spacing / static_cast<float>(Steps);
						const glm::vec3 forward = glm::normalize(glm::vec3(a.Forward.x, 0.0f, a.Forward.z));

						for (int k = 0; k < Steps; ++k)
						{
							const float t0 = static_cast<float>(k) / Steps;
							const float t1 = static_cast<float>(k + 1) / Steps;
							const glm::vec3 half(0.0f, rise * 0.5f, 0.0f);
							const glm::vec3 l0 = glm::mix(la, lb, t0);
							const glm::vec3 r0 = glm::mix(ra, rb, t0);
							const glm::vec3 l1 = glm::mix(la, lb, t1);
							const glm::vec3 r1 = glm::mix(ra, rb, t1);
							const float w = 2.0f * a.HalfWidth / Tile;
							const float d0 = (a.Distance + path.Spacing * t0) / Tile;
							const float d1 = (a.Distance + path.Spacing * t1) / Tile;
							road.Quad(l0 + half, l1 - half, r1 - half, r0 + half, { 0.0f, -d0 }, { 0.0f, -d1 }, { w, -d1 }, { w, -d0 }, a.Up);
							road.Quad(l0 - half, r0 - half, r0 + half, l0 + half, { 0.0f, 0.0f }, { w, 0.0f }, { w, 0.05f }, { 0.0f, 0.05f }, rise > 0.0f ? -forward : forward);
							// A pale edge on every step, so they read as steps at speed.
							const float edge = rise > 0.0f ? 1.0f : -1.0f;
							const glm::vec3 nose = (rise > 0.0f ? l0 + r0 : l1 + r1) * 0.5f + glm::vec3(0.0f, std::abs(rise) * 0.5f, 0.0f) + forward * edge * 0.13f;
							chunk(nose).Flat.Box(nose, { glm::length(r0 - l0) * 0.5f - 0.05f, 0.012f, 0.12f }, Basis(a.Right, a.Up), EnvStucco);
						}
					}
					else if (way)
					{
						road.Quad(la, lb, rb, ra, { a.OpenLeft / Tile, -a.Distance / Tile }, { b.OpenLeft / Tile, -b.Distance / Tile }, { b.OpenRight / Tile, -b.Distance / Tile }, { a.OpenRight / Tile, -a.Distance / Tile }, a.Up);
					}
					else
					road.Quad(la, lb, rb, ra, { u(a, a.OpenLeft), -va }, { u(b, b.OpenLeft), -vb }, { u(b, b.OpenRight), -vb }, { u(a, a.OpenRight), -va }, a.Up);
				}

				for (const float side : { -1.0f, 1.0f })
				{
					// No kerb over a gap, nor along the edge that lies in the main road.
					if ((a.Flags & b.Flags & TrackGap) || (side > 0.0f ? a.OpenRight < a.HalfWidth - 0.1f || b.OpenRight < b.HalfWidth - 0.1f : a.OpenLeft > 0.1f - a.HalfWidth || b.OpenLeft > 0.1f - b.HalfWidth) ||
						a.OpenRight - a.OpenLeft < 0.1f)
					{
						continue;
					}

					// Where two roads run into each other the kerb of one would be paved across the lanes
					// of the other.
					const std::uint16_t open = side > 0.0f ? TrackNoWallRight | TrackArrowsRight : TrackNoWallLeft | TrackArrowsLeft;

					if ((a.Flags & open) && (b.Flags & open))
					{
						const auto onRoad = [&](const TrackSample& s, float out)
						{
							const glm::vec3 point = s.Position + s.Right * side * (s.HalfWidth + out);

							for (int q = 0; q < t.GetRoadCount(); ++q)
							{
								const auto& samples = t.GetPath(q).Samples;

								if (q == pi)
								{
									continue;
								}

								const TrackLocation on = t.LocateNear(q, point);

								if (on.Valid && std::abs(on.Height) < 1.0f && std::abs(on.Lateral) < samples[static_cast<std::size_t>(on.Index)].HalfWidth && on.Along > 0.5f && (q == 0 || on.Along < t.GetPath(q).Length - 0.5f))
								{
									return true;
								}
							}

							return false;
						};

						if (onRoad(a, 1.2f) && onRoad(b, 1.2f))
						{
							continue;
						}
					}

					const TrackSample& s0 = a;
					const TrackSample& s1 = b;
					// Another road has this edge already; where it takes over, this one dips under it.
					const auto had = [&](const TrackSample& s) { return pi > 0 && built(pi, s.Position + s.Right * side * s.HalfWidth, false); };
					const bool had0 = had(s0);
					const bool had1 = had(s1);

					if (had0 && had1)
					{
						continue;
					}

					const glm::vec3 e0 = s0.Position + s0.Right * side * s0.HalfWidth - s0.Up * (had0 ? 0.4f : 0.0f);
					const glm::vec3 e1 = s1.Position + s1.Right * side * s1.HalfWidth - s1.Up * (had1 ? 0.4f : 0.0f);
					const glm::vec3 o0 = e0 + glm::normalize(glm::vec3(s0.Right.x, 0, s0.Right.z)) * side * 2.2f - glm::vec3(0, 0.25f, 0);
					const glm::vec3 o1 = e1 + glm::normalize(glm::vec3(s1.Right.x, 0, s1.Right.z)) * side * 2.2f - glm::vec3(0, 0.25f, 0);
					// Down into the ground, however far that is; a bridge has the edge of its deck.
					const auto foot = [&](const TrackSample& s, const glm::vec3& o)
					{
						const glm::vec3 beyond = o + glm::normalize(glm::vec3(s.Right.x, 0, s.Right.z)) * side * 1.5f;
						return s.Flags & TrackBridge ? 1.3f : std::max(3.0f, o.y - std::min(GroundHeight(beyond.x, beyond.z), GroundHeight(o.x, o.z)) + 1.5f);
					};
					const glm::vec3 d0 = o0 - glm::vec3(0, foot(s0, o0), 0);
					const glm::vec3 d1 = o1 - glm::vec3(0, foot(s1, o1), 0);

					const float u0 = s0.Distance / 4.0f;
					const float u1 = u0 + glm::length(e1 - e0) / 4.0f;

					if (side > 0.0f)
					{
						verge.Quad(e0, e1, o1, o0, { u0, 0.0f }, { u1, 0.0f }, { u1, 0.5f }, { u0, 0.5f }, s0.Up);
						verge.Quad(o0, o1, d1, d0, { u0, 0.1f }, { u1, 0.1f }, { u1, 0.8f }, { u0, 0.8f }, s0.Right * side);
					}
					else
					{
						verge.Quad(e1, e0, o0, o1, { u1, 0.0f }, { u0, 0.0f }, { u0, 0.5f }, { u1, 0.5f }, s0.Up);
						verge.Quad(o1, o0, d0, d1, { u1, 0.1f }, { u0, 0.1f }, { u0, 0.8f }, { u1, 0.8f }, s0.Right * side);
					}
				}

				if ((a.Flags & b.Flags & TrackBridge) && !((a.Flags | b.Flags) & TrackGap))
				{
					const auto edge = [&](const TrackSample& s, float side)
					{
						return s.Position + s.Right * side * s.HalfWidth + glm::normalize(glm::vec3(s.Right.x, 0, s.Right.z)) * side * 2.2f - glm::vec3(0, 1.5f, 0);
					};
					verge.Quad(edge(a, -1.0f), edge(a, 1.0f), edge(b, 1.0f), edge(b, -1.0f), { 0, a.Distance / 4.0f }, { 5, a.Distance / 4.0f }, { 5, a.Distance / 4.0f + 0.5f },
						{ 0, a.Distance / 4.0f + 0.5f }, glm::vec3(0, -1, 0));

					if (i % 13 == 6 && visuals)
					{
						// A pier: a crosshead on two columns, down to the bed.
						const glm::vec3 across = glm::normalize(glm::vec3(a.Right.x, 0, a.Right.z));
						const glm::vec3 head = a.Position - glm::vec3(0, 2.2f, 0);
						FlatMesh& m = chunk(head).Flat;
						m.Box(head, { a.HalfWidth + 1.4f, 0.7f, 0.9f }, Basis(across, glm::vec3(0, 1, 0)), EnvConcrete);

						for (const float side : { -0.62f, 0.62f })
						{
							const glm::vec3 column = head + across * side * a.HalfWidth;
							const float bed = GroundHeight(column.x, column.z) - 1.5f;
							const float tall = std::max(head.y - 0.6f - bed, 0.5f) * 0.5f;
							m.Cylinder({ column.x, bed + tall, column.z }, { 0, 1, 0 }, 1.0f, tall, 14, EnvConcrete, EnvConcrete);
						}
					}
				}

				if (++inChunk >= 40 || i == last - 1)
				{
					addUv(pi == 0 ? "road" : "branch", road, material, false);
					addUv("verge", verge, Content::Concrete, false);
					road = UvMesh();
					verge = UvMesh();
					inChunk = 0;
				}

				// Collider: a slab under the road every two samples. Nobody gets onto a shut road.
				if (i % 2 == 0 && !path.Shut)
				{
					// Right up to the lip of a gap and from its far edge on: one sample there, if two reach over.
					int from = i;
					int to = path.Closed ? i + 2 : std::min(i + 2, n - 1);
					from += (at(from).Flags & TrackGap) && !(at(from + 1).Flags & TrackGap) ? 1 : 0;
					to -= (at(to).Flags & TrackGap) && !(at(to - 1).Flags & TrackGap) ? 1 : 0;
					const TrackSample& a = at(from);
					const TrackSample& c = at(std::max(to, from));
					const glm::vec3 along = c.Position - a.Position;
					const float len = glm::length(along);
					const bool own = std::max(a.OpenRight - a.OpenLeft, c.OpenRight - c.OpenLeft) > 0.05f;

					if (len > 0.1f && own && !((a.Flags | c.Flags) & TrackGap))
					{
						// A hull through the road's own corners at both ends: neighbouring slabs share
						// their edges exactly, so there is no lip where the road banks or crests
						// (tilted boxes left centimetre steps that caught the cars and threw them up).
						const glm::vec3 centre = (a.Position + c.Position) * 0.5f;
						std::vector<glm::vec3> points;
						points.reserve(8);

						for (const TrackSample* s : { &a, &c })
						{
							for (const float side : { -1.0f, 1.0f })
							{
								// A shoulder of 2 m past the edge. The edge that lies in the main road reaches
								// a little way under it instead, a hair lower: no slot and no lip.
								const float edge = side > 0.0f ? s->OpenRight : s->OpenLeft;
								const bool joined = std::abs(edge - side * s->HalfWidth) > 0.05f;
								const glm::vec3 corner = s->Position - centre + s->Right * (edge + side * (joined ? 0.6f : 2.0f)) - s->Up * (joined ? 0.02f : 0.0f);
								points.push_back(corner);
								// Chamfered sides and ends: the bottom reaches 2.5 m past the top, so where two
								// slabs overlap any leftover lip is an 18 degree ramp the car rides over, not a
								// vertical face that stops it dead.
								const glm::vec3 outward = s->Right * side * 2.5f + along / len * (s == &a ? -2.5f : 2.5f);
								points.push_back(corner + outward - s->Up * 0.8f);
							}
						}

						staticHull(centre, points, RaceLayers::Road, RaceTags::Road | static_cast<std::uint64_t>(pi), false);
					}
				}
			}

			// Barriers: visual runs and tall invisible colliders.
			for (const float side : { -1.0f, 1.0f })
			{
				const std::uint16_t noWall = side > 0.0f ? TrackNoWallRight : TrackNoWallLeft;
				UvMesh concrete;
				UvMesh shell; // Of tunnels.
				const TunnelStyle tunnelStyle = TunnelStyleFor(theme.Kind);
				const std::vector<glm::vec3> lining = TunnelProfile(samples.front().HalfWidth);
				int run = 0;

				for (int i = 0; i < last; ++i)
				{
					const TrackSample& a = at(i);
					const TrackSample& b = at(i + 1);

					if ((a.Flags & noWall) || (b.Flags & noWall))
					{
						continue;
					}

					const std::uint16_t arrows = side > 0.0f ? TrackArrowsRight : TrackArrowsLeft;
					const bool shutOff = (a.Flags & arrows) && (b.Flags & arrows);
					const glm::vec3 ra = glm::normalize(glm::vec3(a.Right.x, 0, a.Right.z)) * side;
					const glm::vec3 rb = glm::normalize(glm::vec3(b.Right.x, 0, b.Right.z)) * side;
					const glm::vec3 ea = a.Position + a.Right * side * a.HalfWidth + a.Up * lift;
					const glm::vec3 eb = b.Position + b.Right * side * b.HalfWidth + b.Up * lift;
					const float u0 = a.Distance / 4.0f;
					const float u1 = u0 + glm::length(eb - ea) / 4.0f;
					const bool tunnelHere = isTunnel(i);

					const bool twice = visuals && pi > 0 && !tunnelHere && built(pi, ea, true) && built(pi, eb, true);

					const bool gallery = tunnelHere && isGallery(i, side);

					if (tunnelHere)
					{
						// A clean concrete box: the wall inside, the wall outside down into the ground, and
						// a parapet round a flat roof.
						constexpr float Thick = 1.1f;
						constexpr float Parapet = 1.0f;
						const glm::vec3 up(0, 1, 0);
						const auto line = [&](const glm::vec3& e, const glm::vec3& r, float out, float y) { return e + r * out + up * y; };
						const glm::vec3 oa = line(ea, ra, 0.6f + Thick, 0.0f);
						const glm::vec3 ob = line(eb, rb, 0.6f + Thick, 0.0f);
						const float footA = std::max(ea.y - GroundHeight(oa.x, oa.z), 0.0f) + 2.0f;
						const float footB = std::max(eb.y - GroundHeight(ob.x, ob.z), 0.0f) + 2.0f;

						if (!gallery)
						{
							// The arched lining.
							for (int k = 0; k + 1 < static_cast<int>(lining.size()); ++k)
							{
								const auto point = [&](const glm::vec3& e, const glm::vec3& r, int sample, int q)
								{
									const glm::vec3& p = lining[static_cast<std::size_t>(q)];
									const int numbered = (((sample % n) + n) % n) * 2 + (side > 0.0f ? 1 : 0);
									return line(e, r, 0.6f - p.x - TunnelBulge(tunnelStyle, numbered, q), p.y);
								};
								const auto normal = [&](const glm::vec3& r, int q)
								{
									const glm::vec2 before(lining[static_cast<std::size_t>(std::max(q - 1, 0))]);
									const glm::vec2 after(lining[std::min(static_cast<std::size_t>(q + 1), lining.size() - 1)]);
									const glm::vec2 way = glm::normalize(after - before);
									return -r * way.y - up * way.x;
								};
								const float vk = lining[static_cast<std::size_t>(k)].z;
								const float vq = lining[static_cast<std::size_t>(k + 1)].z;
								const float t0 = a.Distance / TunnelBay;
								const float t1 = t0 + glm::length(eb - ea) / TunnelBay;
								const UvMesh::Vertex p0{ point(ea, ra, i, k), normal(ra, k), { t0, vk } };
								const UvMesh::Vertex p1{ point(eb, rb, i + 1, k), normal(rb, k), { t1, vk } };
								const UvMesh::Vertex p2{ point(eb, rb, i + 1, k + 1), normal(rb, k + 1), { t1, vq } };
								const UvMesh::Vertex p3{ point(ea, ra, i, k + 1), normal(ra, k + 1), { t0, vq } };

								if (side > 0.0f)
								{
									shell.QuadSmooth(p1, p0, p3, p2);
								}
								else
								{
									shell.QuadSmooth(p0, p1, p2, p3);
								}
							}

							concrete.Quad(oa - up * footA, ob - up * footB, ob + up * (TunnelHeight + Parapet), oa + up * (TunnelHeight + Parapet), { u0, (TunnelHeight + footA) / 4.0f },
								{ u1, (TunnelHeight + footB) / 4.0f }, { u1, 0.0f }, { u0, 0.0f }, ra);
						}
						else
						{
							// A deep beam on pillars.
							for (const float out : { 0.6f, 0.6f + Thick })
							{
								concrete.Quad(line(ea, ra, out, TunnelHeight - 0.9f), line(eb, rb, out, TunnelHeight - 0.9f), line(eb, rb, out, TunnelHeight + Parapet),
									line(ea, ra, out, TunnelHeight + Parapet), { u0, 0.45f }, { u1, 0.45f }, { u1, 0.0f }, { u0, 0.0f }, out < 1.0f ? -ra : ra);
							}

							concrete.Quad(line(ea, ra, 0.6f, TunnelHeight - 0.9f), line(eb, rb, 0.6f, TunnelHeight - 0.9f), line(eb, rb, 0.6f + Thick, TunnelHeight - 0.9f),
								line(ea, ra, 0.6f + Thick, TunnelHeight - 0.9f), { u0, 0.0f }, { u1, 0.0f }, { u1, 0.25f }, { u0, 0.25f }, -up);

							if (i % 4 == 0)
							{
								const float top = TunnelHeight - 0.88f; // Just into the beam, whose faces are flush with it.
								const float tall = (top + footA) * 0.5f;
								concrete.Box(line(ea, ra, 0.6f + Thick * 0.5f, top - tall), { Thick * 0.5f, tall, 0.55f }, Basis(ra, up), 4.0f, glm::vec2(0.0f), glm::vec2(1.0f), false);
							}
						}

						// The parapet's top and inner face.
						concrete.Quad(line(ea, ra, 0.6f, TunnelHeight + Parapet), line(eb, rb, 0.6f, TunnelHeight + Parapet), line(eb, rb, 0.6f + Thick, TunnelHeight + Parapet),
							line(ea, ra, 0.6f + Thick, TunnelHeight + Parapet), { u0, 0.0f }, { u1, 0.0f }, { u1, 0.2f }, { u0, 0.2f }, up);

						if (!gallery) // A gallery's beam has that face already.
						{
							concrete.Quad(line(ea, ra, 0.6f, TunnelHeight + 0.5f), line(eb, rb, 0.6f, TunnelHeight + 0.5f), line(eb, rb, 0.6f, TunnelHeight + Parapet), line(ea, ra, 0.6f, TunnelHeight + Parapet),
								{ u0, 0.1f }, { u1, 0.1f }, { u1, 0.0f }, { u0, 0.0f }, -ra);
						}

						if (side > 0.0f)
						{
							// The ceiling, and the roof over it.
							const glm::vec3 la = a.Position - a.Right * a.HalfWidth - ra * 0.6f;
							const glm::vec3 lb = b.Position - b.Right * b.HalfWidth - rb * 0.6f;
							const glm::vec3 wa = line(ea, ra, 0.6f, 0.0f);
							const glm::vec3 wb = line(eb, rb, 0.6f, 0.0f);
							const bool openLeft = isGallery(i, -1.0f);
							const float inRight = gallery ? 0.0f : lining.back().x + TunnelBulge(tunnelStyle, 1, 0);
							const float inLeft = openLeft ? 0.0f : lining.back().x;
							const float t0 = a.Distance / TunnelBay;
							const float t1 = t0 + glm::length(b.Position - a.Position) / TunnelBay;
							const auto bulge = [&](int sample, int s) { return TunnelBulge(tunnelStyle, (((sample % n) + n) % n) * 2 + s, static_cast<int>(lining.size()) - 1); };
							const glm::vec3 ca = (la + wa) * 0.5f + up * TunnelHeight;
							const glm::vec3 cb = (lb + wb) * 0.5f + up * TunnelHeight;
							const glm::vec3 r0 = wa - ra * (inRight + (gallery ? 0.0f : bulge(i, 1))) + up * TunnelHeight;
							const glm::vec3 r1 = wb - rb * (inRight + (gallery ? 0.0f : bulge(i + 1, 1))) + up * TunnelHeight;
							const glm::vec3 l0 = la + ra * (inLeft + (openLeft ? 0.0f : bulge(i, 0))) + up * TunnelHeight;
							const glm::vec3 l1 = lb + rb * (inLeft + (openLeft ? 0.0f : bulge(i + 1, 0))) + up * TunnelHeight;
							shell.Quad(ca, r0, r1, cb, { t0, 0.0f }, { t0, TunnelHaunch }, { t1, TunnelHaunch }, { t1, 0.0f }, -up);
							shell.Quad(l0, ca, cb, l1, { t0, TunnelHaunch }, { t0, 0.0f }, { t1, 0.0f }, { t1, TunnelHaunch }, -up);
							concrete.Quad(la + up * (TunnelHeight + 0.5f), wa + up * (TunnelHeight + 0.5f), wb + up * (TunnelHeight + 0.5f), lb + up * (TunnelHeight + 0.5f), { 0, u0 }, { 4, u0 },
								{ 4, u1 }, { 0, u1 }, up);

							if (const int bay = static_cast<int>(a.Distance / TunnelBay); visuals && bay != static_cast<int>((a.Distance + path.Spacing) / TunnelBay))
							{
								TunnelSection section;
								section.Position = (a.Position + b.Position) * 0.5f;
								section.Right = ra;
								section.Forward = glm::normalize(b.Position - a.Position);
								section.HalfWidth = a.HalfWidth;
								section.OpenRight = gallery;
								section.OpenLeft = openLeft;
								section.Number = bay;
								TunnelFittings(tunnelStyle, chunk(section.Position).Flat, section, addLight);
							}
						}
					}

					if (tunnelHere && !gallery)
					{
						// The wall is the barrier.
					}
					else if ((a.Flags | b.Flags) & TrackGap)
					{
						// Nothing to stand on: the walls that guide a jump are not to be seen.
					}
					else if (twice)
					{
					}
					else if (shutOff)
					{
						// The mouth of a road that is not in this race: big arrows of light across it, that
						// show the road behind them and point the way the race goes.
						constexpr float Foot = 0.35f;
						constexpr float Tall = 2.9f;
						const glm::vec3 f0 = ea + ra * 0.5f + glm::vec3(0, Foot, 0);
						const glm::vec3 f1 = eb + rb * 0.5f + glm::vec3(0, Foot, 0);
						const float v0 = a.Distance / (Tall * ArrowsAcross);
						const float v1 = v0 + glm::length(f1 - f0) / (Tall * ArrowsAcross);
						chunk(ea).Arrows.Quad(f0, f1, f1 + glm::vec3(0, Tall, 0), f0 + glm::vec3(0, Tall, 0), { v0, 1.0f }, { v1, 1.0f }, { v1, 0.0f }, { v0, 0.0f }, -ra);
						FlatMesh& m = chunk(ea).Flat;
						const glm::vec3 way = f1 - f0;

						for (const float y : { 0.0f, Tall })
						{
							m.Cylinder((f0 + f1) * 0.5f + glm::vec3(0, y, 0), glm::normalize(way), 0.05f, glm::length(way) * 0.5f, 6, EnvBlackPaint, EnvBlackPaint);
						}

						if (i % 3 == 0)
						{
							m.Box(f0 + glm::vec3(0, (Tall - Foot) * 0.5f, 0), { 0.05f, (Tall + Foot) * 0.5f, 0.05f }, glm::mat3(1.0f), EnvBlackPaint);
						}
					}
					else if (way && (path.Style == WayStyle::Dirt || path.Style == WayStyle::Boardwalk))
					{
						// Posts and two rails.
						FlatMesh& m = chunk(ea).Flat;
						const glm::vec3 p0 = ea + ra * 0.4f;
						const glm::vec3 p1 = eb + rb * 0.4f;
						const glm::vec3 along = p1 - p0;
						const int wood = path.Style == WayStyle::Boardwalk ? EnvWhitePaint : EnvWood;

						for (const float y : { 0.45f, 0.95f })
						{
							m.Cylinder((p0 + p1) * 0.5f + glm::vec3(0, y, 0), glm::normalize(along), 0.055f, glm::length(along) * 0.52f, 6, wood, wood);
						}

						m.Box(p0 + glm::vec3(0, 0.35f, 0), { 0.075f, 0.8f, 0.075f }, Basis(ra, glm::vec3(0, 1, 0)), wood);
					}
					else if (way && path.Style == WayStyle::Yard)
					{
						// A sheet fence on a frame.
						FlatMesh& m = chunk(ea).Flat;
						const glm::vec3 inward = -ra;

						for (int k = 0; k < 4; ++k)
						{
							const glm::vec3 p0 = glm::mix(ea + ra * 0.5f, eb + rb * 0.5f, static_cast<float>(k) / 4.0f) + ra * (k % 2 ? 0.1f : 0.0f);
							const glm::vec3 p1 = glm::mix(ea + ra * 0.5f, eb + rb * 0.5f, static_cast<float>(k + 1) / 4.0f) + ra * (k % 2 ? 0.0f : 0.1f);
							const int sheet = (i / 3) % 5 == 0 ? EnvRust : (i / 3) % 5 == 3 ? EnvContainer1 : EnvMetal;
							const glm::vec3 low(0, -0.4f, 0);
							const glm::vec3 high(0, 1.9f, 0);
							m.Quad(p0 + low, p1 + low, p1 + high, p0 + high, sheet, &inward);
							m.Quad(p0 + low + ra * 0.03f, p1 + low + ra * 0.03f, p1 + high + ra * 0.03f, p0 + high + ra * 0.03f, sheet, &ra);
						}

						if (i % 2 == 0)
						{
							m.Box(ea + ra * 0.75f + glm::vec3(0, 0.75f, 0), { 0.05f, 1.2f, 0.05f }, glm::mat3(1.0f), EnvMetalDark);
						}
					}
					else if (barrier == BarrierKind::Jersey || barrier == BarrierKind::Stone || gallery || way)
					{
						// A sloped concrete (or stone) barrier: inner face, top, outer face.
						const float height = barrier == BarrierKind::Stone ? 0.9f : 1.05f;
						const glm::vec3 i0 = ea + ra * 0.15f;
						const glm::vec3 i1 = eb + rb * 0.15f;
						const glm::vec3 t0 = ea + ra * 0.45f + glm::vec3(0, height, 0);
						const glm::vec3 t1 = eb + rb * 0.45f + glm::vec3(0, height, 0);
						const glm::vec3 t0o = ea + ra * 0.75f + glm::vec3(0, height, 0);
						const glm::vec3 t1o = eb + rb * 0.75f + glm::vec3(0, height, 0);
						const glm::vec3 o0 = ea + ra * 1.05f - glm::vec3(0, 0.6f, 0);
						const glm::vec3 o1 = eb + rb * 1.05f - glm::vec3(0, 0.6f, 0);

						// The knee: a short batter at the foot, then nearly upright.
						const glm::vec3 k0 = ea + ra * 0.34f + glm::vec3(0, barrier == BarrierKind::Stone ? 0.1f : 0.34f, 0);
						const glm::vec3 k1 = eb + rb * 0.34f + glm::vec3(0, barrier == BarrierKind::Stone ? 0.1f : 0.34f, 0);

						if (side > 0.0f)
						{
							concrete.Quad(i1, i0, k0, k1, { u1, 1.0f }, { u0, 1.0f }, { u0, 0.68f }, { u1, 0.68f }, -ra);
							concrete.Quad(k1, k0, t0, t1, { u1, 0.68f }, { u0, 0.68f }, { u0, 0.0f }, { u1, 0.0f }, -ra);
							concrete.Quad(t1, t0, t0o, t1o, { u1, 0.0f }, { u0, 0.0f }, { u0, 0.08f }, { u1, 0.08f }, glm::vec3(0, 1, 0));
							concrete.Quad(t1o, t0o, o0, o1, { u1, 0.1f }, { u0, 0.1f }, { u0, 1.0f }, { u1, 1.0f }, ra);
						}
						else
						{
							concrete.Quad(i0, i1, k1, k0, { u0, 1.0f }, { u1, 1.0f }, { u1, 0.68f }, { u0, 0.68f }, -ra);
							concrete.Quad(k0, k1, t1, t0, { u0, 0.68f }, { u1, 0.68f }, { u1, 0.0f }, { u0, 0.0f }, -ra);
							concrete.Quad(t0, t1, t1o, t0o, { u0, 0.0f }, { u1, 0.0f }, { u1, 0.08f }, { u0, 0.08f }, glm::vec3(0, 1, 0));
							concrete.Quad(t0o, t1o, o1, o0, { u0, 0.1f }, { u1, 0.1f }, { u1, 1.0f }, { u0, 1.0f }, ra);
						}

						if (kind == Scenery::Harbor || kind == Scenery::Freeway || kind == Scenery::Refinery || (kind == Scenery::City && (i / 90) % 2 == 0))
						{
							// A steel rail on stanchions along the top.
							FlatMesh& m = chunk(ea).Flat;
							const glm::vec3 a0 = ea + ra * 0.6f + glm::vec3(0, height + 0.42f, 0);
							const glm::vec3 a1 = eb + rb * 0.6f + glm::vec3(0, height + 0.42f, 0);
							const glm::vec3 d = a1 - a0;
							m.Cylinder((a0 + a1) * 0.5f, glm::normalize(d), 0.055f, glm::length(d) * 0.5f, 6, EnvMetal, EnvMetal);

							if (i % 2 == 0)
							{
								m.Box(a0 - glm::vec3(0, 0.22f, 0), { 0.04f, 0.22f, 0.04f }, glm::mat3(1.0f), EnvMetalDark);
							}
						}
					}
					else
					{
						// Guardrail: a steel band on posts.
						FlatMesh& m = chunk(ea).Flat;
						const glm::vec3 r0 = ea + ra * 0.35f + glm::vec3(0, 0.55f, 0);
						const glm::vec3 r1 = eb + rb * 0.35f + glm::vec3(0, 0.55f, 0);
						const glm::vec3 inward = -ra;
						const glm::vec3 outward = ra;
						// The W-beam: two ridges and a valley pressed out of one strip of steel.
						const glm::vec2 beam[] = { { 0.02f, -0.17f }, { -0.06f, -0.13f }, { -0.06f, -0.07f }, { 0.02f, -0.02f }, { 0.02f, 0.02f }, { -0.06f, 0.07f }, { -0.06f, 0.13f }, { 0.02f, 0.17f } };

						for (std::size_t k = 0; k + 1 < std::size(beam); ++k)
						{
							const auto edge = [&](const glm::vec3& at, const glm::vec3& out, const glm::vec2& point)
							{
								return at + out * point.x + glm::vec3(0, point.y, 0);
							};
							m.Quad(edge(r0, ra, beam[k]), edge(r1, rb, beam[k]), edge(r1, rb, beam[k + 1]), edge(r0, ra, beam[k + 1]), EnvMetal, &inward);
						}

						m.Quad(r0 - glm::vec3(0, 0.17f, 0), r1 - glm::vec3(0, 0.17f, 0), r1 + glm::vec3(0, 0.17f, 0), r0 + glm::vec3(0, 0.17f, 0), EnvMetalDark, &outward);

						if (i % 2 == 0)
						{
							m.Box(ea + ra * 0.45f + glm::vec3(0, 0.2f, 0), { 0.06f, 0.65f, 0.06f }, glm::mat3(1.0f), EnvMetalDark);
						}
					}

					if (++run >= 40)
					{
						addUv("barrier", concrete, Content::Concrete, false);
						addUv("tunnel", shell, Content::Tunnel, false);
						concrete = UvMesh();
						shell = UvMesh();
						run = 0;
					}

					// Wall collider every two samples (a wide, tall slab beyond the edge).
					if (i % 2 == 0 && !path.Shut)
					{
						const TrackSample& c = at(std::min(i + 2, path.Closed ? i + 2 : n - 1));

						if ((c.Flags & noWall) == 0)
						{
							// A hull through the barrier line at both ends: neighbouring pieces meet edge
							// to edge, so the inside of a bend has no box corners poking into the lane
							// (those stopped cars dead and counted as head-on wall crashes).
							const glm::vec3 p0 = a.Position + a.Right * side * (a.HalfWidth + 0.4f);
							const glm::vec3 p1 = c.Position + c.Right * side * (c.HalfWidth + 0.4f);

							if (glm::length(p1 - p0) > 0.1f)
							{
								const glm::vec3 centre = (p0 + p1) * 0.5f;
								std::vector<glm::vec3> points;
								points.reserve(8);

								for (const TrackSample* s : { &a, &c })
								{
									const glm::vec3 out = glm::normalize(glm::vec3(s->Right.x, 0.0f, s->Right.z)) * side;
									const glm::vec3 inner = s->Position + s->Right * side * (s->HalfWidth + 0.4f) - centre;
									const glm::vec3 outer = inner + out * 1.6f;
									points.push_back(inner + glm::vec3(0, -2.5f, 0));
									points.push_back(inner + glm::vec3(0, 6.5f, 0));
									points.push_back(outer + glm::vec3(0, -2.5f, 0));
									points.push_back(outer + glm::vec3(0, 6.5f, 0));
								}

								staticHull(centre, points, RaceLayers::Wall, RaceTags::Wall | static_cast<std::uint64_t>(pi), true);
							}
						}
					}
				}

				addUv("barrier", concrete, Content::Concrete, false);
				addUv("tunnel", shell, Content::Tunnel, false);
			}

			// Tunnel portals: a façade around each entrance.
			for (int i = 1; i < n; ++i)
			{
				const bool here = isTunnel(i);
				const bool before = isTunnel(i - 1);

				if (here == before)
				{
					continue;
				}

				const TrackSample& s = here ? at(i) : at(i - 1);
				const glm::vec3 right = glm::normalize(glm::vec3(s.Right.x, 0, s.Right.z));
				const glm::vec3 fwd = glm::normalize(glm::vec3(s.Forward.x, 0, s.Forward.z));
				const glm::mat3 r = Basis(right, glm::vec3(0, 1, 0));
				const float hw = s.HalfWidth;
				const float base = s.Position.y - 2.0f;
				UvMesh portal;
				const glm::vec3 c = glm::vec3(s.Position.x, base, s.Position.z) + fwd * (here ? -0.8f : 0.8f);

				for (const float sd : { -1.0f, 1.0f })
				{
					portal.Box(c + right * sd * (hw + 1.5f) + glm::vec3(0, 3.6f, 0), { 1.0f, 6.0f, 0.9f }, r, 4.0f);
				}

				portal.Box(c + glm::vec3(0, 2.0f + TunnelHeight + 0.95f, 0), { hw + 2.6f, 1.15f, 1.0f }, r, 4.0f);
				addUv("portal", portal, Content::Concrete, true);

				// Between the arch and the square frame round it.
				const std::vector<glm::vec3> arch = TunnelProfile(hw);
				const glm::vec3 out = here ? -fwd : fwd;
				const glm::vec3 face = glm::vec3(s.Position) + out * 1.62f;
				UvMesh spandrel;

				for (const float sd : { -1.0f, 1.0f })
				{
					for (std::size_t k = 2; k + 1 < arch.size(); ++k)
					{
						const auto at2 = [&](float in, float y) { return face + right * sd * (hw + 0.6f - in) + glm::vec3(0, y, 0); };
						const glm::vec3& p = arch[k];
						const glm::vec3& q = arch[k + 1];
						spandrel.Quad(at2(p.x, p.y), at2(q.x, q.y), at2(q.x, TunnelHeight + 0.1f), at2(p.x, TunnelHeight + 0.1f), glm::vec2(p.x, -p.y) / 4.0f, glm::vec2(q.x, -q.y) / 4.0f,
							glm::vec2(q.x, -TunnelHeight) / 4.0f, glm::vec2(p.x, -TunnelHeight) / 4.0f, out);
						// The step back to the lining.
						spandrel.Quad(at2(p.x, p.y), at2(q.x, q.y), at2(q.x, q.y) - out * 1.7f, at2(p.x, p.y) - out * 1.7f, glm::vec2(0.0f, p.z), glm::vec2(0.0f, q.z), glm::vec2(0.4f, q.z), glm::vec2(0.4f, p.z),
							-right * sd - glm::vec3(0, 1, 0));
					}
				}

				addUv("portal", spandrel, Content::Concrete, true);

				if (visuals)
				{
					TunnelSection mouth;
					mouth.Position = s.Position;
					mouth.Forward = -out;
					mouth.Right = here ? right : -right;
					mouth.HalfWidth = hw;
					TunnelMouth(TunnelStyleFor(theme.Kind), chunk(s.Position).Flat, mouth, !here ? "" : pi > 0 ? "SHORTCUT" : t.GetDesign().TunnelName, addLight);
				}
			}
		}

		// The bumpers where shortcuts part from the road.
		for (const TrackSplit& split : t.GetSplits())
		{
			const glm::vec3 right = glm::normalize(glm::cross(split.Forward, glm::vec3(0, 1, 0)));
			const float hw = std::clamp(split.HalfGap - 0.1f, 0.9f, 1.5f);
			std::vector<glm::vec3> points;

			for (const float y : { -1.0f, 4.0f })
			{
				for (const glm::vec2& p : { glm::vec2(-0.2f, -1.1f), glm::vec2(0.2f, -1.1f), glm::vec2(1.0f, 0.0f), glm::vec2(1.0f, 5.0f / hw), glm::vec2(-1.0f, 5.0f / hw), glm::vec2(-1.0f, 0.0f) })
				{
					points.push_back(right * (p.x * hw) + split.Forward * (p.y * hw) + glm::vec3(0, y, 0));
				}
			}

			staticHull(split.Position, points, RaceLayers::Wall, RaceTags::Wall, true);
		}

		// --- Terrain -------------------------------------------------------------------------
		if (visuals)
		{
			AddLand([&](const char* name, UvMesh& mesh, int part) { addUv(name, mesh, Content::Ground + static_cast<std::size_t>(part), false); }, ground.Tile, ChunkSize);
			AddWater([&](const char* name, UvMesh& mesh) { addUv(name, mesh, std::string_view(name) == "sea" ? Content::Sea : Content::River, false); });
		}

		// --- Props ---------------------------------------------------------------------------
		PropSink sink;
		sink.Flat = [&](const glm::vec3& p) -> FlatMesh& { return chunk(p).Flat; };
		sink.Facade = [&](const glm::vec3& p) -> UvMesh& { return chunk(p).Facade; };
		sink.Rock = [&](const glm::vec3& p) -> UvMesh& { return chunk(p).Rock; };
		sink.Leaf = [&](const glm::vec3& p) -> UvMesh& { return chunk(p).Leaf; };
		sink.Sign = [&](const glm::vec3& p) -> UvMesh& { return chunk(p).Sign; };
		sink.Screen = [&](const glm::vec3& p) -> UvMesh& { return chunk(p).Screen; };
		sink.Crowd = [&](const glm::vec3& p) -> UvMesh& { return chunk(p).Crowd; };
		sink.WaterLevel = [&t](float x, float z)
		{
			float level = 0.0f;
			int which = -1;
			const float d = WaterDistance(t.GetDesign(), x, z, &level, &which);
			return d < 0.0f && which >= 0 && t.GetDesign().Waters[static_cast<std::size_t>(which)].Wet ? level : -1e9f;
		};
		sink.Fault = [this](const std::string& what) { faults.push_back(what); };
		std::vector<SceneryMover> movers;
		sink.Move = [&](SceneryMover&& mover) { movers.push_back(std::move(mover)); };
		sink.Burst = [&](const SceneryBurst& burst) { content->Bursts.push_back(burst); };
		sink.Parked = [&](const glm::vec3& p, float yaw)
		{
			if (!visuals)
			{
				return;
			}

			static const BodyStyle styles[] = { BodyStyle::Sedan, BodyStyle::Hatch, BodyStyle::Van, BodyStyle::Sedan, BodyStyle::Pickup, BodyStyle::Taxi, BodyStyle::Coupe };
			const std::uint32_t pick = static_cast<std::uint32_t>(std::abs(p.x * 13.7f + p.z * 7.3f));
			const BodyStyle style = styles[pick % std::size(styles)];
			content->ParkedCars.push_back({ p, yaw, style, static_cast<int>(pick / 7u % 97u) });
		};
		sink.Light = addLight;
		std::vector<glm::vec4> fires;
		sink.Fire = [&](const glm::vec4& fire) { fires.push_back(fire); };
		sink.Ground = [this](float x, float z)
		{
			return GroundHeight(x, z);
		};
		sink.Clear = [&](const glm::vec3& p, float radius)
		{
			if (InWater(p.x, p.z, std::max(radius, 0.0f) + 1.0f))
			{
				return false;
			}

			float hw = 0.0f;
			const float d = t.DistanceToRoad(p, &hw);

			if (d >= 1e5f)
			{
				const Cell& cell = CellAt(p.x, p.z);
				return cell.Distance - cell.HalfWidth > radius + 3.0f;
			}

			return d - hw > radius + 3.0f;
		};

		if (visuals && !stopped())
		{
			const PropCounts counts = ScatterProps(t, sink, seed * 7u + 1u);
			stats.Props = counts.Props;
			extras.Places = std::move(sink.Places);
			extras.Fires = std::move(fires);
			BuildBackdrop(t, sink, fieldOrigin, FieldSize());

			for (auto& [key, part] : chunks)
			{
				addFlat("props", part.Flat, true);
				addUv("facade", part.Facade, Content::Facade, true);
				addUv("rock", part.Rock, Content::Rock, true);
				addUv("foliage", part.Leaf, Content::Foliage, true);
				addUv("signs", part.Sign, Content::Signs, true);
				addUv("screens", part.Screen, Content::Screens, false);
				addUv("arrows", part.Arrows, Content::Arrows, false);
				addUv("crowd", part.Crowd, Content::People, true);
			}

			for (SceneryMover& mover : movers)
			{
				if (mover.Mesh.TriangleCount() == 0)
				{
					continue;
				}

				Content::Mover made;
				made.Mesh = geometry.size();
				addFlat("mover", mover.Mesh, true);
				mover.Mesh = FlatMesh();
				made.Line = mover.Cue >= 0 ? mover.Path : SmoothPath(mover.Path, mover.Closed, 6.0f);

				if (mover.Closed && !made.Line.empty())
				{
					made.Line.push_back(made.Line.front());
				}

				float along = 0.0f;

				for (std::size_t k = 0; k < made.Line.size(); ++k)
				{
					along += k > 0 ? glm::length(made.Line[k] - made.Line[k - 1]) : 0.0f;
					made.Along.push_back(along);
				}

				made.What = std::move(mover);
				content->Movers.push_back(std::move(made));
			}

			// The things to smash, one mesh for each kind there is, and their pieces.
			for (auto& meshes : content->LooseMeshes)
			{
				meshes = { Content::NoMesh, Content::NoMesh };
			}

			content->PieceMeshes.fill(Content::NoMesh);

			for (const LooseThing& thing : extras.Things)
			{
				auto& meshes = content->LooseMeshes[static_cast<std::size_t>(thing.Kind)];

				if (meshes[0] != Content::NoMesh)
				{
					continue;
				}

				FlatMesh body = BuildLoose(thing.Kind);
				meshes[0] = geometry.size();
				addFlat("loose mover", body, true);

				if (thing.Kind == LooseKind::Board)
				{
					UvMesh print;

					for (const float side : { 1.0f, -1.0f })
					{
						const SignRect rect = SignCell(SignTarget);
						const glm::vec3 c(0.0f, BoardFace.x, side * 0.07f);
						const glm::vec3 right(side * BoardFace.y, 0.0f, 0.0f);
						const glm::vec3 up(0.0f, BoardFace.z, 0.0f);
						print.Quad(c - right - up, c + right - up, c + right + up, c - right + up, { rect.Min.x, rect.Max.y }, rect.Max, { rect.Max.x, rect.Min.y }, rect.Min);
					}

					meshes[1] = geometry.size();
					addUv("loose mover print", print, Content::Signs, false);
				}
			}

			for (int k = 0; k < LoosePieceCount && !extras.Things.empty(); ++k)
			{
				FlatMesh piece = BuildLoosePiece(k);
				content->PieceMeshes[static_cast<std::size_t>(k)] = geometry.size();
				addFlat("piece mover", piece, true);
			}
		}

		stats.Lights = lights;

		// --- Safety floor and the weather field ------------------------------------------------
		{
			float lowest = 1e9f;

			for (const float h : heights)
			{
				lowest = std::min(lowest, h);
			}

			const glm::vec2 size = glm::vec2(static_cast<float>(fieldW), static_cast<float>(fieldH)) * fieldCell;
			content->Colliders.push_back({ glm::vec3(fieldOrigin.x + size.x * 0.5f, lowest - 30.0f, fieldOrigin.y + size.y * 0.5f),
				glm::vec3(size.x * 0.5f + 500.0f, 2.0f, size.y * 0.5f + 500.0f), {}, RaceLayers::Floor, RaceTags::Floor, false });
		}

		occlusionSize = 256;
		occlusionCell = std::max(fieldW, fieldH) * fieldCell / static_cast<float>(occlusionSize);
		occlusionOrigin = fieldOrigin;
		occlusion.assign(static_cast<std::size_t>(occlusionSize * occlusionSize), -1e9f);

		for (int iz = 0; iz < occlusionSize; ++iz)
		{
			for (int ix = 0; ix < occlusionSize; ++ix)
			{
				const float x = occlusionOrigin.x + (static_cast<float>(ix) + 0.5f) * occlusionCell;
				const float z = occlusionOrigin.y + (static_cast<float>(iz) + 0.5f) * occlusionCell;
				const Cell& cell = CellAt(x, z);
				float h = GroundHeight(x, z);

				if (cell.Distance < cell.HalfWidth + 1.0f)
				{
					h = cell.RoadHeight + (cell.Cover > 0.5f ? TunnelHeight + 0.5f : 0.0f);
				}

				float level = 0.0f;

				if (WaterDistance(t.GetDesign(), x, z, &level) < 0.0f)
				{
					h = std::max(h, level);
				}

				occlusion[static_cast<std::size_t>(iz * occlusionSize + ix)] = h;
			}
		}

		if (inspecting)
		{
			// Whatever stands in a road where cars drive. Overpasses, gantries and lanterns are above.
			for (const Shape& shape : geometry)
			{
				const bool prop = shape.Material == Content::Props || shape.Material == Content::Facade || shape.Material == Content::Rock || shape.Material == Content::Signs;

				if (!prop || shape.Name.find("mover") != std::string::npos)
				{
					continue;
				}

				int swatch = -1;
				const auto blocks = [&](const glm::vec3& p)
				{
					float hw = 0.0f;

					if (t.DistanceToRoad(p, &hw) > hw - 0.3f)
					{
						return false;
					}

					for (int q = 0; q < t.GetPathCount(); ++q)
					{
						const auto& samples = t.GetPath(q).Samples;
						const TrackLocation on = t.LocateOnPath(q, p, 0, static_cast<int>(samples.size()));

						// The last metres of a shortcut lie on the main road, behind its barrier.
						if (q > 0 && (on.Along < 8.0f || on.Along > t.GetPath(q).Length - 8.0f))
						{
							continue;
						}

						if (on.Valid && !(samples[static_cast<std::size_t>(on.Index)].Flags & TrackGap) && std::abs(on.Lateral) < samples[static_cast<std::size_t>(on.Index)].HalfWidth - (q == 0 ? 0.6f : 1.2f) && on.Height > 0.25f && on.Height < 3.9f + t.FlightHeight(q, on.Along))
						{
							char where[128];
							std::snprintf(where, sizeof(where), q == 0 ? " stands in the road at corner %.2f (%.0f m across, %.1f m up, colour %d)" : " stands in shortcut %.0f, %.0f m in (%.1f m up, colour %d)", q == 0 ? t.CornerAt(on.Along) : static_cast<float>(q),
								q == 0 ? on.Lateral : on.Along, on.Height, swatch);
							std::snprintf(where + std::strlen(where), sizeof(where) - std::strlen(where), " at %.0f, %.0f", p.x, p.z);
							faults.push_back(shape.Name + where);
							return true;
						}
					}

					return false;
				};
				const auto triangle = [&](const glm::vec3& a, const glm::vec3& b, const glm::vec3& c)
				{
					const int steps = std::clamp(static_cast<int>(std::max({ glm::length(b - a), glm::length(c - b), glm::length(a - c) }) / 5.0f) + 1, 1, 12);

					for (int i = 0; i <= steps; ++i)
					{
						for (int k = 0; k <= steps - i; ++k)
						{
							if (blocks(a + (b - a) * (static_cast<float>(i) / static_cast<float>(steps)) + (c - a) * (static_cast<float>(k) / static_cast<float>(steps))))
							{
								return true;
							}
						}
					}

					return false;
				};
				const auto& flat = shape.Flat.Vertices();
				const auto& textured = shape.Uv.Vertices();

				for (std::size_t i = 0; i + 2 < flat.size(); i += 3)
				{
					swatch = flat[i].Swatch;
					if (triangle(flat[i].Position, flat[i + 1].Position, flat[i + 2].Position))
					{
						break;
					}
				}

				for (std::size_t i = 0; i + 2 < textured.size(); i += 3)
				{
					if (triangle(textured[i].Position, textured[i + 1].Position, textured[i + 2].Position))
					{
						break;
					}
				}
			}

			std::vector<DriveShape> solid;

			for (const Content::Collider& collider : content->Colliders)
			{
				if (collider.Points.size() == 8)
				{
					DriveShape shape;
					shape.Points = collider.Points;
					shape.Road = static_cast<int>(collider.Tag & 0xffffu);
					shape.Wall = collider.Wall;

					for (glm::vec3& point : shape.Points)
					{
						point += collider.Centre;
					}

					solid.push_back(std::move(shape));
				}
			}

			CheckDriving(t, solid, faults);

			// Hoardings, screens and arrows that something cuts into.
			std::vector<ClipShape> signs;
			std::vector<ClipShape> solids;

			for (const Shape& shape : geometry)
			{
				const bool sign = shape.Material == Content::Signs || shape.Material == Content::Screens || shape.Material == Content::Arrows;

				const bool land = shape.Material >= Content::Ground && shape.Material < Content::Concrete;

				if (shape.Name.find("mover") != std::string::npos || (!sign && !land && shape.Material != Content::Facade && shape.Material != Content::Rock))
				{
					continue;
				}

				ClipShape& to = (sign ? signs : solids).emplace_back();
				to.Name = shape.Name;

				for (const auto& vertex : shape.Uv.Vertices())
				{
					to.Points.push_back(vertex.Position);
				}
			}

			// Walls and props that share a plane.
			std::vector<FlickerFace> faces;
			std::vector<std::string> names;

			for (const Shape& shape : geometry)
			{
				if (shape.Name.find("mover") != std::string::npos ||
					(shape.Material != Content::Props && shape.Material != Content::Facade && shape.Material != Content::Signs && shape.Material != Content::Screens && shape.Material != Content::Concrete))
				{
					continue;
				}

				const int index = static_cast<int>(names.size());
				names.push_back(shape.Name);
				const auto& flat = shape.Flat.Vertices();
				const auto& textured = shape.Uv.Vertices();

				for (std::size_t i = 0; i + 2 < flat.size(); i += 3)
				{
					faces.push_back({ { flat[i].Position, flat[i + 1].Position, flat[i + 2].Position }, index, flat[i].Swatch });
				}

				for (std::size_t i = 0; i + 2 < textured.size(); i += 3)
				{
					// A picture over the same picture shows too where they do not line up: each counts alone.
					faces.push_back({ { textured[i].Position, textured[i + 1].Position, textured[i + 2].Position }, index, -1 - static_cast<int>(i / 3) });
				}
			}

			CheckFlicker(faces, names,
				[&t](const glm::vec3& at, float area)
				{
					const float seen = 60.0f * std::sqrt(area); // A square metre at 60 m: about 15 pixels across.

					for (int p = 0; p < t.GetPathCount(); ++p)
					{
						for (const TrackSample& s : t.GetPath(p).Samples)
						{
							if (glm::distance(s.Position, at) < seen)
							{
								return true;
							}
						}
					}

					return false;
				},
				faults);
			CheckClipping(signs, solids, [this](float x, float z) { return GroundHeight(x, z); }, faults);
			stats.Meshes = static_cast<int>(geometry.size());
			return;
		}

		// The meshes as assets.
		content->Meshes.resize(geometry.size());
		ForEachTask(static_cast<int>(geometry.size()),
			[&](int i)
			{
				if (stopped())
				{
					return;
				}

				Shape& shape = geometry[static_cast<std::size_t>(i)];
				Content::Mesh& mesh = content->Meshes[static_cast<std::size_t>(i)];

				if (shape.Uv.Empty())
				{
					shape.Flat.SmoothNormals(38.0f); // Trunks, tanks, poles and pipes are round.
					mesh.Asset = PrepareMesh({}, shape.Flat, 2.4f).Asset;
				}
				else
				{
					mesh.Asset = Engine::ProceduralMeshes::ToMeshAsset(shape.Uv.ToMeshData());
				}

				// Leaves are all small pieces of one crown: thinned out they would leave bare trees.
				if (shape.Material != Content::Foliage)
				{
					AddDetailLevels(mesh.Asset);
				}

				mesh.Name = std::move(shape.Name);
				mesh.Material = shape.Material;
				mesh.Shadows = shape.Shadows;
				shape = Shape{};
			});

		if (painting.valid())
		{
			painting.get();
		}

		stats.Meshes = static_cast<int>(content->Meshes.size());
		stats.Bodies = static_cast<int>(content->Colliders.size());
	}

	void TrackScenery::Inspect(const Track& t)
	{
		inspecting = true;
		faults.clear();
		Prepare(t, 0, true, {});
		inspecting = false;
	}

	bool TrackScenery::Register(Engine::RenderServices& render, double seconds)
	{
		if (!content || !content->Visuals)
		{
			return true;
		}

		Content& c = *content;
		const auto start = std::chrono::steady_clock::now();
		const auto spent = [&] { return std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count() >= seconds; };

		for (; c.RegisteredMaterials < c.Materials.size(); ++c.RegisteredMaterials)
		{
			if (spent())
			{
				return false;
			}

			const std::size_t i = c.RegisteredMaterials;
			PreparedMaterial& material = c.Materials[i];

			for (const auto* image : { &material.Color, &material.Surface, &material.Emissive, &material.Normal })
			{
				if (!image->Name.empty())
				{
					c.TextureNames[i].push_back(image->Name);
				}
			}

			c.MaterialIds[i] = RegisterMaterial(render, std::move(material));
			material = {};
		}

		propMaterial = c.MaterialIds[Content::Props];

		for (; c.RegisteredMeshes < c.Meshes.size(); ++c.RegisteredMeshes)
		{
			if (spent())
			{
				return false;
			}

			Content::Mesh& mesh = c.Meshes[c.RegisteredMeshes];
			mesh.Handle = render.Meshes->Register(mesh.Name, std::move(mesh.Asset));
			mesh.Asset = {};
		}

		return true;
	}

	bool TrackScenery::IsResident(Engine::RenderServices& render) const
	{
		if (!content || !content->Visuals)
		{
			return true;
		}

		const Content& c = *content;

		if (c.RegisteredMaterials < c.Materials.size() || c.RegisteredMeshes < c.Meshes.size())
		{
			return false;
		}

		// The last ones first: they are the ones still on their way.
		const auto meshReady = [&](const Content::Mesh& mesh) { return render.Meshes->IsResident(mesh.Handle); };
		const auto textureReady = [&](const std::string& name) { return render.Meshes->IsResident(render.Meshes->FindTexture(name)); };
		return std::all_of(c.Meshes.rbegin(), c.Meshes.rend(), meshReady) &&
			std::all_of(c.TextureNames.rbegin(), c.TextureNames.rend(), [&](const auto& names) { return std::all_of(names.begin(), names.end(), textureReady); });
	}

	void TrackScenery::Spawn(Engine::Scene& scene) { Spawn(scene, 1.0e9); }

	bool TrackScenery::Spawn(Engine::Scene& scene, double seconds)
	{
		if (!content)
		{
			return true;
		}

		Content& c = *content;
		auto& [meshes, movers, parked, lamps, colliders] = spawned;
		const auto began = std::chrono::steady_clock::now();
		const auto late = [&] { return std::chrono::duration<double>(std::chrono::steady_clock::now() - began).count() > seconds; };

		if (auto* render = scene.GetRenderServices(); render && render->HasRenderer() && c.Visuals)
		{
			Register(*render, 1.0e9);
			const auto add = [&](const std::string& name, const Engine::Transform& transform, MeshHandle mesh, std::uint32_t material, bool shadows)
			{
				const entt::entity entity = scene.CreateEntity(name);
				scene.AddComponent<Engine::Transform>(entity, transform);
				Engine::MeshRenderer renderer;
				renderer.Parts = { { mesh, material } };
				renderer.Flags = Swim::Render::RenderObjectFlags::Visible | Swim::Render::RenderObjectFlags::Static;

				if (shadows)
				{
					renderer.Flags = renderer.Flags | Swim::Render::RenderObjectFlags::CastShadows;
				}

				scene.AddComponent<Engine::MeshRenderer>(entity, std::move(renderer));
				entities.push_back(entity);
			};

			std::vector<char> moves(c.Meshes.size(), 0);

			for (const Content::Mover& mover : c.Movers)
			{
				moves[mover.Mesh] = 1;
			}

			for (const auto& pair : c.LooseMeshes)
			{
				for (const std::size_t mesh : pair)
				{
					if (mesh < moves.size() && !extras.Things.empty())
					{
						moves[mesh] = 1;
					}
				}
			}

			for (const std::size_t mesh : c.PieceMeshes)
			{
				if (mesh < moves.size() && !extras.Things.empty())
				{
					moves[mesh] = 1;
				}
			}

			for (; meshes < c.Meshes.size(); ++meshes)
			{
				if (late())
				{
					return false;
				}

				const std::size_t i = meshes;
				const Content::Mesh& mesh = c.Meshes[i];

				if (!moves[i])
				{
					add(mesh.Name, Engine::Transform(), mesh.Handle, c.MaterialIds[mesh.Material], mesh.Shadows);

					if (mesh.Material == Content::Sea)
					{
						seaSheet = entities.back();
					}

					if (mesh.Material >= Content::Screens && mesh.Material < Content::Ways)
					{
						const int k = static_cast<int>(c.Flickers.size());
						c.Flickers.push_back(mesh.Material == Content::Screens ? Content::Flicker{ entities.back() }
								: mesh.Material == Content::Arrows			  ? Content::Flicker{ entities.back(), Content::Arrows, ArrowFrames, 0 }
																			  : Content::Flicker{ entities.back(), Content::People, CrowdFrames, k * 3 });
					}
				}
			}

			for (; movers < c.Movers.size(); ++movers)
			{
				if (late())
				{
					return false;
				}

				const std::size_t m = movers;
				const Content::Mover& mover = c.Movers[m];
				const Content::Mesh& mesh = c.Meshes[mover.Mesh];

				for (int k = 0; k < mover.What.Count; ++k)
				{
					add(mover.What.Name, Engine::Transform(mover.What.At, glm::vec3(1.0f)), mesh.Handle, c.MaterialIds[mesh.Material], mesh.Shadows);
					auto& flags = scene.GetRegistry().get<Engine::MeshRenderer>(entities.back()).Flags;
					flags = mesh.Shadows ? Swim::Render::RenderObjectFlags::Visible | Swim::Render::RenderObjectFlags::CastShadows : Swim::Render::RenderObjectFlags::Visible;
					c.Parts.push_back({ m, k, entities.back() });
				}
			}

			for (; c.Loose.size() < extras.Things.size();)
			{
				if (late())
				{
					return false;
				}

				const LooseThing& thing = extras.Things[c.Loose.size()];
				Engine::Transform transform(thing.At, glm::vec3(1.0f));
				transform.SetRotation(glm::angleAxis(thing.Yaw, glm::vec3(0, 1, 0)));
				std::array<entt::entity, 2> parts{ entt::null, entt::null };

				for (std::size_t k = 0; k < 2; ++k)
				{
					const std::size_t index = c.LooseMeshes[static_cast<std::size_t>(thing.Kind)][k];

					if (index < c.Meshes.size())
					{
						const Content::Mesh& mesh = c.Meshes[index];
						add("Loose thing", transform, mesh.Handle, c.MaterialIds[mesh.Material], mesh.Shadows);
						parts[k] = entities.back();
					}
				}

				c.Loose.push_back(parts);
			}

			for (; parked < c.ParkedCars.size(); ++parked)
			{
				if (late())
				{
					return false;
				}

				const Content::Parked& car = c.ParkedCars[parked];
				const TrafficMeshes& model = GetTrafficMeshes(*render, car.Style);
				// On the bottom of its wheels, noted with the published mesh: modelling the car again to measure
				// it stopped the loading reel for up to 300 ms a style.
				Engine::Transform transform(car.Position - glm::vec3(0.0f, model.Bottom, 0.0f), glm::vec3(1.0f));
				transform.SetRotation(glm::angleAxis(car.Yaw, glm::vec3(0, 1, 0)));
				add("Parked car", transform, model.Body, GetTrafficMaterial(*render, car.Paint), true);
			}
		}

		for (; lamps < c.Lamps.size(); ++lamps)
		{
			const Content::Lamp& lamp = c.Lamps[lamps];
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
			if (colliders == 0)
			{
				physicsMaterial = world->CreateMaterial({ 0.9f, 0.8f, 0.05f });
				wallMaterial = world->CreateMaterial({ 0.15f, 0.1f, 0.1f });
			}

			while (colliders < c.Colliders.size())
			{
				if (late())
				{
					return false;
				}

				const Content::Collider& collider = c.Colliders[colliders++];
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

	void TrackScenery::Build(Engine::Scene& scene, const Track& t, int trackIndex)
	{
		const auto* render = scene.GetRenderServices();
		Prepare(t, trackIndex, render && render->HasRenderer(), scene.GetFileSystem().ResolveAssetPath("Textures/Racing"));
		Spawn(scene);
	}

	void TrackScenery::Unregister(Engine::RenderServices& render)
	{
		if (!content || !content->Visuals || !render.HasRenderer())
		{
			return;
		}

		Content& c = *content;

		for (std::size_t i = 0; i < c.RegisteredMeshes; ++i)
		{
			render.Meshes->Unregister(c.Meshes[i].Name);
		}

		for (std::size_t i = 0; i < c.RegisteredMaterials; ++i)
		{
			render.Materials->Release(c.MaterialIds[i]);

			for (const std::string& name : c.TextureNames[i])
			{
				render.Meshes->UnregisterTexture(name);
			}
		}

		content.reset();
	}

	float TrackScenery::ShowStart(int stunt) const
	{
		float first = -2.0f;

		if (content)
		{
			for (const Content::Mover& mover : content->Movers)
			{
				first = mover.What.Cue == stunt ? std::min(first, mover.What.Begin) : first;
			}

			for (const SceneryBurst& burst : content->Bursts)
			{
				first = burst.Cue == stunt ? std::min(first, burst.At) : first;
			}
		}

		return first;
	}

	void TrackScenery::Show(int stunt, float seconds)
	{
		if (!content)
		{
			return;
		}

		Content& c = *content;

		if (c.Playing != stunt || seconds < c.Clock - 1.0f)
		{
			c.Playing = stunt;
			c.Heard = seconds - 0.05f;
		}

		c.Clock = seconds;
		c.Asked = true;

		for (const SceneryBurst& burst : c.Bursts)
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
		if (!content || thing < 0 || thing >= static_cast<int>(content->Loose.size()))
		{
			return;
		}

		const auto& parts = content->Loose[static_cast<std::size_t>(thing)];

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

	MeshHandle TrackScenery::PieceMesh(int piece) const
	{
		if (!content || !content->Visuals || extras.Things.empty() || piece < 0 || piece >= LoosePieceCount)
		{
			return {};
		}

		const std::size_t mesh = content->PieceMeshes[static_cast<std::size_t>(piece)];
		return mesh < content->Meshes.size() ? content->Meshes[mesh].Handle : MeshHandle{};
	}

	std::vector<SceneryBurst> TrackScenery::TakeBursts()
	{
		return content ? std::exchange(content->Thrown, {}) : std::vector<SceneryBurst>();
	}

	void TrackScenery::Animate(Engine::Scene& scene, float dt)
	{
		if (!content)
		{
			return;
		}

		Content& c = *content;
		c.Time += dt;
		auto& registry = scene.GetRegistry();
		const int picture = static_cast<int>(c.Time * 9.0) % (ScreenFrames * ArrowFrames * CrowdFrames);

		if (picture != c.Picture)
		{
			c.Picture = picture;

			for (const Content::Flicker& what : c.Flickers)
			{
				if (registry.valid(what.Entity))
				{
					registry.patch<Engine::MeshRenderer>(what.Entity,
						[&](Engine::MeshRenderer& renderer)
						{ renderer.Parts[0].MaterialSet = c.MaterialIds[what.First + static_cast<std::size_t>((picture + what.Offset) % what.Pictures)]; });
				}
			}
		}

		if (!c.Asked)
		{
			c.Playing = -1;
		}

		c.Asked = false;

		for (Content::Moving& part : c.Parts)
		{
			if (!registry.valid(part.Entity))
			{
				continue;
			}

			const Content::Mover& mover = c.Movers[part.Mover];
			const SceneryMover& what = mover.What;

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
		spawned = {};

		if (content)
		{
			content->Loose.clear();
			content->Parts.clear();
			content->Flickers.clear();
			content->Picture = -1;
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

	std::vector<PreparedMaterial> PrepareLandscape(const std::string& prefix, const TrackTheme& theme)
	{
		std::vector<PreparedMaterial> out(4);
		ForEachTask(4, [&](int part)
			{
				MaterialSpec spec;
				spec.Roughness = 1.0f;

				switch (part)
				{
				case 0:
				{
					const ThemeGround ground = GroundFor(theme);
					const TextureImage land = MakeGroundTexture(theme.Kind == Scenery::Alpine ? GroundKind::Snow : ground.Primary, ground.Tint, theme.Seed + 11u);
					const TextureImage surface = MakeSurfaceFromColor(land, 0.88f, 0.25f, false, theme.Seed + 12u);
					const TextureImage normal = MakeNormalFromColor(land, 2.0f);
					spec.Name = prefix + "land";
					spec.Color = &land;
					spec.Surface = &surface;
					spec.Normal = &normal;
					spec.LandTile = ground.Tile;
					out[0] = PrepareMaterial(spec);
					break;
				}
				case 1:
				{
					const PaletteImages palette = MakeEnvPalette(theme);
					spec.Name = prefix + "props";
					spec.Color = &palette.Color;
					spec.Cells = PaletteGrid;
					spec.Surface = &palette.Surface;
					spec.Emissive = &palette.Emissive;
					spec.EmissiveFactor = glm::vec3(theme.Night ? 6.0f : 3.0f);
					spec.Metallic = 1.0f;
					out[1] = PrepareMaterial(spec);
					break;
				}
				case 2:
				{
					const TextureImage leaves = MakeFoliageAtlas(theme, theme.Seed + 90u);
					spec.Name = prefix + "foliage";
					spec.Color = &leaves;
					spec.Roughness = 0.72f;
					spec.Masked = true;
					spec.Cutoff = 0.32f;
					spec.DoubleSided = true;
					out[2] = PrepareMaterial(spec);
					break;
				}
				default:
				{
					const TextureImage rock = MakeGroundTexture(theme.Kind == Scenery::Canyon ? GroundKind::RedRock : GroundKind::Rock, glm::vec3(1.0f), theme.Seed + 40u);
					const TextureImage surface = MakeSurfaceFromColor(rock, 0.85f, 0.3f, false, theme.Seed + 67u);
					const TextureImage normal = MakeNormalFromColor(rock, 4.0f);
					spec.Name = prefix + "rock";
					spec.Color = &rock;
					spec.Surface = &surface;
					spec.Normal = &normal;
					out[3] = PrepareMaterial(spec);
					break;
				}
				}
			});
		return out;
	}

} // namespace Game::Racing

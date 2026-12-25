#include "Art/Stadium.h"

#include "Art/Crowd.h"
#include "Art/GroundParts.h"
#include "Art/PitchLayout.h"
#include "Art/StadiumShape.h"
#include "GameFiles.h"
#include "GroundScene.h"
#include "Sim/Teams.h"

#include "Engine/Components/Light.h"
#include "Engine/Components/MeshRenderer.h"
#include "Engine/Components/ParticleEmitter.h"
#include "Engine/Components/SceneShapes.h"
#include "Engine/Components/Transform.h"
#include "Engine/Runtime/GameGraphics.h"
#include "Engine/Systems/Camera/CameraSystem.h"
#include "Engine/Systems/Renderer/Runtime/LiveViews.h"
#include "Engine/Systems/Renderer/Runtime/MeshLibrary.h"
#include "Engine/Systems/Renderer/Runtime/ProceduralMeshes.h"
#include "Engine/Systems/Renderer/Runtime/RenderServices.h"
#include "Engine/Systems/Scene/Scene.h"
#include "Engine/Systems/SceneFile/SceneContent.h"
#include "Engine/Systems/SceneFile/SceneInsert.h"

#include <glm/gtc/constants.hpp>
#include <glm/gtc/quaternion.hpp>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <functional>
#include <iostream>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace SuperStrikers
{

	using namespace Grounds;

	namespace
	{

		using Flags = Swim::Render::RenderObjectFlags;
		using Look = Engine::MaterialDesc;
		constexpr int FlagFrames = 12;

		constexpr const char* FansFile = "Models/Crowd/Fans.glb";
		constexpr const char* FlagFile = "Models/Crowd/Flag.glb";
		constexpr const char* FansLook = "Materials/Crowd/Fans.swimmat";
		constexpr const char* FlagLook = "Materials/Crowd/Flag.swimmat";

		// How high over the floor what is painted on it lies: too little to see, enough to be on top.
		constexpr float CourtHigh = 0.003f;
		constexpr float WordHigh = 0.004f;
		constexpr float LineHigh = 0.007f;
		constexpr float SnowHigh = 0.016f;
		// Somebody keeps the lines free of it.
		constexpr float SweptHigh = 0.019f;
		constexpr float SweptLineHigh = 0.022f;

		std::array<float, 3> Rgb(const glm::vec3& c) { return { c.r, c.g, c.b }; }

		Flags With(Flags flags, Flags what, bool on)
		{
			const auto bits = static_cast<std::uint32_t>(flags);
			const auto bit = static_cast<std::uint32_t>(what);
			return static_cast<Flags>(on ? bits | bit : bits & ~bit);
		}

		void SetFlags(entt::registry& registry, entt::entity entity, Flags flags)
		{
			if (registry.valid(entity) && registry.all_of<Engine::MeshRenderer>(entity) && registry.get<Engine::MeshRenderer>(entity).Flags != flags)
			{
				registry.patch<Engine::MeshRenderer>(entity, [&](Engine::MeshRenderer& renderer) { renderer.Flags = flags; });
			}
		}

		// Beside what moves or flickers: how it was put, and how it was left the last time. When it is
		// not as it was left, somebody has changed it in the editor.
		struct GroundRest
		{
			GroundPose Pose;
			GroundPose Left;
			float Intensity = 0.0f;
			float LeftIntensity = -1.0f;
		};

		// Not what somebody has put beside it.
		bool IsOfGround(const entt::registry& registry, entt::entity entity)
		{
			while (registry.valid(entity) && !registry.all_of<GroundFrame>(entity))
			{
				const auto* transform = registry.try_get<Engine::Transform>(entity);
				entity = transform ? transform->GetParent() : entt::null;
			}

			return registry.valid(entity);
		}

		struct GroundSmoke
		{
			GroundFume Made;
		};

		// --- Smoke and sparks -------------------------------------------------------------------

		Swim::Render::ParticleEmitterDesc Particles(const GroundFume& fume, const glm::vec3& at, int level)
		{
			using namespace Swim::Render;
			ParticleEmitterDesc d;
			const float s = fume.Scale;
			const float much = level == 0 ? 0.35f : level == 1 ? 0.7f : 1.0f;
			d.Direction = { fume.Direction.x, fume.Direction.y, fume.Direction.z };
			d.Seed = static_cast<std::uint32_t>(std::abs(at.x * 31.0f + at.z * 17.0f)) + 1u;
			const auto fade = [&](const glm::vec3& a, float alphaA, const glm::vec3& b, float alphaB, const glm::vec3& c)
			{
				d.ColorOverLife.KeyCount = 4;
				d.ColorOverLife.Times = { 0.0f, 0.12f, 0.6f, 1.0f };
				d.ColorOverLife.Colors = { { { a.r, a.g, a.b, 0.0f }, { a.r, a.g, a.b, alphaA }, { b.r, b.g, b.b, alphaB }, { c.r, c.g, c.b, 0.0f } } };
			};
			const auto grow = [&](float from, float to)
			{
				d.SizeOverLife.KeyCount = 2;
				d.SizeOverLife.Times = { 0, 1, 1, 1 };
				d.SizeOverLife.Values = { from, to, to, to };
			};

			switch (fume.Kind)
			{
			case GroundFumeKind::Sparks:
			case GroundFumeKind::Shower:
				d.Material = ParticleMaterial::Spark;
				d.Facing = ParticleFacing::Velocity;
				d.Stretch = 0.035f;
				d.SizeMin = 0.014f * s;
				d.SizeMax = 0.034f * s;
				d.LifetimeMin = 0.5f;
				d.LifetimeMax = 1.7f;
				d.SpeedMin = 2.0f * s;
				d.SpeedMax = 6.5f * s;
				d.ConeAngle = fume.Kind == GroundFumeKind::Sparks ? 0.5f : 0.85f;
				d.Collision = true;
				d.GroundHeight = 0.02f;
				d.Restitution = 0.35f;
				d.Drag = 0.4f;
				d.ColorOverLife.KeyCount = 3;
				d.ColorOverLife.Times = { 0.0f, 0.45f, 1.0f, 1.0f };
				d.ColorOverLife.Colors = { { { 26.0f, 17.0f, 7.5f, 1.0f }, { 17.0f, 6.0f, 1.2f, 1.0f }, { 3.0f, 0.4f, 0.05f, 0.0f }, { 0, 0, 0, 0 } } };

				if (fume.Kind == GroundFumeKind::Sparks)
				{
					d.Capacity = 900;
					d.Rate = 0.0f;
					d.Duration = std::max(fume.Every, 0.5f);

					for (int k = 0; k < 9; ++k)
					{
						d.Bursts.push_back({ 0.07f * static_cast<float>(k), static_cast<std::uint32_t>(46.0f * much) });
					}
				}
				else
				{
					d.Capacity = 1200;
					d.Rate = 480.0f * much;
				}

				break;
			case GroundFumeKind::Embers:
				d.Material = ParticleMaterial::Spark;
				d.Capacity = 256;
				d.Rate = 13.0f * much * s;
				d.Shape = ParticleShape::Box;
				d.ShapeExtent = { 1.6f * s, 0.05f, 0.4f * s };
				d.SizeMin = 0.016f;
				d.SizeMax = 0.036f;
				d.SpeedMin = 0.6f;
				d.SpeedMax = 1.9f;
				d.ConeAngle = 0.5f;
				d.LifetimeMin = 1.6f;
				d.LifetimeMax = 4.4f;
				d.Gravity = { 0.12f, 0.5f, 0.05f };
				d.Drag = 0.3f;
				d.ColorOverLife.KeyCount = 3;
				d.ColorOverLife.Times = { 0.0f, 0.6f, 1.0f, 1.0f };
				d.ColorOverLife.Colors = { { { 13.0f, 6.0f, 1.6f, 1.0f }, { 8.0f, 2.2f, 0.4f, 0.8f }, { 2.0f, 0.3f, 0.05f, 0.0f }, { 0, 0, 0, 0 } } };
				break;
			case GroundFumeKind::Flames:
				d.Material = ParticleMaterial::Fire;
				d.Capacity = 128;
				d.Rate = 30.0f * std::max(much, 0.6f);
				d.Shape = ParticleShape::Disc;
				d.ShapeExtent = { 0.3f * s, 0, 0 };
				d.Facing = ParticleFacing::UprightY;
				d.SizeMin = 0.55f * s;
				d.SizeMax = 1.05f * s;
				d.AspectMin = 1.3f;
				d.AspectMax = 1.9f;
				d.SpeedMin = 0.7f * s;
				d.SpeedMax = 1.6f * s;
				d.ConeAngle = 0.2f;
				d.LifetimeMin = 0.45f;
				d.LifetimeMax = 0.95f;
				d.Gravity = { 0, 1.2f, 0 };
				grow(0.7f, 0.5f);
				d.ColorOverLife.KeyCount = 3;
				d.ColorOverLife.Times = { 0.0f, 0.5f, 1.0f, 1.0f };
				d.ColorOverLife.Colors = { { { 5.0f, 2.5f, 0.75f, 0.9f }, { 3.6f, 1.1f, 0.2f, 0.7f }, { 0.8f, 0.12f, 0.02f, 0.0f }, { 0, 0, 0, 0 } } };
				break;
			case GroundFumeKind::Smoke:
			case GroundFumeKind::Steam:
			case GroundFumeKind::Flare:
			{
				const bool steam = fume.Kind == GroundFumeKind::Steam;
				const bool flare = fume.Kind == GroundFumeKind::Flare;
				d.Material = ParticleMaterial::Smoke;
				d.Blend = ParticleBlendMode::AlphaBlend;
				d.Capacity = flare ? 192 : 96;
				d.Rate = (flare ? 26.0f : steam ? 9.0f : 5.0f) * std::max(much, 0.5f);
				d.SizeMin = (flare ? 0.6f : 0.7f) * s;
				d.SizeMax = (flare ? 1.1f : 1.2f) * s;
				d.SpeedMin = (steam ? 1.1f : 0.8f) * std::sqrt(s);
				d.SpeedMax = (steam ? 2.0f : 1.6f) * std::sqrt(s);
				d.ConeAngle = 0.28f;
				d.LifetimeMin = steam ? 1.6f : flare ? 3.0f : 5.0f;
				d.LifetimeMax = steam ? 3.2f : flare ? 5.5f : 10.0f;
				d.Gravity = { 0.16f, 0.12f, 0.03f };
				d.Drag = 0.15f;
				d.RotationMax = 6.28f;
				d.AngularVelocityMin = -0.3f;
				d.AngularVelocityMax = 0.3f;
				grow(0.7f, flare ? 4.2f : 3.4f);
				const glm::vec3 color = flare ? Linear(glm::mix(fume.Color, glm::vec3(1.0f), 0.12f)) : steam ? glm::vec3(0.62f, 0.64f, 0.67f) : glm::vec3(0.16f, 0.15f, 0.145f);
				const float alpha = flare ? 0.62f : steam ? 0.16f : 0.3f;
				fade(color, alpha, color, alpha * 0.6f, color);
				break;
			}
			case GroundFumeKind::Confetti:
				d.Material = ParticleMaterial::Sprite;
				d.Blend = ParticleBlendMode::AlphaBlend;
				d.Capacity = 1400;
				d.Rate = 230.0f * much;
				d.Shape = ParticleShape::Box;
				d.ShapeExtent = { 4.0f, 0.5f, 1.0f };
				d.SizeMin = 0.05f;
				d.SizeMax = 0.095f;
				d.AspectMin = 0.4f;
				d.AspectMax = 0.8f;
				d.SpeedMin = 4.0f;
				d.SpeedMax = 11.0f;
				d.ConeAngle = 0.55f;
				d.LifetimeMin = 3.5f;
				d.LifetimeMax = 6.0f;
				d.Gravity = { 0.2f, -2.2f, 0.1f };
				d.Drag = 1.1f;
				d.RotationMax = 6.28f;
				d.AngularVelocityMin = -9.0f;
				d.AngularVelocityMax = 9.0f;
				d.Collision = true;
				d.GroundHeight = 0.03f;
				d.Restitution = 0.0f;
				d.Friction = 0.9f;
				fade(Linear(fume.Color), 1.0f, Linear(fume.Color), 1.0f, Linear(fume.Color));
				break;
			}

			return d;
		}

	} // namespace

	// --- In a scene ---------------------------------------------------------------------------

	struct Stadium::State
	{
		struct Waving
		{
			entt::entity Cloth = entt::null;
			entt::entity Pole = entt::null;
			glm::vec3 At{ 0.0f };
			float Phase = 0.0f;
			int Side = 0;
			int Frame = -1;
		};

		struct ViewCamera
		{
			bool Shown = true;
			Engine::LiveViewHandle Handle;
			glm::vec3 Position{ 0.0f };
			glm::vec3 Target{ 0.0f };
			float Fov = 40.0f;
			bool Held = false;
			bool Cut = true;
		};

		int Ground = 0;
		Pitch P;
		std::optional<GroundSize> Size; // The baked one nearest to it.

		std::string SheetFile() const { return GetSheetFile(Ground, *Size); }

		std::array<int, 2> Teams{ 0, 1 };
		std::array<Colours, 2> Wear;
		bool Edited = false;
		bool Started = false;
		bool Complete = false;
		Engine::SceneInsert Scenery;
		Engine::SceneContent* Content = nullptr;

		std::vector<std::function<void(Engine::Scene&)>> Steps;
		std::size_t Step = 0;
		std::vector<entt::entity> Entities;
		std::vector<std::string> Sheets; // The names of the meshes laid for this pitch.
		std::vector<std::uint32_t> Looks; // And of its own materials.
		std::array<std::vector<entt::entity>, 2> Ends; // The fences over the left end and the right.
		std::array<bool, 2> EndShown{ true, true };
		std::vector<std::pair<entt::entity, GroundPose>> CornerFlags;
		entt::entity SnowSheet = entt::null;
		entt::entity SweptSheet = entt::null;
		entt::entity LineSheet = entt::null;

		std::vector<Waving> Banners;
		std::array<Engine::MeshLibrary::MeshHandle, FlagFrames> FlagMeshes;
		std::array<std::uint32_t, 2> FanLooks{};
		std::array<std::uint32_t, 2> FlagLooks{};
		Crowd People;
		std::size_t Stands = 0; // What the people were last put on.
		std::array<ViewCamera, StadiumViews> Views;

		glm::vec3 Ball{ 0.0f };
		float Time = 0.0f;
		float Floods = -1.0f;
		float ScreenLevel = -1.0f;
		float Snow = -1.0f;
		float Night = -1.0f;
		std::size_t Shaded = 0; // How many parts have their shadows as Sunlit says.
		bool Sunlit = true;

		std::string Own(std::string_view key) const { return GetGroundMaterial(Ground, key); }

		void Choose(Engine::Scene& scene, int stadium, const Pitch& pitch, int home, int away);
		bool Read();
		void Paint(Engine::Scene& scene);
		void Plan(Engine::Scene& scene);
		void LaySheets(Engine::Scene& scene);
		void LayWords(Engine::Scene& scene);
		void Gather(Engine::Scene& scene);
		void MakeViews(Engine::Scene& scene);
		void AimViews(Engine::Scene& scene, float dt);
		void Dress(Engine::Scene& scene);
		void Shade(Engine::Scene& scene);
		void MoveParts(Engine::Scene& scene, float excitement);
		void Flicker(Engine::Scene& scene);
		void Smoke(Engine::Scene& scene, int cheeringTeam);
		void Wave(Engine::Scene& scene, float excitement, int cheeringTeam);
		void HideEnds(Engine::Scene& scene, const glm::vec3& eye);

		// A material of the ground's files, as this match wants it.
		template <typename F> void Change(const std::string& path, const F& edit)
		{
			Look look;

			if (Content->GetMaterialDesc(path, look))
			{
				edit(look);
				Content->GetRender()->Materials->Update(Content->GetMaterial(path), look);
			}
		}

		// Another material beginning as that of a file.
		template <typename F> std::uint32_t Copy(const std::string& path, const std::string& name, const F& edit)
		{
			Look look;
			Content->GetMaterialDesc(path, look);
			look.Name = "Strikers ground " + name;
			edit(look);
			auto& materials = *Content->GetRender()->Materials;
			const std::uint32_t set = materials.GetOrCreate(look);
			materials.Update(set, look);
			Looks.push_back(set);
			return set;
		}

		Swim::Assets::AssetHandle<Swim::Assets::TextureAsset> ClubPicture(int side, const std::string& what)
		{
			const bool swapped = Wear[static_cast<std::size_t>(side)].Main != ColoursOf(Teams[static_cast<std::size_t>(side)]).Main;
			return Content->GetTexture(GetClubPicture(Teams[static_cast<std::size_t>(side)], what, swapped), Engine::CookUse::Color);
		}

		entt::entity Place(Engine::Scene& scene, const char* name, std::vector<Engine::MeshRendererPart> parts, const Engine::Transform& where, Flags flags)
		{
			const entt::entity e = scene.CreateEntity(name);
			scene.AddComponent<Engine::Transform>(e, where);
			Engine::MeshRenderer renderer;
			renderer.Parts = std::move(parts);
			renderer.Flags = flags;
			renderer.LodBias = Swim::Render::HasAny(flags, Flags::CastShadows) ? WholeShadow : 0.0f;
			scene.AddComponent<Engine::MeshRenderer>(e, std::move(renderer));
			Entities.push_back(e);
			return e;
		}

		entt::entity PlaceSheet(Engine::Scene& scene, const char* name, const SheetMesh& mesh, std::uint32_t material, float high)
		{
			static int number = 0;
			Sheets.push_back("Strikers sheet " + std::to_string(++number));
			const auto handle = scene.GetRenderServices()->Meshes->Register(Sheets.back(), mesh);
			return Place(scene, name, { { handle, material } }, Engine::Transform({ 0.0f, high, 0.0f }, glm::vec3(1.0f)), Flags::Visible | Flags::Static);
		}
	};

	Stadium::Stadium() : state(std::make_unique<State>()) {}

	Stadium::~Stadium() = default;

	void Stadium::State::Choose(Engine::Scene& scene, int stadium, const Pitch& pitch, int home, int away)
	{
		stadium = std::clamp(stadium, 0, StadiumCount - 1);

		// Asked every frame while loading, and it takes reading the scene.
		if (!Size || stadium != Ground || pitch.HalfLength != P.HalfLength || pitch.HalfWidth != P.HalfWidth)
		{
			Size = GetNearestSize(stadium, pitch);
		}

		Ground = stadium;
		P = pitch;
		Teams = { home, away };
		Wear = { ColoursOf(home), ColoursOf(away, home) };
		const auto* render = scene.GetRenderServices();
		Content = render && render->HasRenderer() ? scene.GetContent() : nullptr;
	}

	bool Stadium::IsStarted() const { return state->Started; }

	void Stadium::Start(Engine::Scene& scene, int stadium, const Pitch& pitch, int homeTeam, int awayTeam, bool edited)
	{
		State& s = *state;
		s.Choose(scene, stadium, pitch, homeTeam, awayTeam);
		s.Edited = edited;
		s.Started = true;

		if (!s.Content)
		{
			s.Complete = true; // Nothing to be seen: nothing to place.
			return;
		}

		// The last ground stays, for another match on it.
		static int kept = -1;

		if (kept >= 0 && kept != s.Ground)
		{
			for (const char* kind : { "Models", "Materials", "Textures" })
			{
				s.Content->Release(std::string(kind) + "/Grounds/" + std::string(GetGroundFolder(kept)) + "/");
			}
		}

		kept = s.Ground;

		if (!edited)
		{
			s.Scenery.Start(scene, GetGroundTypes(), GetGameFiles(), LayGround(s.Ground, pitch), IsGroundRecord);
		}

		s.Read();
	}

	// Asks for everything that is not shown by the scene's own entities. True once it is there.
	bool Stadium::State::Read()
	{
		const std::string folder = "Models/Grounds/" + std::string(GetGroundFolder(Ground)) + "/";
		bool there = true;
		const auto kit = [&](const std::string& path) { there = Content->GetKit(path) != nullptr && there; };
		const auto look = [&](const std::string& path)
		{
			Look unused;
			there = Content->GetMaterialDesc(path, unused) && there;
		};
		kit(folder + "Pitch.glb");
		kit(SheetFile());
		kit(FansFile);
		kit(FlagFile);

		for (const std::string& word : GetFloorWords(Ground, Teams[0]))
		{
			kit("Models/" + word + ".glb");
		}

		for (const char* key : { "Floor Small", "Floor Medium", "Floor Large", "Line", "SnowPitch Small", "SnowPitch Medium", "SnowPitch Large", "SnowTops", "Flood", "Screen0", "Screen1", "Screen2" })
		{
			const std::string_view name = key;

			// Of the floors and their snow, the nearest size.
			if ((!name.starts_with("Floor") && !name.starts_with("SnowPitch")) || name.ends_with(GetSizeName(*Size)))
			{
				look(Own(key));
			}
		}

		if (HasCourt(Ground))
		{
			look(Own("Box"));
			look(Own("Circle"));
		}

		for (const char* key : { "HomeMain", "HomeSecond", "HomeAccent", "AwayMain", "AwaySecond", "AwayAccent", "GlowHome", "GlowAway" })
		{
			look("Materials/Grounds/Clubs/" + std::string(key) + ".swimmat");
		}

		for (const int side : { 0, 1 })
		{
			const std::string who = side == 0 ? "Home" : "Away";

			for (const std::string& what : { std::string("Fans"), std::string("Flag"), who + " Motto", who + " Wall" })
			{
				there = ClubPicture(side, what).IsValid() && there;
			}
		}

		if (HasBanners(Ground))
		{
			for (int k = 0; k < 4; ++k)
			{
				there = ClubPicture(k % 2, "Banner " + std::to_string(k)).IsValid() && there;
			}
		}

		return there;
	}

	namespace
	{

		std::size_t asked = 0; // The most files that were waited for since the last Preload.

	} // namespace

	void Stadium::Preload(Engine::Scene& scene, int stadium, const Pitch& pitch, int homeTeam, int awayTeam)
	{
		State coming;
		coming.Choose(scene, stadium, pitch, homeTeam, awayTeam);
		asked = 0;

		if (!coming.Content)
		{
			return;
		}

		coming.Read();
		const Engine::SceneDocument ground = LayGround(coming.Ground, pitch);

		for (const Engine::EntityRecord& record : ground.GetEntities())
		{
			if (const Engine::ComponentRecord* model = record.Find("Model"); model && ground.IsEnabled(record.Id))
			{
				Engine::ModelShape shape;
				GetGroundTypes().Find("Model")->Write(&shape, model->Fields);
				coming.Content->Preload(shape.File.Path);
			}
		}

		asked = coming.Content->GetPendingCount();
	}

	float Stadium::GetProgress(const Engine::Scene& scene)
	{
		const std::size_t left = scene.GetContent() ? scene.GetContent()->GetPendingCount() : 0;
		asked = std::max(asked, left);
		return left == 0 ? 1.0f : 1.0f - static_cast<float>(left) / static_cast<float>(asked);
	}

	// The clubs' colours and pictures on the ground's materials.
	void Stadium::State::Paint(Engine::Scene& scene)
	{
		for (const std::size_t side : { std::size_t(0), std::size_t(1) })
		{
			const std::string who = side == 0 ? "Home" : "Away";
			const Colours& wear = Wear[side];
			const auto paint = [&](const char* what, const glm::vec3& color)
			{
				const glm::vec3 c = Linear(color);
				Change("Materials/Grounds/Clubs/" + who + what + ".swimmat", [&](Look& m) { m.BaseColor = { c.r, c.g, c.b, 1.0f }; });
			};
			paint("Main", wear.Main);
			paint("Second", wear.Second);
			paint("Accent", wear.Accent);
			Change("Materials/Grounds/Clubs/Glow" + who + ".swimmat",
				[&](Look& m)
				{
					const glm::vec3 dim = Linear(wear.Accent * 0.4f);
					m.BaseColor = { dim.r, dim.g, dim.b, 1.0f };
					m.Emissive = Rgb(Linear(wear.Accent) * 7.0f);
				});
			FanLooks[side] = Copy(FansLook, "fans " + who, [&](Look& m) { m.BaseColorTexture = ClubPicture(static_cast<int>(side), "Fans"); });
			FlagLooks[side] = Copy(FlagLook, "flag " + who, [&](Look& m) { m.BaseColorTexture = ClubPicture(static_cast<int>(side), "Flag"); });
		}

		if (HasBanners(Ground))
		{
			for (int k = 0; k < 4; ++k)
			{
				Change(Own("Banner" + std::to_string(k)), [&](Look& m) { m.BaseColorTexture = ClubPicture(k % 2, "Banner " + std::to_string(k)); });
			}
		}

		MakeViews(scene);
	}

	void Stadium::State::LaySheets(Engine::Scene& scene)
	{
		const std::string named = " " + std::string(GetSizeName(*Size));
		const std::uint32_t floor = Content->GetMaterial(Own("Floor" + named));
		const Engine::ModelKit* baked = Content->GetKit(SheetFile());
		const std::string measures = GetMeasures(P);
		std::vector<PitchSheet> laid; // Of a size that nobody baked.
		const auto place = [&](const char* name, const char* mesh, std::uint32_t material, float high)
		{
			if (const Engine::ModelPiece* piece = baked ? baked->Find(mesh + measures) : nullptr)
			{
				const entt::entity e = Place(scene, name, { { piece->Parts.front().Mesh, material } }, Engine::Transform({ 0.0f, high, 0.0f }, glm::vec3(1.0f)), Flags::Visible | Flags::Static);
				scene.GetRegistry().patch<Engine::MeshRenderer>(e, [](Engine::MeshRenderer& renderer) { renderer.LodBias = WholeShadow; }); // No line is ever too thin.
				return e;
			}

			if (laid.empty())
			{
				laid = SuperStrikers::LaySheets(Ground, P, GetBakedPitch(Ground, *Size));
			}

			return PlaceSheet(scene, name, std::ranges::find(laid, mesh, &PitchSheet::Name)->Mesh, material, high);
		};
		place("Floor", "Floor", floor, 0.0f);
		LineSheet = place("Lines", "Lines", Content->GetMaterial(Own("Line")), LineHigh);
		SnowSheet = place("Snow", "Floor", Content->GetMaterial(Own("SnowPitch" + named)), SnowHigh);
		SweptSheet = place("Swept", "Swept", floor, SweptHigh);
		SetFlags(scene.GetRegistry(), SnowSheet, Flags::None);
		SetFlags(scene.GetRegistry(), SweptSheet, Flags::None);

		if (HasCourt(Ground))
		{
			place("Boxes", "Boxes", Content->GetMaterial(Own("Box")), CourtHigh);
			place("Circle", "Circle", Content->GetMaterial(Own("Circle")), CourtHigh);
		}
	}

	// The home side's letters in the circle, the ground's name to the left and right of it.
	void Stadium::State::LayWords(Engine::Scene& scene)
	{
		const std::vector<std::string> words = GetFloorWords(Ground, Teams[0]);
		const auto at = static_cast<std::size_t>(Ground);
		// What the lines are painted with, and some of the club's colour. On turf less of it stays.
		constexpr std::array<glm::vec3, StadiumCount> lines{ { { 0.9f, 0.78f, 0.36f }, { 0.9f, 0.91f, 0.9f }, { 0.93f, 0.94f, 0.9f }, { 0.88f, 0.86f, 0.82f }, { 0.9f, 0.92f, 0.88f } } };
		constexpr std::array<float, StadiumCount> covers{ 0.62f, 0.62f, 0.45f, 0.62f, 0.5f };
		const float cover = covers[at];
		glm::vec3 ink = Linear(glm::vec3(0.93f, 0.9f, 0.82f));

		if (!HasCourt(Ground))
		{
			// The renderer mixes light, a painter colours: over the average floor both come out the same.
			constexpr std::array<glm::vec3, StadiumCount> floors{ { { 0.33f, 0.3f, 0.28f }, { 0.39f, 0.4f, 0.39f }, { 0.11f, 0.25f, 0.32f }, { 0.28f, 0.26f, 0.25f }, { 0.14f, 0.26f, 0.09f } } };
			constexpr float Shade = 0.925f; // Of the word's picture.
			const glm::vec3 seen = glm::mix(floors[at], glm::mix(lines[at], Wear[0].Main, 0.45f) * Shade, cover);
			ink = glm::max((Linear(seen) - (1.0f - cover) * Linear(floors[at])) / (cover * Linear(glm::vec3(Shade))), glm::vec3(0.0f));
		}

		for (std::size_t k = 0; k < words.size(); ++k)
		{
			const Engine::ModelKit* kit = Content->GetKit("Models/" + words[k] + ".glb");
			const Engine::ModelPiece* piece = kit ? kit->Find("Word") : nullptr;

			if (!piece)
			{
				continue;
			}

			const auto [x, high] = PlaceWord(P, k == 0 ? 0 : k == 1 ? -1 : 1, piece->BoundsMax.x - piece->BoundsMin.x);
			const std::uint32_t look = Copy("Materials/" + words[k] + ".swimmat", "word " + std::to_string(k), [&](Look& m) { m.BaseColor = { ink.r, ink.g, ink.b, cover }; });
			Place(scene, "Word", { { piece->Parts.front().Mesh, look } }, Engine::Transform({ x, WordHigh, 0.0f }, glm::vec3(high)), Flags::Visible | Flags::Static);
		}
	}

	void Stadium::State::Plan(Engine::Scene& scene)
	{
		Steps.push_back([this](Engine::Scene& into) { Paint(into); });
		Steps.push_back([this](Engine::Scene& into) { LaySheets(into); });
		Steps.push_back([this](Engine::Scene& into) { LayWords(into); });

		if (const Engine::ModelKit* kit = Content->GetKit("Models/Grounds/" + std::string(GetGroundFolder(Ground)) + "/Pitch.glb"))
		{
			for (PitchPiece& piece : LayPitch(Ground, P))
			{
				Steps.push_back(
					[this, kit, piece = std::move(piece)](Engine::Scene& into)
					{
						std::vector<Engine::MeshRendererPart> parts;

						if (const Engine::ModelPiece* body = kit->Find(piece.Name))
						{
							parts = body->Parts;
						}

						if (const Engine::ModelPiece* face = piece.Face.empty() ? nullptr : kit->Find(piece.Face))
						{
							Engine::MeshRendererPart part = face->Parts.front();

							if (const ClubBoard board = GetClubBoard(piece.Board); board != ClubBoard::None)
							{
								const bool home = board == ClubBoard::HomeMotto || board == ClubBoard::HomeWall;
								const std::string what = std::string(home ? "Home" : "Away") + (board == ClubBoard::HomeMotto || board == ClubBoard::AwayMotto ? " Motto" : " Wall");
								part.MaterialSet = Copy(Own("Club Board"), what,
									[&](Look& m)
									{
										m.BaseColorTexture = ClubPicture(home ? 0 : 1, what);
										m.EmissiveTexture = m.Emissive[0] > 0.0f ? m.BaseColorTexture : m.EmissiveTexture;
									});
							}

							parts.push_back(part);
						}

						const Flags flags = Flags::Visible | Flags::CastShadows | (piece.Flag ? Flags::None : Flags::Static);
						const entt::entity e = Place(into, "Pitch", std::move(parts), Engine::Transform(piece.At, piece.Scale, piece.Turn), flags);

						if (piece.End >= 0)
						{
							Ends[static_cast<std::size_t>(piece.End)].push_back(e);
						}

						if (piece.Flag)
						{
							CornerFlags.emplace_back(e, GroundPose{ piece.At, piece.Turn, piece.Scale });
						}
					});
			}
		}

		if (const Engine::ModelKit* flags = Content->GetKit(FlagFile))
		{
			for (int f = 0; f < FlagFrames; ++f)
			{
				const Engine::ModelPiece* cloth = flags->Find("Cloth " + std::to_string(f));
				FlagMeshes[static_cast<std::size_t>(f)] = cloth ? cloth->Parts.front().Mesh : Engine::MeshLibrary::MeshHandle{};
			}
		}

		Steps.push_back([this](Engine::Scene& into) { Gather(into); });
	}

	// The people, on the rows that the scene has now.
	void Stadium::State::Gather(Engine::Scene& scene)
	{
		auto& registry = scene.GetRegistry();
		std::vector<FanRow> rows;
		std::vector<std::pair<glm::vec3, float>> flags;

		for (const auto [entity, row, transform] : registry.view<GroundRow, Engine::Transform>().each())
		{
			const glm::mat4& where = transform.GetWorldMatrix(registry);
			const glm::vec3 along = glm::normalize(glm::vec3(where[0])) * (row.Length * 0.5f);
			const glm::vec3 facing = glm::normalize(glm::vec3(where[2]));
			rows.push_back({ glm::vec3(where[3]) - along, glm::vec3(where[3]) + along, { facing.x, facing.z }, row.Fill, row.Side });
		}

		for (const auto [entity, flag, transform] : registry.view<GroundFlag, Engine::Transform>().each())
		{
			flags.emplace_back(transform.GetWorldPosition(registry), flag.Phase);
		}

		// The registry has them in no order to rely on: the same ground has the same people.
		const auto key = [](const glm::vec3& at) { return std::array{ at.z, at.y, at.x }; };
		std::sort(rows.begin(), rows.end(), [&](const FanRow& a, const FanRow& b) { return key(a.From) < key(b.From); });
		std::sort(flags.begin(), flags.end(), [&](const auto& a, const auto& b) { return key(a.first) < key(b.first); });
		std::size_t stands = rows.size() * 31 + flags.size();
		const auto mix = [&stands](float value) { stands = stands * 1099511628211ull ^ std::hash<float>{}(value); };

		for (const FanRow& row : rows)
		{
			for (const float value : { row.From.x, row.From.y, row.From.z, row.To.x, row.To.y, row.To.z, row.Fill, static_cast<float>(row.Side) })
			{
				mix(value);
			}
		}

		for (const auto& [at, phase] : flags)
		{
			mix(at.x + at.y + at.z + phase);
		}

		if (stands == Stands)
		{
			return;
		}

		Stands = stands;
		People.Destroy(scene);
		People.Arrange(rows, 4711u + static_cast<std::uint32_t>(Ground) * 977u);

		for (const Waving& w : Banners)
		{
			for (const entt::entity e : { w.Cloth, w.Pole })
			{
				std::erase(Entities, e);
				scene.DestroyEntity(e);
			}
		}

		Banners.clear();
		const Engine::ModelKit* kit = Content->GetKit(FlagFile);
		const Engine::ModelPiece* pole = kit ? kit->Find("Pole") : nullptr;

		for (const auto& [at, phase] : flags)
		{
			Waving w;
			w.At = at;
			w.Phase = phase;
			w.Side = at.x < 0.0f ? 0 : 1;
			w.Pole = Place(scene, "Flag pole", pole ? pole->Parts : std::vector<Engine::MeshRendererPart>{}, Engine::Transform(at, glm::vec3(1.0f)), Flags::Visible);
			w.Cloth = Place(scene, "Flag", { { FlagMeshes[0], FlagLooks[static_cast<std::size_t>(w.Side)] } }, Engine::Transform(at, glm::vec3(1.0f)), Flags::Visible);
			Banners.push_back(w);
		}
	}

	void Stadium::State::MakeViews(Engine::Scene& scene)
	{
		Engine::LiveViews* views = Engine::GetLiveViews(scene.GetRenderServices());

		for (const auto [entity, screen] : scene.GetRegistry().view<GroundScreen>().each())
		{
			const int k = std::clamp(screen.View, 0, StadiumViews - 1);
			ViewCamera& view = Views[static_cast<std::size_t>(k)];

			if (!views || view.Handle.IsValid())
			{
				continue;
			}

			Engine::LiveViewDesc desc;
			desc.Name = "Strikers view " + std::to_string(k);
			desc.Width = 640;
			desc.Height = 360;
			desc.Supersample = 1;
			desc.Interval = 5;
			desc.HiddenViewGroups = Flags::ViewGroup3;
			desc.ShadowResolution = 512;
			desc.ExposureCompensation = 0.15f; // Broadcast: brighter than the eye has it.
			view.Handle = views->Create(desc);
		}

		ScreenLevel = -1.0f;
	}

	bool Stadium::Load(Engine::Scene& scene, double seconds)
	{
		State& s = *state;

		if (s.Complete || !s.Started)
		{
			return s.Complete;
		}

		if (s.Steps.empty())
		{
			const bool there = s.Read();

			if (s.Content->GetPendingCount() > 0)
			{
				return false;
			}

			if (!there)
			{
				std::cerr << "[Strikers] Some of the ground's files are missing: run Make Assets. " << s.Content->GetError() << '\n';
			}

			s.Plan(scene);
		}

		const auto start = std::chrono::steady_clock::now();
		const auto late = [&] { return std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count() > seconds; };

		while (s.Step < s.Steps.size())
		{
			s.Steps[s.Step++](scene);

			if (late())
			{
				return false;
			}
		}

		while (!s.People.Spawn(scene, s.Content->GetKit(FansFile), s.FanLooks, 24))
		{
			if (late())
			{
				return false;
			}
		}

		s.Complete = true;
		return true;
	}

	// The automatic cameras: one behind and above the left goal, one that stays close on the ball
	// from the broadcast side, one from over the far boards.
	void Stadium::State::AimViews(Engine::Scene& scene, float dt)
	{
		Engine::LiveViews* views = Engine::GetLiveViews(scene.GetRenderServices());

		if (!views)
		{
			return;
		}

		auto& registry = scene.GetRegistry();
		const float follow = 1.0f - std::exp(-3.5f * dt);
		// The picture's corners make a cone; a sphere outside it cannot be seen.
		const auto* lens = scene.GetCameraSystem();
		const glm::vec3 eye = lens ? lens->GetCamera().GetPosition() : glm::vec3(0.0f);
		const glm::vec3 forward = lens ? lens->GetCamera().GetForward() : glm::vec3(0, 0, -1);
		const float spread = lens ? std::tan(glm::radians(lens->GetCamera().GetFieldOfView()) * 0.5f) * 2.1f : 1.0f;

		for (int k = 0; k < StadiumViews; ++k)
		{
			ViewCamera& view = Views[static_cast<std::size_t>(k)];

			if (!view.Handle.IsValid())
			{
				continue;
			}

			// Nobody films for a screen that is out of the picture.
			bool shown = lens == nullptr;

			for (const auto [entity, screen, transform] : registry.view<GroundScreen, Engine::Transform>().each())
			{
				if (screen.View != k)
				{
					continue;
				}

				const glm::vec3 to = transform.GetWorldPosition(registry) - eye;
				const float ahead = glm::dot(to, forward);
				const float side = std::sqrt(std::max(glm::dot(to, to) - ahead * ahead, 0.0f));
				shown = shown || (ahead > -screen.Radius && side < std::max(ahead, 0.0f) * spread + screen.Radius * std::sqrt(1.0f + spread * spread));
			}

			if (shown != view.Shown)
			{
				view.Shown = shown;
				views->SetEnabled(view.Handle, shown);
			}

			if (!view.Held)
			{
				glm::vec3 position(0.0f);
				glm::vec3 target(Ball.x, 0.5f + Ball.y * 0.5f, Ball.z);
				float fov = 40.0f;

				switch (k)
				{
				case 0:
					position = { -P.HalfLength + 0.8f, 7.6f, 0.0f };
					target = glm::mix(glm::vec3(P.HalfLength * 0.1f, 0.0f, 0.0f), target, 0.55f);
					fov = 52.0f;
					break;
				case 1:
					position = { Ball.x * 0.94f, 3.1f, std::min(Ball.z + 8.5f, P.HalfWidth + 3.0f) };
					target.y += 0.35f;
					fov = 38.0f;
					break;
				default:
					position = { Ball.x * 0.55f, 6.4f, -P.HalfWidth + 0.7f };
					target = glm::mix(glm::vec3(Ball.x * 0.8f, 0.0f, P.HalfWidth * 0.2f), target, 0.6f);
					fov = 56.0f;
					break;
				}

				view.Position = view.Cut ? position : glm::mix(view.Position, position, follow);
				view.Target = view.Cut ? target : glm::mix(view.Target, target, std::min(follow * 1.8f, 1.0f));
				view.Fov = fov;
			}

			Engine::LiveViewCamera camera;
			camera.Position = { view.Position.x, view.Position.y, view.Position.z };
			camera.LookAt({ view.Target.x, view.Target.y, view.Target.z });
			camera.VerticalFov = glm::radians(view.Fov);
			views->SetCamera(view.Handle, camera, view.Cut);
			view.Cut = false;
		}
	}

	// The lamps, screens and snow as MatchLook wants them. A material is only touched when it changes.
	void Stadium::State::Dress(Engine::Scene& scene)
	{
		const Dressing& now = GroundDressing();
		auto& registry = scene.GetRegistry();

		if (std::abs(now.Floods - Floods) > 0.01f)
		{
			Floods = now.Floods;
			const auto floods = StadiumFloods(Ground, P);
			const glm::vec3 color = floods.empty() ? glm::vec3(1.0f) : floods.front().Color;
			Change(Own("Flood"), [&](Look& m) { m.Emissive = Rgb(color * 34.0f * Floods); });
		}

		if (std::abs(now.Screens - ScreenLevel) > 0.02f * std::max(ScreenLevel, 0.1f))
		{
			ScreenLevel = now.Screens;

			for (int k = 0; k < StadiumViews; ++k)
			{
				Change(Own("Screen" + std::to_string(k)),
					[&](Look& m)
					{
						m.Emissive = Rgb(glm::vec3(ScreenLevel));

						if (const auto view = Views[static_cast<std::size_t>(k)].Handle; view.IsValid())
						{
							m.BaseColor = { 0.02f, 0.02f, 0.02f, 1.0f };
							m.BaseColorTexture = {};
							m.EmissiveTexture = {};
							m.EmissiveView = view;
						}
					});
			}
		}

		if (std::abs(now.Snow - Snow) > 0.004f)
		{
			Snow = now.Snow;
			const bool lies = Snow > 0.004f;
			// The more has fallen, the thinner the places that hold it.
			Change(Own("SnowPitch " + std::string(GetSizeName(*Size))), [&](Look& m) { m.AlphaCutoff = glm::mix(1.0f, 0.3f, Snow); });
			Change(Own("SnowTops"), [&](Look& m) { m.AlphaCutoff = glm::mix(1.0f, 0.06f, Snow); });

			for (const entt::entity sheet : { SnowSheet, SweptSheet })
			{
				SetFlags(registry, sheet, lies ? Flags::Visible | Flags::Static : Flags::None);
			}

			Shaded = 0;

			if (auto* transform = registry.valid(LineSheet) ? registry.try_get<Engine::Transform>(LineSheet) : nullptr)
			{
				transform->SetPosition({ 0.0f, lies ? SweptLineHigh : LineHigh, 0.0f });
			}
		}

		// Windows and signs, which by day are only glass and paint.
		if (std::abs(now.Night - Night) > 0.01f)
		{
			Night = now.Night;

			for (const char* key : { "Facade", "SignA", "SignB", "SignC" })
			{
				Change(Own(key),
					[&](Look& m)
					{
						for (float& c : m.Emissive)
						{
							c *= glm::mix(key[0] == 'S' ? 0.55f : 0.02f, 1.0f, Night);
						}
					});
			}
		}

		if (now.Sun != Sunlit)
		{
			Sunlit = now.Sun;
			Shaded = 0;
		}

		Shade(scene);
	}

	// The floodlights' shadow maps are drawn whole every frame. After dark only what stands on the
	// pitch goes into them: a heap of cars behind the lamps darkens nothing. And the flat sheet of sea
	// is MatchLook's to show or hide.
	void Stadium::State::Shade(Engine::Scene& scene)
	{
		auto& registry = scene.GetRegistry();
		const auto models = registry.view<Engine::ModelShape, Engine::ModelShapeParts>();
		std::size_t count = 0;

		for (const auto [entity, shape, parts] : models.each())
		{
			count += parts.Entities.size();
		}

		// Parts come as their files are read, and again when somebody edits them.
		if (count == Shaded)
		{
			return;
		}

		Shaded = count;
		const std::uint32_t sea = static_cast<StadiumId>(Ground) == StadiumId::Docks ? Content->GetMaterial(Own("Sea")) : 0;
		auto& sheets = GroundDressing().Sea;
		sheets.clear();
		const std::uint32_t snow = Content->GetMaterial(Own("SnowTops"));

		for (const auto [entity, shape, parts] : models.each())
		{
			const bool ground = IsOfGround(registry, entity);

			for (const entt::entity part : parts.Entities)
			{
				const auto* renderer = registry.valid(part) ? registry.try_get<Engine::MeshRenderer>(part) : nullptr;

				if (!renderer || !ground)
				{
					continue;
				}

				if (sea != 0 && !renderer->Parts.empty() && renderer->Parts.front().MaterialSet == sea)
				{
					sheets.push_back(part);
				}

				if (!renderer->Parts.empty() && renderer->Parts.front().MaterialSet == snow)
				{
					SetFlags(registry, part, Snow > 0.004f ? Flags::Visible | Flags::Static : Flags::None);
				}
				else if (shape.CastShadows)
				{
					registry.patch<Engine::MeshRenderer>(part,
						[&](Engine::MeshRenderer& shaded)
						{
							shaded.Flags = With(shaded.Flags, Flags::CastShadows, Sunlit);
							shaded.LodBias = Sunlit ? WholeShadow : 0.0f;
						});
				}
			}
		}
	}

	void Stadium::State::MoveParts(Engine::Scene& scene, float excitement)
	{
		auto& registry = scene.GetRegistry();
		const GroundMoment moment{ Time, excitement, Ball };

		for (const auto [entity, mover, transform] : registry.view<GroundMover, Engine::Transform>().each())
		{
			GroundRest& rest = registry.get_or_emplace<GroundRest>(entity);
			const GroundPose now{ transform.GetPosition(), transform.GetRotation(), transform.GetScale() };

			if (now.At != rest.Left.At || now.Turn != rest.Left.Turn || now.Scale != rest.Left.Scale)
			{
				rest.Pose = now;
			}

			const GroundPose pose = MovePart(mover, rest.Pose, moment);
			transform.SetPosition(pose.At);
			transform.SetRotation(pose.Turn);
			transform.SetScale(pose.Scale);
			rest.Left = { transform.GetPosition(), transform.GetRotation(), transform.GetScale() };
		}

		for (const auto& [entity, rest] : CornerFlags)
		{
			if (auto* transform = registry.valid(entity) ? registry.try_get<Engine::Transform>(entity) : nullptr)
			{
				transform->SetRotation(MovePart({ GroundMotion::CornerFlag }, rest, moment).Turn);
			}
		}
	}

	void Stadium::State::Flicker(Engine::Scene& scene)
	{
		auto& registry = scene.GetRegistry();
		const Dressing& dressing = GroundDressing();

		for (const auto [entity, lamp, light, transform] : registry.view<GroundLamp, Engine::Light, Engine::Transform>().each())
		{
			GroundRest& rest = registry.get_or_emplace<GroundRest>(entity);

			if (light.Intensity != rest.LeftIntensity)
			{
				rest.Intensity = light.Intensity;
				// The way it stands gives each a moment of its own.
				rest.Pose.At = transform.GetPosition();
			}

			const float phase = glm::fract(rest.Pose.At.x * 0.37f + rest.Pose.At.z * 0.71f);
			const float t = Time + phase * 37.0f;
			float level = lamp.NightOnly ? dressing.Night : 1.0f;

			if (lamp.Screen)
			{
				level = std::min(dressing.Screens, 2.0f) * (0.86f + 0.14f * std::sin(t * 2.3f) * std::sin(t * 0.9f));
			}

			if (lamp.Flicker >= 1.0f)
			{
				// An arc: struck for a second or so, then dark.
				const bool on = glm::fract(t / 5.7f) < 0.3f;
				level *= on ? 0.35f + 0.65f * Hash(static_cast<int>(t * 38.0f), 3, 7u) : 0.0f;
			}
			else if (lamp.Flicker > 0.0f)
			{
				level *= 1.0f + lamp.Flicker * 1.6f * (Fbm(t * 6.0f, phase * 50.0f, 3, 11u) - 0.5f);
			}

			light.Intensity = rest.LeftIntensity = rest.Intensity * level;
			light.Enabled = light.Intensity > 0.01f;

			if (lamp.Club >= 0)
			{
				light.Color = glm::mix(ColoursOf(Teams[static_cast<std::size_t>(std::min(lamp.Club, 1))]).Accent, glm::vec3(1.0f), 0.35f);
			}
		}
	}

	void Stadium::State::Smoke(Engine::Scene& scene, int cheeringTeam)
	{
		auto& registry = scene.GetRegistry();
		std::vector<entt::entity> changed;

		for (const auto [entity, fume] : registry.view<GroundFume>().each())
		{
			const auto* smoke = registry.try_get<GroundSmoke>(entity);

			if (!smoke || !(smoke->Made == fume))
			{
				changed.push_back(entity);
			}
			else if (auto* emitter = fume.Side >= 0 ? registry.try_get<Engine::ParticleEmitter>(entity) : nullptr)
			{
				emitter->Emitting = fume.Side == cheeringTeam;
			}
		}

		for (const entt::entity entity : changed)
		{
			GroundFume fume = registry.get<GroundFume>(entity);
			registry.emplace_or_replace<GroundSmoke>(entity, fume);
			const glm::vec3 at = registry.get<Engine::Transform>(entity).GetWorldPosition(registry);

			if (fume.Side >= 0)
			{
				// Paper comes down in both of a side's colours: one nearer the middle, one further out.
				const Colours& wear = Wear[static_cast<std::size_t>(std::min(fume.Side, 1))];
				fume.Color = fume.Kind == GroundFumeKind::Confetti && std::abs(at.x) > P.HalfLength * 0.5f ? wear.Accent : wear.Main;
			}

			Engine::ParticleEmitter emitter;
			emitter.Desc = Particles(fume, at, Engine::GameGraphics::EffectsLevel());
			emitter.Emitting = fume.Side < 0;
			registry.remove<Engine::ParticleEmitter>(entity);
			scene.AddComponent<Engine::ParticleEmitter>(entity, emitter);
		}
	}

	void Stadium::State::Wave(Engine::Scene& scene, float excitement, int cheeringTeam)
	{
		auto& registry = scene.GetRegistry();

		for (Waving& w : Banners)
		{
			const bool glad = cheeringTeam == w.Side;
			const float speed = glad ? 1.9f : 0.75f + 0.7f * excitement;
			const float t = Time * speed + w.Phase * 9.0f;
			const glm::quat turn = glm::angleAxis(0.5f * std::sin(t * 0.8f) + (w.Side ? glm::pi<float>() : 0.0f), glm::vec3(0, 1, 0)) * glm::angleAxis((glad ? 0.42f : 0.24f) * std::sin(t * 1.5f), glm::vec3(0, 0, 1)) * glm::angleAxis(0.12f * std::sin(t * 1.1f + 1.0f), glm::vec3(1, 0, 0));

			for (const entt::entity e : { w.Cloth, w.Pole })
			{
				if (auto* transform = registry.valid(e) ? registry.try_get<Engine::Transform>(e) : nullptr)
				{
					transform->SetPosition(w.At + glm::vec3(0, 0.45f, 0));
					transform->SetRotation(turn);
				}
			}

			if (const int frame = static_cast<int>(Time * (glad ? 19.0f : 13.0f) + w.Phase * FlagFrames) % FlagFrames; frame != w.Frame && registry.valid(w.Cloth))
			{
				w.Frame = frame;
				registry.patch<Engine::MeshRenderer>(w.Cloth, [&](Engine::MeshRenderer& renderer) { renderer.Parts.front().Mesh = FlagMeshes[static_cast<std::size_t>(frame)]; });
			}
		}
	}

	// From beyond an end its fence would stand between the camera and the pitch.
	void Stadium::State::HideEnds(Engine::Scene& scene, const glm::vec3& eye)
	{
		for (std::size_t end = 0; end < Ends.size(); ++end)
		{
			const float past = (end == 0 ? -eye.x : eye.x) - P.HalfLength;
			const bool shown = past < (EndShown[end] ? -0.2f : -0.8f);

			if (shown == EndShown[end])
			{
				continue;
			}

			EndShown[end] = shown;

			for (const entt::entity e : Ends[end])
			{
				SetFlags(scene.GetRegistry(), e, With(scene.GetRegistry().get<Engine::MeshRenderer>(e).Flags, Flags::Visible, shown));
			}
		}
	}

	void Stadium::Update(Engine::Scene& scene, const MatchSnapshot& snapshot, float dt, float excitement, int cheeringTeam)
	{
		State& s = *state;

		if (!s.Complete || !s.Content || s.Entities.empty())
		{
			return;
		}

		s.Time += dt;
		s.Ball = snapshot.Ball.Position;
		excitement = std::clamp(excitement, 0.0f, 1.0f);
		s.Dress(scene);
		s.AimViews(scene, dt);

		// While it is edited everything stays where it is put.
		if (!s.Edited || dt > 0.0f)
		{
			s.MoveParts(scene, excitement);
		}

		s.Flicker(scene);
		s.Smoke(scene, cheeringTeam);
		s.Wave(scene, excitement, cheeringTeam);

		if (const auto* cameras = scene.GetCameraSystem())
		{
			const glm::vec3 eye = cameras->GetCamera().GetPosition();
			s.People.Look(eye, cameras->GetCamera().GetFieldOfView());
			s.HideEnds(scene, eye);
		}

		if (s.Edited)
		{
			s.Gather(scene);
			s.People.Spawn(scene, s.Content->GetKit(FansFile), s.FanLooks, 400);
		}

		s.People.Update(scene, dt, excitement, cheeringTeam);
	}

	void Stadium::Destroy(Engine::Scene& scene)
	{
		State& s = *state;
		s.People.Destroy(scene);

		for (const entt::entity e : s.Entities)
		{
			if (scene.GetRegistry().valid(e))
			{
				scene.DestroyEntity(e);
			}
		}

		s.Scenery.Stop();
		auto* render = scene.GetRenderServices();

		if (render && render->Meshes && render->Materials)
		{
			for (const std::string& sheet : s.Sheets)
			{
				render->Meshes->Unregister(sheet);
			}

			std::sort(s.Looks.begin(), s.Looks.end());
			s.Looks.erase(std::unique(s.Looks.begin(), s.Looks.end()), s.Looks.end());

			for (const std::uint32_t look : s.Looks)
			{
				render->Materials->Release(look);
			}

			for (int k = 0; k < StadiumViews; ++k)
			{
				if (s.Views[static_cast<std::size_t>(k)].Handle.IsValid())
				{
					s.Change(s.Own("Screen" + std::to_string(k)), [](Look&) {}); // The test card again.
				}
			}
		}

		if (Engine::LiveViews* views = Engine::GetLiveViews(render))
		{
			for (const State::ViewCamera& view : s.Views)
			{
				if (view.Handle.IsValid())
				{
					views->Destroy(view.Handle);
				}
			}
		}

		GroundDressing().Sea.clear();
		state = std::make_unique<State>();
	}

	int Stadium::GetFanCount() const { return state->People.GetFanCount(); }

	void Stadium::SetViewCamera(int view, const glm::vec3& position, const glm::vec3& target, float fov, bool cut)
	{
		if (view < 0 || view >= StadiumViews)
		{
			return;
		}

		State::ViewCamera& v = state->Views[static_cast<std::size_t>(view)];
		v.Cut = v.Cut || cut || !v.Held;
		v.Held = true;
		v.Position = position;
		v.Target = target;
		v.Fov = fov;
	}

	void Stadium::ReleaseViewCamera(int view)
	{
		if (view >= 0 && view < StadiumViews && state->Views[static_cast<std::size_t>(view)].Held)
		{
			state->Views[static_cast<std::size_t>(view)].Held = false;
			state->Views[static_cast<std::size_t>(view)].Cut = true;
		}
	}

	glm::vec3 Stadium::ClampCamera(const glm::vec3& position) const { return ClampCamera(state->P, position, state->Started ? Ceiling(state->Ground) : 25.0f); }

	glm::vec3 Stadium::ClampCamera(const Pitch& pitch, const glm::vec3& position, float ceiling)
	{
		glm::vec3 p = position;
		p.x = std::clamp(p.x, -(pitch.HalfLength + CameraSide), pitch.HalfLength + CameraSide);
		p.z = std::clamp(p.z, -(pitch.HalfWidth + FarClear - 1.5f), pitch.HalfWidth + CameraBack);
		// Over the boards once past the lines, over the heads of the front rows further back.
		const float out = std::max(std::abs(p.x) - pitch.HalfLength, std::abs(p.z) - pitch.HalfWidth);
		float low = out > -0.6f ? pitch.WallHeight + 0.35f : 0.25f;
		low = std::max(low, p.z > pitch.HalfWidth ? NearLimit(pitch, p.z) + 0.5f : 0.0f);
		p.y = std::clamp(p.y, low, std::max(ceiling, low));

		// Inside the netting where there is some: it hangs from the far side and the ends.
		if (pitch.Walls && p.y < pitch.RoofHeight + 0.5f)
		{
			p.x = p.z < pitch.HalfWidth - pitch.CornerRadius ? std::clamp(p.x, -pitch.HalfLength + 0.4f, pitch.HalfLength - 0.4f) : p.x;
			p.z = std::max(p.z, -pitch.HalfWidth + 0.4f);
		}

		return p;
	}

} // namespace SuperStrikers

#include "Art/StrikersNetLab.h"

#include "Engine/Components/Light.h"
#include "Engine/Components/SkinnedMeshRenderer.h"
#include "Engine/Components/Transform.h"
#include "Engine/Components/UiCanvas.h"
#include "Engine/Input/InputSystem.h"
#include "Engine/Runtime/UiRuntime.h"
#include "Engine/Systems/Camera/CameraSystem.h"
#include "Engine/Systems/Camera/FlyCameraController.h"
#include "Engine/Systems/Renderer/Runtime/FrameRenderer.h"
#include "Engine/Systems/Renderer/Runtime/MaterialLibrary.h"
#include "Engine/Systems/Renderer/Runtime/MeshLibrary.h"
#include "Engine/Systems/Renderer/Runtime/RenderServices.h"
#include "Engine/Systems/Scene/RenderExtraction/Runtime/SceneRenderBridge.h"
#include "Engine/Systems/UI/UiWidgets.h"
#include "Engine/Runtime/Spawning.h"

#include <array>
#include <cmath>
#include <string>

namespace SuperStrikers
{

	namespace
	{

		// Turns what it is on, degrees a second about an axis: something moving behind the net.
		class Turning : public Engine::Behavior
		{

		  public:

			Turning(Engine::Scene* scene, entt::entity owner, const glm::vec3& axis, float speed) : Behavior(scene, owner), axis(glm::normalize(axis)), speed(speed) {}

			void Update(double dt) override
			{
				if (auto* transform = GetTransform())
				{
					transform->SetRotation(glm::normalize(glm::angleAxis(glm::radians(speed) * static_cast<float>(dt), axis) * transform->GetRotation()));
				}
			}

		  private:

			glm::vec3 axis;
			float speed;

		};

		constexpr auto Flags = Swim::Render::RenderObjectFlags::Default;

		glm::quat Along(const glm::vec3& a, const glm::vec3& b)
		{
			const glm::vec3 way = glm::normalize(b - a);
			const float d = std::clamp(way.y, -1.0f, 1.0f);
			const glm::vec3 axis = glm::cross(glm::vec3(0, 1, 0), way);
			return glm::length(axis) > 1.0e-4f ? glm::angleAxis(std::acos(d), glm::normalize(axis)) : glm::quat(1, 0, 0, 0);
		}

	} // namespace

	int StrikersNetLab::Init()
	{
		const bool first = look.Enter(*this);
		auto* render = GetRenderServices();
		auto* cameras = GetCameraSystem();

		pitch = MakePitch(MatchRules{});
		pitch.HalfLength = 7.0f; // Both goals in one picture; the goals are the match's.
		snapshot = MatchSnapshot{};
		snapshot.Wind = { 1.2f, 0.0f, 0.8f };
		time = nextShot = 0.0f;
		shot = 0;

		if (first && cameras)
		{
			cameras->GetCamera().LookAt({ 0.0f, 5.5f, 13.0f }, { 0.0f, 1.0f, -1.5f });
			cameras->RequestCameraCut();
		}

		const entt::entity sun = CreateEntity("Sun");
		AddComponent<Engine::Transform>(
			sun, Engine::Transform({ 0.0f, 20.0f, 0.0f }, glm::vec3(1.0f), glm::quat(glm::radians(glm::vec3(-48.0f, 35.0f, 0.0f)))));
		Engine::Light light;
		light.Kind = Engine::LightKind::Directional;
		light.Color = { 1.0f, 0.95f, 0.87f };
		light.Intensity = 6.0f;
		light.CastShadows = true;
		AddComponent<Engine::Light>(sun, light);

		const entt::entity rig = CreateEntity("Camera rig");
		AddComponent<Engine::Transform>(rig, Engine::Transform());
		EmplaceBehavior<Engine::FlyCameraController>(rig)->SetInputGate(
			[this]
			{
				const auto* services = GetRenderServices();
				return services && services->Ui && services->Ui->IsCapturingInput();
			});

		if (render && render->HasRenderer())
		{
			auto& materials = *render->Materials;
			const auto cube = render->Meshes->Get(Engine::BuiltinMesh::Cube);
			const auto sphere = render->Meshes->Get(Engine::BuiltinMesh::Sphere);
			const auto flat = glm::quat(1, 0, 0, 0);
			Engine::SpawnMesh(*this, { "Ground", cube, Engine::NamedMaterial(materials, "Net lab ground", Engine::SrgbColor(62, 104, 52), 0.0f, 0.9f), { 0.0f, -0.1f, 0.0f },
								 { 40.0f, 0.2f, 30.0f }, flat, Flags, {} });
			const auto white = Engine::NamedMaterial(materials, "Net lab frame", Engine::SrgbColor(235, 236, 238), 0.0f, 0.3f);
			BuildFrame(1.0f, white);
			BuildFrame(-1.0f, white);
			ball = Engine::SpawnMesh(*this, { "Ball", sphere, Engine::NamedMaterial(materials, "Net lab ball", Engine::SrgbColor(245, 150, 40), 0.0f, 0.4f), glm::vec3(0.0f),
										glm::vec3(snapshot.Ball.Radius * 2.0f), flat, Flags, {} });
			man = Engine::SpawnMesh(*this, { "Man", render->Meshes->Get(Engine::BuiltinMesh::Capsule), Engine::NamedMaterial(materials, "Net lab man", Engine::SrgbColor(40, 80, 200), 0.0f, 0.6f),
									   glm::vec3(0.0f), { 1.08f, 1.8f, 1.08f }, flat, Flags, {} });
			const auto torus = Engine::SpawnMesh(*this, { "Torus", render->Meshes->Get(Engine::BuiltinMesh::Torus),
													Engine::NamedMaterial(materials, "Net lab copper", Engine::SrgbColor(240, 140, 90), 1.0f, 0.25f), { 0.0f, 1.3f, -2.6f },
													glm::vec3(1.6f), flat, Flags, {} });
			EmplaceBehavior<Turning>(torus, glm::vec3(0.3f, 1.0f, 0.2f), 60.0f);
			Engine::SpawnMesh(*this, { "Lamp", sphere, Engine::NamedMaterial(materials, "Net lab lamp", Engine::SrgbColor(255, 120, 60), 0.0f, 0.5f, glm::vec3(8.0f, 2.4f, 0.8f)),
								 { -3.0f, 0.4f, -2.8f }, glm::vec3(0.5f), flat, Flags, {} });
			BuildScreens();
			BuildFlag();
		}

		nets.Spawn(*this, pitch);
		return 0;
	}

	void StrikersNetLab::BuildFrame(float side, std::uint32_t material)
	{
		const auto cylinder = GetRenderServices()->Meshes->Get(Engine::BuiltinMesh::Cylinder);
		const auto pipe = [&](const glm::vec3& a, const glm::vec3& b, float radius)
		{
			Engine::SpawnMesh(*this, { "Goal frame", cylinder, material, 0.5f * (a + b), { radius * 2.0f, glm::length(b - a), radius * 2.0f }, Along(a, b), Flags, {} });
		};
		const float x = side * pitch.HalfLength;
		const float h = pitch.GoalHeight;
		const float thin = GoalNets::StayRadius;
		const float top = x + side * GoalNets::RoofDepth(pitch);
		const float back = x + side * pitch.GoalDepth;
		const float w = pitch.GoalHalfWidth;
		pipe({ x, h, -w - pitch.PostRadius }, { x, h, w + pitch.PostRadius }, pitch.PostRadius);
		pipe({ back, thin, -w }, { back, thin, w }, thin);
		pipe({ top, h, -w }, { top, h, w }, thin * 0.8f);

		for (const float z : { -w, w })
		{
			pipe({ x, 0.0f, z }, { x, h, z }, pitch.PostRadius);
			pipe({ x, h, z }, { top, h, z }, thin);
			pipe({ top, h, z }, { back, thin, z }, thin);
			pipe({ x, thin, z }, { back, thin, z }, thin);
		}
	}

	void StrikersNetLab::BuildScreens()
	{
		auto* render = GetRenderServices();
		auto* live = Engine::GetLiveViews(render);

		if (!live)
		{
			return;
		}

		// One upright quad facing +z, its picture the right way round.
		Engine::ProceduralMeshes::MeshData quad;
		quad.AddVertex({ -0.5f, 0.5f, 0.0f }, { 0, 0, 1 }, { 0, 0 });
		quad.AddVertex({ -0.5f, -0.5f, 0.0f }, { 0, 0, 1 }, { 0, 1 });
		quad.AddVertex({ 0.5f, -0.5f, 0.0f }, { 0, 0, 1 }, { 1, 1 });
		quad.AddVertex({ 0.5f, 0.5f, 0.0f }, { 0, 0, 1 }, { 1, 0 });
		quad.AddQuad(0, 1, 2, 3);
		Engine::ProceduralMeshes::GenerateTangents(quad);
		const auto mesh = render->Meshes->Register("NetLabScreen", quad);
		const auto cube = render->Meshes->Get(Engine::BuiltinMesh::Cube);
		const auto casing = Engine::NamedMaterial(*render->Materials, "Net lab casing", Engine::SrgbColor(28, 29, 32), 0.2f, 0.6f);

		for (int i = 0; i < 2; ++i)
		{
			Engine::LiveViewDesc view;
			view.Name = i == 0 ? "Behind the goal" : "On the ball";
			view.Width = 1280;
			view.Height = 720;
			views.push_back(live->Create(view));

			Engine::MaterialDesc screen;
			screen.Name = i == 0 ? "Net lab screen 0" : "Net lab screen 1";
			screen.BaseColor = { 0.0f, 0.0f, 0.0f, 1.0f };
			screen.Emissive = { 4.0f, 4.0f, 4.0f };
			screen.Unlit = true;
			screen.EmissiveView = views.back();
			screenMaterials.push_back(render->Materials->Create(screen));
			const glm::vec3 at{ i == 0 ? -3.9f : 3.9f, 3.4f, -7.0f };
			Engine::SpawnMesh(*this, { "Screen", mesh, screenMaterials.back(), at, { 6.4f, 3.6f, 1.0f }, glm::quat(1, 0, 0, 0), Flags, {} });
			Engine::SpawnMesh(*this, { "Casing", cube, casing, at - glm::vec3(0.0f, 0.0f, 0.16f), { 6.7f, 3.9f, 0.3f }, glm::quat(1, 0, 0, 0), Flags, {} });
		}

		if (!render->Ui)
		{
			return;
		}

		using namespace Swim::UI;
		document = render->Ui->CreateDocument();
		UiStyle style;
		style.Absolute = true;
		style.Offset = { 24, 24 };
		style.Width = UiLength::Pixels(384);
		style.Height = UiLength::Pixels(216);
		corner = CreateStyledNode(*document, document->GetRoot(), style);
		Engine::UiCanvas canvas;
		canvas.Document = document;
		canvas.Interactive = false;
		AddComponent<Engine::UiCanvas>(CreateEntity("Corner picture"), canvas);
	}

	void StrikersNetLab::BuildFlag()
	{
		auto* render = GetRenderServices();

		if (!render->Bridge)
		{
			return;
		}

		constexpr int Columns = 19;
		constexpr int Rows = 13;
		auto desc = Engine::ClothSheet::MakeGrid(Columns, Rows, [](int column, int row) { return glm::vec3(0.1f * float(column), -0.1f * float(row), 0.0f); });
		desc.InverseMasses.assign(desc.Points.size(), 1.0f / desc.ParticleMass);

		for (int row = 0; row < Rows; ++row)
		{
			desc.InverseMasses[std::size_t(row * Columns)] = 0.0f;
		}

		flag = Engine::ClothSheet(std::move(desc));
		flag.Settings.AirDrag = 6.0f;
		flagPose = Engine::ClothPose(flag);
		render->Bridge->RegisterSkinnedMesh("NetLabFlag", Engine::ClothMesh::MakeSurface(flag, Columns, Rows));
		Engine::MaterialDesc red;
		red.Name = "Net lab flag";
		const glm::vec3 color = Engine::SrgbColor(200, 40, 40);
		red.BaseColor = { color.x, color.y, color.z, 1.0f };
		red.Roughness = 0.8f;
		red.DoubleSided = true;
		flagEntity = CreateEntity("Flag");
		const glm::vec3 at{ -1.0f, 4.0f, -4.5f };
		AddComponent<Engine::Transform>(flagEntity, Engine::Transform(at, glm::vec3(1.0f)));
		Engine::SkinnedMeshRenderer skin;
		skin.Mesh = "NetLabFlag";
		skin.MaterialSet = render->Materials->GetOrCreate(red);
		flagPose.Compute(flag, skin.Palette);
		AddComponent<Engine::SkinnedMeshRenderer>(flagEntity, std::move(skin));
		Engine::SpawnMesh(*this, { "Pole", render->Meshes->Get(Engine::BuiltinMesh::Cylinder), Engine::NamedMaterial(*render->Materials, "Net lab frame", Engine::SrgbColor(235, 236, 238), 0.0f, 0.3f),
							 { at.x - 0.03f, 2.05f, at.z }, { 0.05f, 4.1f, 0.05f }, glm::quat(1, 0, 0, 0), Flags, {} });
	}

	void StrikersNetLab::MoveBall(float dt)
	{
		auto& view = snapshot.Ball;

		if (time >= nextShot)
		{
			// Low, high into the corner, into the side, a lob.
			struct Shot
			{
				glm::vec3 Target;
				float Speed;
			};

			constexpr std::array<Shot, 4> Shots{ { { { 0.0f, 0.9f, 0.5f }, 26.0f }, { { 0.0f, 1.75f, 1.5f }, 35.0f }, { { 0.0f, 0.5f, 1.8f }, 30.0f },
				{ { 0.0f, 1.3f, -0.3f }, 14.0f } } };
			const auto& next = Shots[std::size_t(shot) % Shots.size()];
			const float side = (shot / 4) % 2 == 0 ? 1.0f : -1.0f;
			view.Position = { side * (pitch.HalfLength - 6.0f), 0.3f, 0.4f };
			const glm::vec3 target = next.Target + glm::vec3(side * (pitch.HalfLength + pitch.GoalDepth), 0.0f, 0.0f);
			const float flight = glm::length(target - view.Position) / next.Speed;
			view.Velocity = (target - view.Position) / flight + glm::vec3(0.0f, 9.81f * 0.5f * flight, 0.0f);
			nextShot += 2.0f;
			++shot;
		}

		// As the match's own ball: a box round the goal stops it, softly.
		const float r = view.Radius;
		view.Velocity.y -= 9.81f * dt;
		view.Position += view.Velocity * dt;

		if (view.Position.y < r)
		{
			view.Position.y = r;
			view.Velocity.y = view.Velocity.y < -0.5f ? -view.Velocity.y * 0.5f : 0.0f;
			view.Velocity.x *= 1.0f - 1.2f * dt;
			view.Velocity.z *= 1.0f - 1.2f * dt;
		}

		const float side = view.Position.x > 0.0f ? 1.0f : -1.0f;

		if (const float over = view.Position.x * side - (pitch.HalfLength + pitch.GoalDepth - r); over > 0.0f)
		{
			view.Position.x -= side * over;
			view.Velocity *= glm::vec3(-0.12f, 0.45f, 0.45f);
		}

		if (view.Position.x * side > pitch.HalfLength && std::abs(view.Position.z) > pitch.GoalHalfWidth - r)
		{
			view.Position.z = std::copysign(pitch.GoalHalfWidth - r, view.Position.z);
			view.Velocity *= glm::vec3(0.45f, 0.45f, -0.12f);
		}
	}

	void StrikersNetLab::Update(double delta)
	{
		Engine::Scene::Update(delta);
		const float dt = std::min(static_cast<float>(delta), 0.1f);
		time += dt;
		auto* render = GetRenderServices();
		const auto* input = GetInputSystem();

		if (input && render && render->Settings && input->IsKeyTriggered(Swim::Platform::KeyCode::P))
		{
			auto& tier = render->Settings->Lighting;
			tier = tier == Swim::Render::LightingTier::PathTraced ? Swim::Render::LightingTier::Raster : Swim::Render::LightingTier::PathTraced;
		}

		const int before = shot;
		MoveBall(dt);

		// A man walks into the back of the -x goal's net and out again.
		auto& walker = snapshot.Players[1];
		const float walk = 0.5f - 0.5f * std::cos(time * 1.6f);
		walker.Active = true;
		walker.Position = { -(pitch.HalfLength + 0.1f + 1.25f * walk), 0.0f, 0.9f };
		nets.Update(*this, snapshot, dt, false);

		auto& registry = GetRegistry();

		if (auto* transform = registry.valid(ball) ? registry.try_get<Engine::Transform>(ball) : nullptr)
		{
			transform->SetPosition(snapshot.Ball.Position);
		}

		if (auto* transform = registry.valid(man) ? registry.try_get<Engine::Transform>(man) : nullptr)
		{
			transform->SetPosition(walker.Position + glm::vec3(0.0f, 0.9f, 0.0f));
		}

		if (auto* skin = registry.valid(flagEntity) ? registry.try_get<Engine::SkinnedMeshRenderer>(flagEntity) : nullptr)
		{
			flag.Wind = [t = time](const glm::vec3& p) { return glm::vec3(5.0f, 0.4f, 2.2f * std::sin(t * 5.0f - p.x * 3.4f + p.y)); };

			if (flag.Update(dt))
			{
				flagPose.Compute(flag, skin->Palette);
				++skin->PoseRevision;
			}
		}

		auto* live = Engine::GetLiveViews(render);

		if (!live || views.size() < 2)
		{
			return;
		}

		Engine::LiveViewCamera behind;
		behind.Position = { pitch.HalfLength + 4.2f, 1.7f, 1.6f };
		behind.LookAt({ 0.0f, 1.0f, -1.0f });
		live->SetCamera(views[0], behind);
		Engine::LiveViewCamera chase;
		const glm::vec3 at = snapshot.Ball.Position;
		chase.Position = { at.x * 0.5f, 2.4f, 6.5f };
		chase.LookAt({ at.x, at.y, at.z });
		chase.VerticalFov = 0.6f;
		live->SetCamera(views[1], chase, shot != before);

		if (document && !cornerShown)
		{
			if (const auto picture = live->GetImage(views[0]); picture.Ready)
			{
				Swim::UI::UiImage image;
				image.Texture = picture.Texture;
				image.Sampler = picture.Sampler;
				image.Size = { 384, 216 };
				document->SetImage(corner, image);
				cornerShown = true;
			}
		}
	}

	int StrikersNetLab::Exit()
	{
		nets.Destroy(*this);
		auto* render = GetRenderServices();

		if (render && render->HasRenderer())
		{
			for (const auto material : screenMaterials)
			{
				render->Materials->Release(material);
			}

			if (auto* live = Engine::GetLiveViews(render))
			{
				for (const auto view : views)
				{
					live->Destroy(view);
				}
			}
		}

		screenMaterials.clear();
		views.clear();
		document.reset();
		cornerShown = false;
		ball = man = flagEntity = entt::null;

		look.Leave(*this);
		return 0;
	}

} // namespace SuperStrikers

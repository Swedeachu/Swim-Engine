#include "Game/Scenes/MainMenu.h"

#include "Game/Racing/RaceAudio.h"

#include "Engine/Components/Light.h"
#include "Engine/Components/ParticleEmitter.h"
#include "Engine/Components/Transform.h"
#include "Engine/Components/UiCanvas.h"
#include "Engine/Runtime/UiRuntime.h"
#include "Engine/Systems/Camera/CameraSystem.h"
#include "Engine/Systems/Renderer/Runtime/ProceduralMeshes.h"
#include "Engine/Systems/Renderer/Runtime/RenderServices.h"
#include "Engine/Systems/UI/UiWidgets.h"
#include "Game/DemoMenu.h"
#include "Game/SandboxContent.h"

#include <cmath>
#include <string>

namespace Game
{

	namespace
	{

		constexpr Engine::SceneAudio::Group Groups[] = {
			{ "select", "select.wav", 0.8f, 0.02f, 2 },
		};

	} // namespace

	int MainMenu::Init()
	{
		ApplyVolume(*this);
		Racing::Music().Stop(); // Back from the racer.
		sounds.Start(GetAudio(), "Menu", Groups);
		sounds.AddLoop("ambience_loop", Engine::AudioBus::Music, 0.5f);
		sounds.AddLoop("air_loop", Engine::AudioBus::Ambient, 0.35f);
		time = 0.0f;
		const bool first = look.Enter(*this);

		if (auto* render = GetRenderServices(); first && render && render->Settings)
		{
			auto& settings = *render->Settings;
			settings.SkyBackground = false;
			settings.ClearColor = { 0.006f, 0.008f, 0.016f };
			settings.EnvironmentIntensity = 0.35f;
			settings.Post.Bloom.Intensity = 0.08f;
			settings.Post.Exposure.MinEv100 = 1.5f; // A dark frame: do not wash the rings out.
		}

		if (auto* cameras = GetCameraSystem())
		{
			cameras->GetCamera().LookAt({ 0.0f, 0.6f, 9.0f }, { 0.0f, 0.0f, 0.0f });
			cameras->RequestCameraCut();
		}

		BuildBackdrop();
		BuildMenu();
		return 0;
	}

	void MainMenu::BuildBackdrop()
	{
		rings.clear();
		const entt::entity lamp = CreateEntity("Key light");
		AddComponent<Engine::Transform>(lamp, Engine::Transform({ 4.0f, 5.0f, 6.0f }, glm::vec3(1.0f)));
		Engine::Light light;
		light.Intensity = 600.0f;
		light.Range = 25.0f;
		AddComponent<Engine::Light>(lamp, light);

		// Motes of light drifting through the rings.
		Engine::ParticleEmitter motes;
		motes.Desc.Capacity = 500;
		motes.Desc.Rate = 55.0f;
		motes.Desc.Shape = Swim::Render::ParticleShape::Box;
		motes.Desc.ShapeExtent = { 6.0f, 4.0f, 4.0f };
		motes.Desc.ConeAngle = 3.1415f;
		motes.Desc.SpeedMin = 0.02f;
		motes.Desc.SpeedMax = 0.18f;
		motes.Desc.Gravity = { 0.0f, 0.015f, 0.0f };
		motes.Desc.LifetimeMin = 5.0f;
		motes.Desc.LifetimeMax = 9.0f;
		motes.Desc.SizeMin = 0.012f;
		motes.Desc.SizeMax = 0.05f;
		motes.Desc.Material = Swim::Render::ParticleMaterial::Glow;
		motes.Desc.ColorOverLife.KeyCount = 3;
		motes.Desc.ColorOverLife.Times = { 0.0f, 0.4f, 1.0f, 1.0f };
		motes.Desc.ColorOverLife.Colors = { { { 0.2f, 0.8f, 1.6f, 0.0f }, { 0.35f, 1.1f, 2.0f, 1.0f }, { 0.6f, 0.4f, 1.6f, 0.0f },
			{ 0.6f, 0.4f, 1.6f, 0.0f } } };
		const entt::entity drift = CreateEntity("Motes");
		AddComponent<Engine::Transform>(drift, Engine::Transform({ 2.6f, 0.0f, 1.0f }, glm::vec3(1.0f)));
		AddComponent<Engine::ParticleEmitter>(drift, motes);
		auto* render = GetRenderServices();

		if (!render || !render->HasRenderer())
		{
			return;
		}

		auto torus = render->Meshes->Find("MenuRing");

		if (!torus.IsValid())
		{
			torus = render->Meshes->Register("MenuRing", Engine::ProceduralMeshes::MakeTorus(0.5f, 0.012f, 128, 16));
		}

		const std::uint32_t steel = Material(*render->Materials, "Menu steel", glm::vec3(0.5f, 0.55f, 0.65f), 1.0f, 0.22f);
		const std::uint32_t glow = Material(*render->Materials, "Menu glow", glm::vec3(0.02f), 0.0f, 0.5f, glm::vec3(0.4f, 2.4f, 5.0f));

		for (int i = 0; i < 5; ++i)
		{
			rings.push_back(SpawnMesh(*this,
				{ "Menu ring", torus, i % 2 == 0 ? steel : glow, glm::vec3(3.2f, 0.0f, 0.0f), glm::vec3(1.8f + 0.85f * float(i)) }));
		}
	}

	void MainMenu::BuildMenu()
	{
		auto* render = GetRenderServices();

		if (!render || !render->Ui)
		{
			return;
		}

		using namespace Swim::UI;
		auto& ui = *render->Ui;
		const auto document = ui.CreateDocument();
		UiStyle page;
		page.Width = page.Height = UiLength::Percent(1.0f);
		page.Padding = { 72, 64, 72, 64 };
		page.Gap = 14.0f;
		page.Justify = UiJustify::Center;
		page.Background = UiSrgbHex(0x05070d, 0.9f);
		page.BackgroundEnd = UiSrgbHex(0x05070d, 0.0f);
		page.Gradient = UiGradient::Horizontal;
		const auto root = CreateStyledNode(*document, document->GetRoot(), page);
		UiStyle muted;
		muted.TextColor = UiSrgbHex(0x9fb2cc);
		CreateLabel(*document, root, ui.GetBoldFonts(), "Swim Engine", 60.0f);
		CreateLabel(*document, root, ui.GetFonts(), "Choose a demo. In a demo, Escape pauses and leads back here.", 20.0f, muted);

		const auto entry = [&](const char* title, const char* description, const std::string& command)
		{
			UiStyle row;
			row.Gap = 4.0f;
			row.Padding = { 0, 12, 0, 0 };
			const auto node = CreateStyledNode(*document, root, row);
			const auto button = CreateButton(*document, node, std::string(title));
			document->OnClick(button,
				[this, command]
				{
					sounds.Play("select");
					DispatchCommand(command);
				});

			if (*description)
			{
				CreateLabel(*document, node, ui.GetFonts(), description, 16.0f, muted);
			}
		};
		entry("Sandbox", "Rendering, lighting, physics and UI playground", "load Sandbox");
		entry("Ocean & Explosions", "Waves, floating objects and click-to-spawn effects", "load WaterPlayground Ocean & Explosions");
		entry("Portal Lab", "A first-person chamber with linked rifts", "load PortalLab Portal Lab");
		entry("Endless Chambers", "Physics chambers without end: flings, gels, vents, streams, sentries and leaps over water", "load PortalEndless Endless Chambers");
		entry("Takedown Rush", "Arcade crash racing: takedowns, traffic, boost and ten tracks", "load RacingMenu Takedown Rush");
		entry("Quit", "", "quit");

		Engine::UiCanvas canvas;
		canvas.Document = document;
		AddComponent<Engine::UiCanvas>(CreateEntity("Menu"), canvas);
	}

	void MainMenu::Update(double dt)
	{
		time += static_cast<float>(dt);
		auto& registry = GetRegistry();

		if (auto* cameras = GetCameraSystem())
		{
			// Never quite still.
			const glm::vec3 eye(0.35f * std::sin(time * 0.21f), 0.6f + 0.2f * std::sin(time * 0.17f + 1.0f), 9.0f);
			cameras->GetCamera().LookAt(eye, glm::vec3(0.0f));
		}

		for (std::size_t i = 0; i < rings.size(); ++i)
		{
			const float speed = (i % 2 == 0 ? 0.22f : -0.31f) * (1.0f + 0.2f * float(i));
			registry.get<Engine::Transform>(rings[i])
				.SetRotation(glm::angleAxis(time * speed + float(i), glm::normalize(glm::vec3(1.0f, 0.35f * float(i), 0.4f))));
		}
	}

	int MainMenu::Exit()
	{
		sounds.Stop();
		rings.clear();
		look.Leave(*this);
		return 0;
	}

} // namespace Game

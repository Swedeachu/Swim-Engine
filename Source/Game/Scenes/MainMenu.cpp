#include "Game/Scenes/MainMenu.h"

#include "Game/Racing/PreparedTrack.h"
#include "Game/ManCat/ManCatScenes.h"
#include "Game/Racing/RaceAudio.h"
#include "Game/Racing/RaceCommands.h"
#include "Game/Racing/Showreel.h"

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
#include "Game/ScreenSwipe.h"
#include "Game/SandboxContent.h"

#include <cmath>
#include <cstdint>
#include <iterator>
#include <string>

namespace Game
{

	namespace
	{

		constexpr Engine::SceneAudio::Group Groups[] = {
			{ "select", "select.wav", 0.8f, 0.02f, 2 },
		};

		struct Demo
		{
			const char* Kind;
			const char* Title;
			const char* Description;
			const char* Command;
			std::uint32_t Accent;
		};

		constexpr Demo Demos[] = {
			{ "PLAYGROUND", "Sandbox", "Rendering, lighting, physics and UI playground", "load Sandbox", 0x5fb4ff },
			{ "EFFECTS", "Ocean & Explosions", "Waves, floating objects and click-to-spawn effects", "load WaterPlayground Ocean & Explosions", 0x3fd4c8 },
			{ "RENDERING", "Path Tracing Lab", "Real-time path tracing: bounced light, soft shadows, reflections and many lights",
				"load PathTracingLab Path Tracing Lab", 0xc28bff },
			{ "PUZZLE", "Portal Lab", "A first-person chamber with linked rifts", "load PortalLab Portal Lab", 0xff9a3c },
			{ "PUZZLE", "Endless Chambers", "Physics chambers without end: flings, gels, vents, streams, sentries and leaps over water",
				"load PortalEndless Endless Chambers", 0xffc24a },
			{ "RACING", "Takedown Rush", "Arcade crash racing: takedowns, traffic, boost and ten tracks", "load RacingMenu Takedown Rush", 0xff5a4a },
			{ "ACTION", "Man Cat", "Rooftop brawler in the rain: freeflow combat, gadgets, grapnel and gliding", "mancat menu", 0x3fd4ff },
		};

	} // namespace

	int MainMenu::Init()
	{
		ApplyVolume(*this);
		Racing::Music().Stop(); // Back from the racer.
		Racing::CourseLoader::Drop(GetRenderServices());
		sounds.Start(GetAudio(), "Menu", Groups);
		sounds.AddLoop("ambience_loop", Engine::AudioBus::Music, 0.5f);
		sounds.AddLoop("air_loop", Engine::AudioBus::Ambient, 0.35f);
		time = 0.0f;
		shownFor = 0;
		leaving = false;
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
		AddComponent<Engine::Transform>(drift, Engine::Transform({ 3.8f, 0.0f, 1.0f }, glm::vec3(1.0f)));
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
				{ "Menu ring", torus, i % 2 == 0 ? steel : glow, glm::vec3(4.6f, 0.0f, 0.0f), glm::vec3(1.8f + 0.85f * float(i)) }));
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

		menu = document;
		kinds.clear();
		pending = -1;

		// The demos as a grid of cards, two to a row: every one on screen at once, each with a
		// kind tag, its name and a line on what it shows. A card lights up under the pointer.
		constexpr std::size_t Columns = 2;
		UiStyle grid;
		grid.Gap = 14.0f;
		grid.Margin = { 0, 22, 0, 10 };
		const auto gridNode = CreateStyledNode(*document, root, grid);
		Swim::UI::UiNodeId row{};

		for (std::size_t i = 0; i < std::size(Demos); ++i)
		{
			const Demo& demo = Demos[i];

			if (i % Columns == 0)
			{
				UiStyle line;
				line.Flow = UiFlow::Row;
				line.Gap = 14.0f;
				row = CreateStyledNode(*document, gridNode, line);
			}

			UiStyle card;
			card.Width = UiLength::Pixels(430.0f);
			card.Height = UiLength::Pixels(118.0f);
			card.Padding = { 20, 14, 20, 14 };
			card.Gap = 4.0f;
			card.Background = UiSrgbHex(0x0c1220, 0.82f);
			card.CornerRadius = 6.0f;
			card.BorderWidth = 1.0f;
			card.BorderColor = UiSrgbHex(0x24324a);
			card.HitTest = true;
			card.Focusable = true;
			card.TransitionSeconds = 0.12f;
			const auto node = CreateStyledNode(*document, row, card);

			UiStateRule hover;
			hover.When = UiState::Hovered;
			hover.Visual.Background = UiSrgbHex(0x152038, 0.95f);
			hover.Visual.BorderColor = UiSrgbHex(demo.Accent);
			UiStateRule focus = hover;
			focus.When = UiState::Focused;
			UiStateRule press;
			press.When = UiState::Pressed;
			press.Visual.Background = UiSrgbHex(0x1d2c4c);
			press.Visual.BorderColor = UiSrgbHex(demo.Accent);
			document->SetStateRules(node, { hover, focus, press });

			UiStyle kind;
			kind.TextColor = UiSrgbHex(demo.Accent);
			kinds.push_back(CreateLabel(*document, node, ui.GetBoldFonts(), demo.Kind, 13.0f, kind));
			CreateLabel(*document, node, ui.GetBoldFonts(), demo.Title, 27.0f);
			UiStyle text = muted;
			text.Width = UiLength::Percent(1.0f);
			text.TextWrap = Swim::Text::TextWrap::Word;
			CreateLabel(*document, node, ui.GetFonts(), demo.Description, 15.0f, text);
			document->OnClick(node, [this, i] { Pick(i); });
		}

		const auto quit = CreateButton(*document, root, "Quit");
		document->OnClick(quit,
			[this]
			{
				sounds.Play("select");
				DispatchCommand("quit");
			});

		Engine::UiCanvas canvas;
		canvas.Document = document;
		AddComponent<Engine::UiCanvas>(CreateEntity("Menu"), canvas);
	}

	void MainMenu::Pick(std::size_t demo)
	{
		if (pending >= 0 || leaving)
		{
			return;
		}

		sounds.Play("select");
		pending = static_cast<int>(demo);
	}

	void MainMenu::Update(double dt)
	{
		ScreenSwipe::Update(*this, static_cast<float>(GetTime().RealDelta));

		if (++shownFor == 3)
		{
			ScreenSwipe::Prepare(*this);
			ScreenSwipe::Arrive(*this);
		}

		if (shownFor > 3 && pending < 0 && !leaving && Racing::TakeRaceStart())
		{
			for (int i = 0; i < static_cast<int>(std::size(Demos)); ++i)
			{
				pending = std::string(Demos[i].Command).starts_with("load Racing") ? i : pending;
			}
		}

		if (pending >= 0)
		{
			const Demo& demo = Demos[pending];
			const std::string command = demo.Command;
			const bool ready = command.starts_with("load Racing") ? Racing::Showreel::Warm(*this, Racing::CurrentSession().Track) : command.starts_with("mancat") ? ManCat::ManCatLoading::Warm(*this) : true;

			if (ready)
			{
				pending = -1;
				leaving = true;

				if (command.starts_with("load Racing"))
				{
					ScreenSwipe::Go(*this, command);
				}
				else
				{
					DispatchCommand(command);
				}
			}
			else if (auto* render = GetRenderServices(); menu && render && render->Ui)
			{
				const std::string text = "GETTING READY" + std::string(static_cast<std::size_t>(time * 3.0f) % 4u, '.');
				menu->SetText(kinds[static_cast<std::size_t>(pending)], render->Ui->GetBoldFonts(), text, 13.0f);
			}
		}

		// The racer's cars and roadsides are made while the menu is up (and while the start-up film
		// plays over it): its loading screens have to be there the moment they are asked for.
		if (shownFor > 30 && !leaving && Racing::Showreel::Warm(*this, Racing::CurrentSession().Track))
		{
			Racing::Showreel::WarmAll(*this);
		}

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
		menu.reset();
		kinds.clear();
		look.Leave(*this);
		return 0;
	}

} // namespace Game

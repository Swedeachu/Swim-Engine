#include "Game/Scenes/RacingPodium.h"

#include "Engine/Components/Light.h"
#include "Engine/Components/MeshRenderer.h"
#include "Engine/Components/Transform.h"
#include "Engine/Components/UiCanvas.h"
#include "Engine/Runtime/UiRuntime.h"
#include "Engine/Systems/Camera/CameraSystem.h"
#include "Engine/Systems/Renderer/Runtime/RenderServices.h"
#include "Engine/Systems/UI/UiWidgets.h"
#include "Game/DemoMenu.h"
#include "Game/Racing/RaceCommands.h"
#include "Game/Racing/Track.h"
#include "Game/Racing/RaceAudio.h"
#include "Game/Racing/RaceFonts.h"
#include "Game/Racing/RaceSounds.h"
#include "Game/Racing/RacingContent.h"

#include <glm/gtc/constants.hpp>

#include <algorithm>
#include <cmath>

namespace Game
{

	using namespace Racing;

	namespace
	{

		// Place 1 in the middle, 2 on its left, 3 on its right (as the camera faces them).
		constexpr std::array<float, 3> BlockX{ 0.0f, -6.2f, 6.2f };
		constexpr std::array<float, 3> BlockHeight{ 1.8f, 1.2f, 0.75f };

		void Block(Engine::Scene& scene, Engine::RenderServices& render, const glm::vec3& centre, const glm::vec3& size, std::uint32_t material)
		{
			const entt::entity entity = scene.CreateEntity("Podium block");
			scene.AddComponent<Engine::Transform>(entity, Engine::Transform(centre, size));
			Engine::MeshRenderer renderer;
			renderer.Parts.push_back({ GetCubeMesh(render), material });
			renderer.Flags = Swim::Render::RenderObjectFlags::Visible | Swim::Render::RenderObjectFlags::CastShadows;
			scene.AddComponent<Engine::MeshRenderer>(entity, std::move(renderer));
		}

		void Lamp(Engine::Scene& scene, const glm::vec3& position, const glm::vec3& color, float intensity, float range)
		{
			const entt::entity lamp = scene.CreateEntity("Podium lamp");
			scene.AddComponent<Engine::Transform>(lamp, Engine::Transform(position, glm::vec3(1.0f)));
			Engine::Light light;
			light.Color = { color.r, color.g, color.b };
			light.Intensity = intensity;
			light.Range = range;
			scene.AddComponent<Engine::Light>(lamp, light);
		}

	} // namespace

	int RacingPodium::Init()
	{
		ApplyVolume(*this);
		const bool first = look.Enter(*this);
		time = 0.0f;
		nextFirework = 0.8f;
		leaving = false;
		auto* render = GetRenderServices();

		if (first && render && render->Settings)
		{
			// A floodlit stadium at dusk.
			auto& settings = *render->Settings;
			settings.SkyBackground = true;
			settings.Sky.ZenithColor = { 0.02f, 0.025f, 0.06f };
			settings.Sky.HorizonColor = { 0.32f, 0.16f, 0.1f };
			settings.Sky.GroundColor = { 0.03f, 0.03f, 0.03f };
			settings.Sky.SunDirection = { 0.4f, 0.05f, -0.9f };
			settings.Sky.SunColor = { 1.0f, 0.5f, 0.25f };
			settings.EnvironmentIntensity = 1.0f;
			settings.Ambient = { 0.12f, 0.12f, 0.13f };
			settings.Post.ToneMap.Operator = Swim::Render::ToneMapper::Aces;
			settings.Post.Exposure.Mode = Swim::Render::ExposureMode::Automatic;
			settings.Post.Exposure.MinEv100 = -2.0f;
			settings.Post.Bloom.Enabled = true;
			settings.Post.Bloom.Intensity = 0.12f;
			settings.Post.Grading.Contrast = 1.12f;
			settings.Grade.Grain = 0.05f;
			settings.Effects.Vignette = 0.22f;
			settings.ScreenSpace.Fog.Enabled = true;
			settings.ScreenSpace.Fog.Density = 0.006f;
			settings.ScreenSpace.Fog.Color = { 0.12f, 0.08f, 0.07f };
		}

		BuildStage();
		BuildBanner();
		fx.Start(*this);

		if (auto* audio = GetAudio())
		{
			const auto folder = EnsureRaceSounds();
			Engine::PlayParams params;
			params.Bus = Engine::AudioBus::Ambient;
			params.Volume = 0.0f;
			params.Loop = true;
			params.Load = Engine::SoundLoad::Decoded;
			const std::u8string path = (folder / RaceSound::Crowd).u8string();
			crowd = audio->Play(std::string_view(reinterpret_cast<const char*>(path.data()), path.size()), params);
			audio->SetVolume(crowd, 0.45f, 1.0f);
		}

		RaceAudio::PlayUi(GetAudio(), RaceSound::Cheer, 0.9f);
		Music().Attach(*this);
		return 0;
	}

	void RacingPodium::BuildStage()
	{
		auto* render = GetRenderServices();

		const entt::entity sun = CreateEntity("Floodlight");
		AddComponent<Engine::Transform>(sun,
			Engine::Transform({ 0.0f, 30.0f, 0.0f }, glm::vec3(1.0f), glm::quat(glm::radians(glm::vec3(-50.0f, 20.0f, 0.0f)))));
		Engine::Light light;
		light.Kind = Engine::LightKind::Directional;
		light.Color = { 1.0f, 0.93f, 0.82f };
		light.Intensity = 4.5f;
		light.CastShadows = true;
		AddComponent<Engine::Light>(sun, light);
		Lamp(*this, { -9.0f, 7.0f, 7.0f }, { 1.0f, 0.75f, 0.45f }, 900.0f, 30.0f);
		Lamp(*this, { 9.0f, 7.0f, 7.0f }, { 0.6f, 0.75f, 1.0f }, 900.0f, 30.0f);
		Lamp(*this, { 0.0f, 9.0f, -6.0f }, { 1.0f, 0.4f, 0.2f }, 700.0f, 30.0f);

		if (!render || !render->HasRenderer())
		{
			return;
		}

		const std::uint32_t tarmac = MakeColorMaterial(*render, "Podium tarmac", glm::vec3(0.07f, 0.07f, 0.075f), 0.0f, 0.85f);
		const std::uint32_t concrete = MakeColorMaterial(*render, "Podium concrete", glm::vec3(0.36f, 0.34f, 0.31f), 0.0f, 0.9f);
		const std::uint32_t trim = MakeColorMaterial(*render, "Podium trim", glm::vec3(0.9f, 0.45f, 0.05f), 0.2f, 0.5f, glm::vec3(0.6f, 0.25f, 0.02f));
		const std::uint32_t gold = MakeColorMaterial(*render, "Podium gold", glm::vec3(1.0f, 0.75f, 0.25f), 1.0f, 0.25f);
		Block(*this, *render, { 0.0f, -0.5f, 0.0f }, { 120.0f, 1.0f, 120.0f }, tarmac);

		for (int i = 0; i < 3; ++i)
		{
			const float h = BlockHeight[static_cast<std::size_t>(i)];
			Block(*this, *render, { BlockX[static_cast<std::size_t>(i)], h * 0.5f, 0.0f }, { 6.0f, h, 6.5f }, concrete);
			Block(*this, *render, { BlockX[static_cast<std::size_t>(i)], h - 0.06f, 3.27f }, { 6.0f, 0.12f, 0.06f }, trim);
		}

		// A wall of floodlit stands behind.
		Block(*this, *render, { 0.0f, 4.0f, -16.0f }, { 60.0f, 8.0f, 1.0f }, concrete);

		for (int i = -3; i <= 3; ++i)
		{
			Block(*this, *render, { float(i) * 8.0f, 8.6f, -15.6f }, { 2.2f, 0.4f, 0.4f }, trim);
		}

		const Session& session = CurrentSession();

		for (std::size_t i = 0; i < 3 && i < session.Standings.size(); ++i)
		{
			const PodiumEntry& entry = session.Standings[i];
			cars[i].Spawn(*this, entry.Style, entry.Paint, entry.PaintKey.empty() ? "podium" + std::to_string(i) : entry.PaintKey);
			const float yaw = glm::radians(i == 0 ? 180.0f : (i == 1 ? 155.0f : 205.0f));
			cars[i].Place(*this, { BlockX[i], BlockHeight[i], -0.3f }, glm::angleAxis(yaw, glm::vec3(0, 1, 0)));
		}

		// The trophy, on a plinth in front of the winner.
		Block(*this, *render, { 0.0f, 0.5f, 4.6f }, { 1.1f, 1.0f, 1.1f }, gold);
		const entt::entity trophy = CreateEntity("Trophy");
		AddComponent<Engine::Transform>(trophy, Engine::Transform({ 0.0f, 1.0f, 4.6f }, glm::vec3(1.6f)));
		Engine::MeshRenderer renderer;
		renderer.Parts.push_back({ GetTrophyMesh(*render, 0), GetTrophyMaterial(*render) });
		renderer.Flags = Swim::Render::RenderObjectFlags::Visible | Swim::Render::RenderObjectFlags::CastShadows;
		AddComponent<Engine::MeshRenderer>(trophy, std::move(renderer));
	}

	void RacingPodium::BuildBanner()
	{
		auto* render = GetRenderServices();

		if (!render || !render->Ui)
		{
			return;
		}

		using namespace Swim::UI;
		auto& ui = *render->Ui;
		document = ui.CreateDocument();
		const Session& session = CurrentSession();
		UiStyle page;
		page.Width = page.Height = UiLength::Percent(1.0f);
		const auto root = CreateStyledNode(*document, document->GetRoot(), page);

		UiStyle top;
		top.Absolute = true;
		top.AnchorMin = top.AnchorMax = { 0.5f, 0.0f };
		top.Pivot = { 0.5f, 0.0f };
		top.Offset = { 0.0f, 36.0f };
		top.AlignItems = UiAlign::Center;
		top.Padding = { 60, 10, 60, 14 };
		top.Background = UiSrgbHex(0x0b0a09, 0.85f);
		top.BorderWidth = 3.0f;
		top.BorderColor = UiSrgbHex(0xff7a12);
		const auto banner = CreateStyledNode(*document, root, top);
		UiStyle yellow;
		yellow.TextColor = UiSrgbHex(0xffd21f);
		UiStyle grey;
		grey.TextColor = UiSrgbHex(0xa9a49a);
		UiStyle white;
		white.TextColor = UiSrgbHex(0xf4f1ea);
		ArcadeLabel(*document, banner, RaceFonts(ui).Label, session.ResultHeadline.empty() ? "RESULTS" : session.ResultHeadline, 64.0f, yellow);
		ArcadeLabel(*document, banner, RaceFonts(ui).Small, std::string(ModeName(session.Mode)) + "  -  " + GetTrackTheme(session.Track).Name, 22.0f, grey);

		UiStyle bottom;
		bottom.Absolute = true;
		bottom.AnchorMin = bottom.AnchorMax = { 0.5f, 1.0f };
		bottom.Pivot = { 0.5f, 1.0f };
		bottom.Offset = { 0.0f, -36.0f };
		bottom.Flow = UiFlow::Row;
		bottom.Gap = 40.0f;
		bottom.Padding = { 40, 12, 40, 12 };
		bottom.Background = UiSrgbHex(0x0b0a09, 0.85f);
		const auto row = CreateStyledNode(*document, root, bottom);

		for (std::size_t i = 0; i < 3 && i < session.Standings.size(); ++i)
		{
			const PodiumEntry& entry = session.Standings[i];
			UiStyle column;
			column.AlignItems = UiAlign::Center;
			const auto node = CreateStyledNode(*document, row, column);
			ArcadeLabel(*document, node, RaceFonts(ui).Label, Ordinal(static_cast<int>(i) + 1), 40.0f, i == 0 ? yellow : white);
			ArcadeLabel(*document, node, RaceFonts(ui).Label, entry.Name, 28.0f, entry.Player ? yellow : white);
			ArcadeLabel(*document, node, RaceFonts(ui).Small,
				session.Mode == GameMode::RoadRage ? std::to_string(entry.Takedowns) + " TAKEDOWNS" : (entry.Time > 0.0f ? FormatTime(entry.Time) : "DNF"), 20.0f,
				grey);
		}

		if (session.ResultPlace > 3)
		{
			UiStyle column;
			column.AlignItems = UiAlign::Center;
			const auto node = CreateStyledNode(*document, row, column);
			ArcadeLabel(*document, node, RaceFonts(ui).Label, "YOU: " + Ordinal(session.ResultPlace), 40.0f, white);
			ArcadeLabel(*document, node, RaceFonts(ui).Small, "TAKEDOWNS " + std::to_string(session.ResultTakedowns), 20.0f, grey);
		}

		UiStyle hint;
		hint.Absolute = true;
		hint.AnchorMin = hint.AnchorMax = { 1.0f, 1.0f };
		hint.Pivot = { 1.0f, 1.0f };
		hint.Offset = { -30.0f, -20.0f };
		hint.TextColor = UiSrgbHex(0xf4f1ea);
		ArcadeLabel(*document, root, RaceFonts(ui).Label, "ENTER / A: CONTINUE", 20.0f, hint);

		Engine::UiCanvas canvas;
		canvas.Document = document;
		canvas.ReferenceHeight = 1080.0f;
		canvas.Interactive = false;
		AddComponent<Engine::UiCanvas>(CreateEntity("Podium banner"), canvas);
	}

	void RacingPodium::Update(double dt)
	{
		const float realDt = static_cast<float>(GetTime().RealDelta);
		time += realDt;
		input.Poll(*this, realDt);
		Music().Update();

		if (input.Pressed(Pad::Skip))
		{
			Music().Skip();
		}

		if (input.Pressed(Pad::SongPrev))
		{
			Music().Previous();
		}

		// Round the podium, slowly closing in.
		if (auto* cameras = GetCameraSystem())
		{
			const float angle = 0.35f * std::sin(time * 0.16f) + time * 0.05f;
			const float radius = 17.0f - 3.0f * std::min(time / 12.0f, 1.0f);
			const glm::vec3 eye(std::sin(angle) * radius, 3.4f + 0.8f * std::sin(time * 0.2f), std::cos(angle) * radius);
			auto& camera = cameras->GetCamera();
			camera.SetFieldOfView(42.0f);
			camera.LookAt(eye, { 0.0f, 2.0f, 0.0f });

			if (time <= realDt)
			{
				cameras->RequestCameraCut();
			}
		}

		// Fireworks over the stands.
		nextFirework -= realDt;

		if (nextFirework <= 0.0f)
		{
			std::uniform_real_distribution<float> unit(0.0f, 1.0f);
			nextFirework = 0.35f + unit(random) * 0.9f;
			const glm::vec3 colors[] = { { 1.0f, 0.75f, 0.2f }, { 1.0f, 0.25f, 0.1f }, { 0.3f, 0.7f, 1.0f }, { 1.0f, 1.0f, 0.9f }, { 0.7f, 1.0f, 0.3f } };
			const glm::vec3 at((unit(random) - 0.5f) * 40.0f, 14.0f + unit(random) * 10.0f, -14.0f - unit(random) * 10.0f);
			fx.Firework(at, colors[static_cast<std::size_t>(unit(random) * 4.99f)]);
			RaceAudio::PlayUi(GetAudio(), RaceSound::Firework, 0.35f + unit(random) * 0.3f);
		}

		if (std::fmod(time, 7.0f) < realDt && time > 1.0f)
		{
			RaceAudio::PlayUi(GetAudio(), RaceSound::Cheer, 0.4f);
		}

		fx.Update(static_cast<float>(dt), GetCameraSystem() ? GetCameraSystem()->GetCamera().GetPosition() : glm::vec3(0.0f));

		const bool autopilot = CurrentSession().Autopilot;

		if (!leaving && ((time > 1.0f && (input.Pressed(Pad::Confirm) || (GetInputSystem() && GetInputSystem()->IsMouseButtonTriggered(Swim::Platform::MouseButton::Left)))) || (autopilot && time > 8.0f)))
		{
			leaving = true;
			RaceAudio::PlayUi(GetAudio(), RaceSound::Select);

			if (autopilot && ChainRuns())
			{
				// Test runs go round every track and mode.
				const Session& session = CurrentSession();
				const int next = (session.Track + 1) % TrackCount;
				const char* modes[] = { "race", "roadrage", "eliminator" };
				const int mode = (static_cast<int>(session.Mode) + (next == 0 ? 1 : 0)) % 3;
				DispatchCommand("racing_race " + std::to_string(next) + " " + modes[mode] + " 1");
			}
			else
			{
				DispatchCommand("load RacingMenu Takedown Rush");
			}
		}
	}

	int RacingPodium::Exit()
	{
		if (auto* audio = GetAudio(); audio && crowd)
		{
			audio->Stop(crowd, 0.5f);
		}

		crowd = {};
		fx.Stop(*this);

		for (auto& car : cars)
		{
			car.Destroy(*this);
		}

		document.reset();
		look.Leave(*this);
		return 0;
	}

} // namespace Game

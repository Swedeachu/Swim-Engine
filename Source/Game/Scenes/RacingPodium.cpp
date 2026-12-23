#include "Game/Scenes/RacingPodium.h"
#include "Game/GameGraphics.h"

#include "Engine/Components/Light.h"
#include "Engine/Components/MeshRenderer.h"
#include "Engine/Components/Transform.h"
#include "Engine/Components/UiCanvas.h"
#include "Engine/Runtime/UiRuntime.h"
#include "Engine/Systems/Camera/CameraSystem.h"
#include "Engine/Systems/Renderer/Runtime/RenderServices.h"
#include "Engine/Systems/UI/UiWidgets.h"
#include "Engine/Platform/FileSystem.h"
#include "Game/DemoMenu.h"
#include "Game/ScreenSwipe.h"
#include "Game/Racing/CourseFile.h"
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

		// Where the podium stands on the course: +Z looks out of the winners' windscreens, back down the
		// start straight, with the start line and its gantry behind them.
		struct Spot
		{
			glm::vec3 At{ 0.0f };
			glm::quat Turn{ 1.0f, 0.0f, 0.0f, 0.0f };

			glm::vec3 operator()(const glm::vec3& local) const { return At + Turn * local; }
		};

		constexpr float BeforeTheLine = 26.0f;

		void Block(Engine::Scene& scene, Engine::RenderServices& render, const Spot& spot, const glm::vec3& centre, const glm::vec3& size, std::uint32_t material)
		{
			const entt::entity entity = scene.CreateEntity("Podium");
			scene.AddComponent<Engine::Transform>(entity, Engine::Transform(spot(centre), size, spot.Turn));
			Engine::MeshRenderer renderer;
			renderer.Parts.push_back({ GetCubeMesh(render), material });
			renderer.Flags = Swim::Render::RenderObjectFlags::Visible | Swim::Render::RenderObjectFlags::CastShadows;
			scene.AddComponent<Engine::MeshRenderer>(entity, std::move(renderer));
		}

		void Lamp(Engine::Scene& scene, const Spot& spot, const glm::vec3& position, const glm::vec3& color, float intensity, float range)
		{
			const entt::entity lamp = scene.CreateEntity("Podium lamp");
			scene.AddComponent<Engine::Transform>(lamp, Engine::Transform(spot(position), glm::vec3(1.0f)));
			Engine::Light light;
			light.Color = { color.r, color.g, color.b };
			light.Intensity = intensity;
			light.Range = range;
			scene.AddComponent<Engine::Light>(lamp, light);
		}

		// 1, 2 or 3 out of glowing bars, on the front of a block.
		void Number(Engine::Scene& scene, Engine::RenderServices& render, const Spot& spot, const glm::vec3& centre, float height, int number, std::uint32_t material)
		{
			const float w = height * 0.5f;
			const float t = height * 0.15f;
			const auto bar = [&](float x, float y, float width, float tall) { Block(scene, render, spot, centre + glm::vec3(x, y, 0.0f), { width, tall, 0.08f }, material); };

			if (number == 1)
			{
				bar(0.0f, 0.0f, t * 1.3f, height);
				bar(-t * 1.0f, height * 0.5f - t, t, t);
				bar(0.0f, -height * 0.5f + t * 0.5f, t * 4.0f, t);
				return;
			}

			for (const float y : { -0.5f, 0.0f, 0.5f })
			{
				bar(0.0f, y * (height - t), w, t);
			}

			bar((w - t) * 0.5f, height * 0.25f, t, height * 0.5f);
			bar((w - t) * (number == 2 ? -0.5f : 0.5f), -height * 0.25f, t, height * 0.5f);
		}

	} // namespace

	int RacingPodium::Init()
	{
		ApplyVolume(*this);
		look.Enter(*this);
		const Graphics::FrameScope graphics(*this, true);
		time = 0.0f;
		shownFor = 0;
		nextFirework = 0.8f;
		leaving = false;

		// On the course that was just raced: it is there already.
		const int track = std::clamp(CurrentSession().Track, 0, TrackCount - 1);
		course = CourseLoader::Take(GetRenderServices(), GetFileSystem().ResolveAssetPath("Textures/Racing"), track + std::clamp(CurrentSession().Route, 0, GetRouteCount(track) - 1) * TrackCount);
		course->Scenery.Spawn(*this);
		raceLook.Apply(*this, course->Road->GetTheme(), course->Scenery);
		const TrackFrame start = course->Road->Sample(0, course->Road->GetLength() - BeforeTheLine);
		const glm::vec3 back = glm::normalize(glm::vec3(-start.Forward.x, 0.0f, -start.Forward.z));
		at = start.Position;
		turn = glm::angleAxis(std::atan2(back.x, back.z), glm::vec3(0, 1, 0));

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

		const Spot spot{ at, turn };
		const bool night = course->Road->GetTheme().Night;
		const float glow = night ? 1.0f : 0.45f;
		Lamp(*this, spot, { -9.0f, 6.0f, 8.0f }, { 1.0f, 0.82f, 0.6f }, 1100.0f * glow, 30.0f);
		Lamp(*this, spot, { 9.0f, 6.0f, 8.0f }, { 0.75f, 0.85f, 1.0f }, 1100.0f * glow, 30.0f);
		Lamp(*this, spot, { 0.0f, 7.0f, -7.0f }, { 1.0f, 0.45f, 0.2f }, 800.0f * glow, 26.0f);

		if (!render || !render->HasRenderer())
		{
			return;
		}

		const std::uint32_t deck = MakeColorMaterial(*render, "Podium deck", glm::vec3(0.025f, 0.026f, 0.03f), 0.1f, 0.22f);
		const std::uint32_t side = MakeColorMaterial(*render, "Podium side", glm::vec3(0.55f, 0.035f, 0.02f), 0.0f, 0.38f);
		const std::uint32_t steel = MakeColorMaterial(*render, "Podium steel", glm::vec3(0.42f, 0.43f, 0.45f), 1.0f, 0.35f);
		const std::uint32_t trim = MakeColorMaterial(*render, "Podium trim", glm::vec3(0.9f, 0.5f, 0.05f), 0.0f, 0.5f, glm::vec3(5.0f, 2.3f, 0.25f));
		const std::uint32_t white = MakeColorMaterial(*render, "Podium number", glm::vec3(0.9f), 0.0f, 0.5f, glm::vec3(3.2f, 3.1f, 2.9f));

		for (int i = 0; i < 3; ++i)
		{
			const float x = BlockX[static_cast<std::size_t>(i)];
			const float h = BlockHeight[static_cast<std::size_t>(i)];
			// A painted box between steel posts, a glossy deck with a lit edge, down into the road a
			// little: that is not quite flat.
			Block(*this, *render, spot, { x, h * 0.5f - 0.2f, 0.0f }, { 5.96f, h + 0.28f, 6.4f }, side);
			Block(*this, *render, spot, { x, h - 0.05f, 0.0f }, { 6.1f, 0.1f, 6.6f }, deck);
			Block(*this, *render, spot, { x, h - 0.15f, 3.27f }, { 6.0f, 0.07f, 0.06f }, trim);
			Block(*this, *render, spot, { x, 0.07f, 3.24f }, { 6.0f, 0.14f, 0.1f }, steel);

			for (const float edge : { -1.0f, 1.0f })
			{
				Block(*this, *render, spot, { x + edge * 2.93f, h * 0.5f - 0.1f, 3.22f }, { 0.12f, h, 0.12f }, steel);
			}

			Number(*this, *render, spot, { x, h * 0.5f - 0.03f, 3.24f }, h * 0.56f, i + 1, white);
		}

		const Session& session = CurrentSession();

		for (std::size_t i = 0; i < 3 && i < session.Standings.size(); ++i)
		{
			const PodiumEntry& entry = session.Standings[i];
			cars[i].Spawn(*this, entry.Style, entry.Look);
			const float yaw = glm::radians(i == 0 ? 180.0f : (i == 1 ? 155.0f : 205.0f));
			cars[i].Place(*this, spot({ BlockX[i], BlockHeight[i], -0.3f }), turn * glm::angleAxis(yaw, glm::vec3(0, 1, 0)));
		}

		// The trophy, on a plinth in front of the winner.
		Block(*this, *render, spot, { 0.0f, 0.4f, 5.0f }, { 0.9f, 1.0f, 0.9f }, deck);
		Block(*this, *render, spot, { 0.0f, 0.86f, 5.0f }, { 0.96f, 0.05f, 0.96f }, trim);
		const entt::entity trophy = CreateEntity("Trophy");
		AddComponent<Engine::Transform>(trophy, Engine::Transform(spot({ 0.0f, 0.9f, 5.0f }), glm::vec3(1.3f), turn));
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
		ArcadeLabel(*document, banner, RaceFonts(ui).Small, (session.Cup.On ? "GRAND PRIX  -  " + std::to_string(session.Cup.Rounds.size()) + (session.Cup.Rounds.size() == 1 ? " RACE" : " RACES") : std::string(ModeName(session.Mode)) + "  -  " + GetTrackTheme(session.Track).Name), 22.0f, grey);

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
				session.Cup.On ? std::to_string(entry.Points) + " POINTS"
							   : session.Mode == GameMode::RoadRage ? std::to_string(entry.Takedowns) + " TAKEDOWNS" : (entry.Time > 0.0f ? FormatTime(entry.Time) : "DNF"), 20.0f,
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
		canvas.ReferenceWidth = 1600.0f;
		canvas.Interactive = false;
		AddComponent<Engine::UiCanvas>(CreateEntity("Podium banner"), canvas);
	}

	void RacingPodium::Update(double dt)
	{
		const Graphics::FrameScope graphics(*this, true);
		const Spot spot{ at, turn };
		raceLook.Update(*this, static_cast<float>(dt));
		course->Scenery.Animate(*this, static_cast<float>(dt));
		const float realDt = static_cast<float>(GetTime().RealDelta);
		time += realDt;
		ScreenSwipe::Update(*this, realDt);

		if (++shownFor == 3)
		{
			ScreenSwipe::Arrive(*this);
		}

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
			const float angle = 0.62f * std::sin(0.5f + time * 0.17f);
			const float radius = 18.0f - 4.0f * std::min(time / 12.0f, 1.0f);
			const glm::vec3 eye(std::sin(angle) * radius, 3.4f + 0.8f * std::sin(time * 0.2f), std::cos(angle) * radius);
			auto& camera = cameras->GetCamera();
			camera.SetFieldOfView(42.0f);
			camera.LookAt(spot(eye), spot({ 0.0f, 2.2f, 0.0f }));

			if (time <= realDt)
			{
				cameras->RequestCameraCut();
			}
		}

		// Fireworks over the start line.
		nextFirework -= realDt;

		if (nextFirework <= 0.0f)
		{
			std::uniform_real_distribution<float> unit(0.0f, 1.0f);
			nextFirework = 0.35f + unit(random) * 0.9f;
			const glm::vec3 colors[] = { { 1.0f, 0.75f, 0.2f }, { 1.0f, 0.25f, 0.1f }, { 0.3f, 0.7f, 1.0f }, { 1.0f, 1.0f, 0.9f }, { 0.7f, 1.0f, 0.3f } };
			const glm::vec3 burst = spot({ (unit(random) - 0.5f) * 50.0f, 18.0f + unit(random) * 12.0f, -34.0f - unit(random) * 20.0f });
			fx.Firework(burst, colors[static_cast<std::size_t>(unit(random) * 4.99f)]);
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
				ScreenSwipe::Go(*this, "load RacingMenu Takedown Rush");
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
		raceLook.Remove(*this);

		if (course)
		{
			course->Scenery.Destroy(*this);
			CourseLoader::Keep(std::move(course));
		}

		look.Leave(*this);
		return 0;
	}

} // namespace Game

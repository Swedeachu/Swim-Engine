#include "Scenes/RacingPodium.h"
#include "Engine/Runtime/Volumes.h"
#include "Engine/Runtime/GameGraphics.h"

#include "Engine/Components/Light.h"
#include "Engine/Components/MeshRenderer.h"
#include "Engine/Components/Transform.h"
#include "Engine/Runtime/UiRuntime.h"
#include "Engine/Systems/Camera/CameraSystem.h"
#include "Engine/Systems/Renderer/Runtime/RenderServices.h"
#include "Engine/Systems/SceneFile/SceneContent.h"
#include "Engine/Platform/FileSystem.h"
#include "Engine/Runtime/ScreenSwipe.h"
#include "Racing/CourseFile.h"
#include "Racing/RaceCommands.h"
#include "Racing/Track.h"
#include "Racing/RaceAudio.h"
#include "Racing/RaceUi.h"
#include "Racing/RaceSounds.h"
#include "Racing/RacingContent.h"

#include <glm/gtc/constants.hpp>

#include <algorithm>
#include <cmath>

namespace TakedownRush
{


	namespace
	{

		constexpr const char* StageFile = "Models/Podium/Stage.glb"; // Tools/Bake/Podium.cpp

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

	} // namespace

	int RacingPodium::Init()
	{
		Engine::ApplyVolume(*this);
		look.Enter(*this);
		const Engine::GameGraphics::FrameScope graphics(*this, true);
		time = 0.0f;
		shownFor = 0;
		nextFirework = 0.8f;
		leaving = false;

		// On the course that was just raced: it is there already.
		const int track = std::clamp(CurrentSession().Track, 0, TrackCount - 1);
		course = CourseLoader::Take(*this, track + std::clamp(CurrentSession().Route, 0, GetRouteCount(track) - 1) * TrackCount);

		if (!course)
		{
			DispatchCommand("load RacingMenu Racing menu");
			return 0;
		}

		course->Scenery.Spawn(*this);
		props.StartAll(*this, *course);

		if (auto* content = GetContent())
		{
			content->Finish(*this); // The first time its files are cooked.
		}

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
			Engine::PlayParams params;
			params.Bus = Engine::AudioBus::Ambient;
			params.Volume = 0.0f;
			params.Loop = true;
			params.Load = Engine::SoundLoad::Decoded;
			crowd = audio->Play(RaceSound::Crowd, params);
			audio->SetVolume(crowd, 0.45f, 1.0f);
		}

		RaceAudio::PlayUi(GetAudio(), RaceSound::Cheer, 0.9f);
		AttachMusic(*this);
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

		// Piece by piece, where the file has them: part of it is below the road, and a Model component
		// would stand its lowest point on it.
		for (const Engine::ModelPiece& piece : NeedKit(*this, StageFile).Pieces)
		{
			const entt::entity part = CreateEntity(piece.Name);
			AddComponent<Engine::Transform>(part, Engine::Transform(spot(glm::vec3(piece.Rest[3])), glm::vec3(glm::length(glm::vec3(piece.Rest[0]))), turn));
			Engine::MeshRenderer renderer;
			renderer.Parts = piece.Parts;
			renderer.Flags = Swim::Render::RenderObjectFlags::Visible | Swim::Render::RenderObjectFlags::CastShadows;
			AddComponent<Engine::MeshRenderer>(part, std::move(renderer));
		}

		const Session& session = CurrentSession();

		for (std::size_t i = 0; i < 3 && i < session.Standings.size(); ++i)
		{
			const PodiumEntry& entry = session.Standings[i];
			cars[i].Spawn(*this, entry.Style, entry.Look);
			const float yaw = glm::radians(i == 0 ? 180.0f : (i == 1 ? 155.0f : 205.0f));
			cars[i].Place(*this, spot({ BlockX[i], BlockHeight[i], -0.3f }), turn * glm::angleAxis(yaw, glm::vec3(0, 1, 0)));
		}
	}

	void RacingPodium::BuildBanner()
	{
		auto* render = GetRenderServices();

		if (!render || !render->Ui)
		{
			return;
		}

		using namespace RaceColors;
		banner = std::make_unique<Engine::UiPage>(*this, "Assets/Ui/Podium.swimprefab");
		Engine::UiView& view = banner->GetView();
		const Session& session = CurrentSession();
		const std::size_t races = session.Cup.Rounds.size();
		view.SetText("Headline", session.ResultHeadline.empty() ? "RESULTS" : session.ResultHeadline);
		view.SetText("Event", session.Cup.On ? "GRAND PRIX  -  " + std::to_string(races) + (races == 1 ? " RACE" : " RACES")
											 : std::string(ModeName(session.Mode)) + "  -  " + GetTrackTheme(session.Track).Name);
		FillRows(view, "Winner", std::min<std::size_t>(session.Standings.size(), 3),
			[&](Engine::UiView& winner, std::size_t i)
			{
				const PodiumEntry& entry = session.Standings[i];
				winner.SetText("Place", Ordinal(static_cast<int>(i) + 1));
				winner.SetTextColor("Place", RaceColor(i == 0 ? Yellow : White));
				winner.SetText("Name", entry.Name);
				winner.SetTextColor("Name", RaceColor(entry.Player ? Yellow : White));
				winner.SetText("Result", session.Cup.On						? std::to_string(entry.Points) + " POINTS"
						: session.Mode == GameMode::RoadRage ? std::to_string(entry.Takedowns) + " TAKEDOWNS"
						: entry.Time > 0.0f					 ? FormatTime(entry.Time)
															 : "DNF");
			});
		view.SetVisible("You", session.ResultPlace > 3);
		view.SetText("You/Place", "YOU: " + Ordinal(session.ResultPlace));
		view.SetText("You/Takedowns", "TAKEDOWNS " + std::to_string(session.ResultTakedowns));
	}

	void RacingPodium::Update(double dt)
	{
		if (!course)
		{
			return;
		}

		props.Update();
		const Engine::GameGraphics::FrameScope graphics(*this, true);
		const Spot spot{ at, turn };
		raceLook.Update(*this, static_cast<float>(dt));
		course->Scenery.Animate(*this, static_cast<float>(dt));
		const float realDt = static_cast<float>(GetTime().RealDelta);
		time += realDt;

		if (banner)
		{
			banner->Update(realDt);
		}

		Engine::ScreenSwipe::Update(*this, realDt);

		if (++shownFor == 3)
		{
			Engine::ScreenSwipe::Arrive(*this);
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
				Engine::ScreenSwipe::Go(*this, "load RacingMenu Takedown Rush");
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

		banner.reset();
		raceLook.Remove(*this);

		props.Stop();

		if (course)
		{
			course->Scenery.Destroy(*this);
			CourseLoader::Keep(std::move(course));
		}

		look.Leave(*this);
		return 0;
	}

} // namespace TakedownRush

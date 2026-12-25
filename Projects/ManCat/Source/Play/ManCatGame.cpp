#include "Play/ManCatGame.h"

#include "Cast/ManCatMoves.h"
#include "City/ManCatArt.h"
#include "City/CityScene.h"
#include "Engine/Runtime/Volumes.h"
#include "Engine/Runtime/GameGraphics.h"

#include "City/ManCatLook.h"
#include "Play/ManCatAutopilot.h"
#include "Ui/ManCatPause.h"
#include "Engine/Runtime/Spawning.h"

#include "Engine/Components/MeshRenderer.h"
#include "Engine/Components/Transform.h"
#include "Engine/Input/InputSystem.h"
#include "Engine/Runtime/SimulationClock.h"
#include "Engine/Runtime/UiRuntime.h"
#include "Engine/Math/Easing.h"
#include "Engine/Systems/Camera/CameraSystem.h"
#include "Engine/Systems/Renderer/Features/Outline.h"
#include "Engine/Systems/Renderer/Features/PyroVolumes.h"
#include "Engine/Systems/Renderer/Runtime/FrameRenderer.h"
#include "Engine/Systems/Renderer/Runtime/RenderServices.h"

#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <cstdlib>
#include <cmath>
#include <cstdio>

namespace ManCat
{

	namespace
	{

		using Group = Engine::SceneAudio::Group;

		constexpr Group Groups[] = {
			{ "punch", "punch_?.wav", 0.9f, 0.08f, 6, 0.01f, 3.0f, 40.0f },
			{ "kick", "kick_?.wav", 0.95f, 0.08f, 6, 0.01f, 3.0f, 40.0f },
			{ "crit", "crit_?.wav", 1.0f, 0.04f, 3, 0.02f, 3.0f, 50.0f },
			{ "counter", "counter_?.wav", 1.0f, 0.05f, 4, 0.02f, 3.0f, 50.0f },
			{ "whoosh", "whoosh_?.wav", 0.55f, 0.12f, 6, 0.0f, 2.0f, 25.0f },
			{ "bat_swing", "bat_swing_?.wav", 0.7f, 0.08f, 4, 0.02f, 3.0f, 30.0f },
			{ "bat_hit", "bat_hit_?.wav", 1.0f, 0.06f, 3, 0.02f, 3.0f, 45.0f },
			{ "block", "block_?.wav", 0.9f, 0.08f, 3, 0.02f, 3.0f, 40.0f },
			{ "chair_smash", "chair_smash_?.wav", 1.0f, 0.06f, 3, 0.02f, 3.0f, 50.0f },
			{ "chair_throw", "chair_throw.wav", 0.8f, 0.06f, 2, 0.02f, 3.0f, 40.0f },
			{ "bodyfall", "bodyfall_?.wav", 0.9f, 0.1f, 6, 0.02f, 3.0f, 40.0f },
			{ "grunt", "grunt_?.wav", 0.75f, 0.12f, 4, 0.05f, 3.0f, 35.0f },
			{ "step", "step_?.wav", 0.35f, 0.12f, 4, 0.0f, 2.0f, 20.0f },
			{ "land", "land_?.wav", 0.8f, 0.06f, 2, 0.05f, 2.0f, 30.0f },
			{ "grapple_fire", "grapple_fire.wav", 0.55f, 0.04f, 2, 0.05f, 2.0f, 40.0f },
			{ "grapple_boost", "grapple_boost.wav", 1.0f, 0.03f, 2, 0.05f, 2.0f, 40.0f },
			{ "glide_open", "glide_open.wav", 0.85f, 0.05f, 2, 0.1f, 2.0f, 30.0f },
			{ "cape_flap", "cape_flap_?.wav", 0.6f, 0.1f, 3, 0.05f, 2.0f, 25.0f },
			{ "gust", "gust.wav", 1.0f, 0.05f, 1, 1.0f, 2.0f, 40.0f },
			{ "caterang", "caterang.wav", 0.8f, 0.06f, 4, 0.0f, 2.0f, 40.0f },
			{ "caterang_hit", "caterang_hit_?.wav", 0.9f, 0.06f, 6, 0.0f, 3.0f, 40.0f },
			{ "claw_fire", "claw_fire.wav", 0.9f, 0.04f, 2, 0.05f, 2.0f, 40.0f },
			{ "claw_yank", "claw_yank.wav", 1.0f, 0.05f, 2, 0.05f, 3.0f, 40.0f },
			{ "spray", "spray.wav", 0.9f, 0.05f, 3, 0.05f, 3.0f, 50.0f },
			{ "zap", "zap_?.wav", 0.9f, 0.06f, 4, 0.02f, 3.0f, 50.0f },
			{ "ice_burst", "ice_burst.wav", 1.0f, 0.05f, 3, 0.05f, 3.0f, 50.0f },
			{ "ice_shatter", "ice_shatter.wav", 1.0f, 0.06f, 4, 0.02f, 3.0f, 50.0f },
			{ "special", "special.wav", 1.0f, 0.0f, 2, 0.1f, 3.0f, 80.0f },
			{ "slowmo", "slowmo.wav", 0.9f, 0.0f, 2, 0.2f, 3.0f, 80.0f },
			{ "arena_clear", "arena_clear.wav", 0.9f, 0.0f, 1, 1.0f, 3.0f, 80.0f },
			{ "thunder", "thunder_?.wav", 1.0f, 0.08f, 3, 0.5f, 3.0f, 3000.0f },
			{ "meow", "meow_?.wav", 0.9f, 0.04f, 2, 0.2f, 3.0f, 50.0f },
			{ "hiss", "hiss.wav", 1.0f, 0.04f, 2, 0.2f, 3.0f, 50.0f },
			{ "vision_on", "vision_on.wav", 0.8f, 0.0f, 1, 0.1f, 2.0f, 30.0f },
			{ "vision_off", "vision_off.wav", 0.7f, 0.0f, 1, 0.1f, 2.0f, 30.0f },
			{ "ui", "ui_tick.wav", 0.6f, 0.02f, 3, 0.03f, 2.0f, 30.0f },
			{ "splash", "splash.wav", 0.9f, 0.08f, 3, 0.1f, 3.0f, 60.0f },
			{ "stun", "stun.wav", 0.9f, 0.05f, 2, 0.05f, 3.0f, 40.0f },
			{ "takedown", "takedown_?.wav", 1.0f, 0.05f, 3, 0.02f, 3.0f, 60.0f },
			{ "alert", "alert.wav", 0.8f, 0.0f, 1, 1.0f, 3.0f, 80.0f },
			{ "knockout", "knockout_?.wav", 1.0f, 0.05f, 3, 0.03f, 3.0f, 60.0f },
			{ "gel_stick", "gel_stick_?.wav", 0.8f, 0.08f, 3, 0.02f, 2.0f, 30.0f },
			{ "gel_arm", "gel_arm.wav", 0.8f, 0.0f, 2, 0.05f, 2.0f, 40.0f },
			{ "gel_boom", "gel_boom_?.wav", 1.0f, 0.05f, 3, 0.05f, 4.0f, 120.0f },
		};

			glm::vec3 Forward(float yaw)
		{
			return { -std::sin(yaw), 0.0f, -std::cos(yaw) };
		}

		glm::vec3 Right(float yaw)
		{
			return { std::cos(yaw), 0.0f, -std::sin(yaw) };
		}

	} // namespace

	Session& GetSession()
	{
		static Session session;
		return session;
	}

	void ManCatGame::CaptureMouse(bool value)
	{
		if (mouseCaptured != value)
		{
			mouseCaptured = value;

			if (const auto& capture = GetServices().SetMouseCapture)
			{
				capture(value);
			}
		}
	}

	int ManCatGame::Init()
	{
		LoadTimer timer("man cat");
		LoadLevel(*this);
		FinishContent(*this, GetLevelScene().get());
		city = PrepareCity();
		const bool first = look.Enter(*this);
		const Engine::GameGraphics::FrameScope graphics(*this);
		night.Enter(*this, *city, GetLevel().Storm, first);
		timer.Mark("sky and weather");
		StartProps();
		timer.Mark("city");
		auto* render = GetRenderServices();

		if (render && render->HasRenderer())
		{
			if (!pyro)
			{
				pyro = std::make_shared<Engine::PyroVolumes>();
			}

			render->Renderer->AddFeature(pyro);
			Engine::VfxDirector::Targets targets;
			targets.Particles = &render->Renderer->GetParticles();
			targets.Lights = &render->Renderer->GetLights();
			targets.Pyro = pyro;
			effects = std::make_unique<Engine::VfxDirector>(std::move(targets));
		}

		BuildWorld();
		StartSounds(true);
		BuildHud();
		BuildPause();

		if (GetSession().Autopilot)
		{
			autopilot = std::make_shared<Autopilot>();
		}

		realTime = 0.0f;
		appliedScale = 1.0f;
		cameraCut = true;
		return 0;
	}

	void ManCatGame::StartProps()
	{
		if (const auto document = GetLevelScene(); document && GetProjectFiles() && GetServices().Types)
		{
			props.Start(*this, *GetServices().Types, GetProjectFiles(), *document, IsCityRecord);
		}
	}

	void ManCatGame::StartSounds(bool arenaAmbience)
	{
		sounds.Start(GetAudio(), "ManCat", Groups);
		cityLoop = sounds.AddLoop("city_loop", Engine::AudioBus::Ambient, 0.0f);
		windLoop = sounds.AddLoop("wind_loop", Engine::AudioBus::Ambient, 0.0f);
		glideLoop = sounds.AddLoop("glide_loop", Engine::AudioBus::Players, 0.0f);
		ambientMusic = sounds.AddLoop("music_ambient_loop", Engine::AudioBus::Music, 0.0f);
		fightMusic = sounds.AddLoop("music_fight_loop", Engine::AudioBus::Music, 0.0f);
		arenaLoops.clear();

		if (!arenaAmbience)
		{
			return;
		}

		// Each arena has its own bed of sound, heard as you get near.
		for (const Arena& arena : city->Arenas)
		{
			arenaLoops.push_back(sounds.AddLoop(arena.Ambience, Engine::AudioBus::Ambient, 0.55f, arena.Centre + glm::vec3(0.0f, 2.0f, 0.0f), 45.0f));
		}
	}

	void ManCatGame::BuildWorld()
	{
		arenas.assign(city->Arenas.size(), ArenaState::Empty);
		arenaAway.assign(city->Arenas.size(), 100.0f);
		arenaAnnounced.assign(city->Arenas.size(), false);
		clearedOnce.assign(city->Arenas.size(), 0);
		activeArena = -1;
		clearedCount = 0;
		enemies.clear();
		projectiles.clear();
		chairs.clear();
		auto* render = GetRenderServices();
		const bool drawn = render && render->HasRenderer();

		const Engine::MeshRendererPart* chairArt = GetProp(*this, "Chair");

		for (std::size_t a = 0; a < city->Arenas.size(); ++a)
		{
			for (const glm::vec3& home : city->Arenas[a].Chairs)
			{
				Chair chair;
				chair.Arena = int(a);
				chair.Home = home;
				chair.Position = home;
				chair.Rotation = glm::angleAxis(float(chairs.size()) * 1.3f, glm::vec3(0, 1, 0));

				if (chairArt)
				{
					Engine::MeshSpawn spawn;
					spawn.Name = "Chair";
					spawn.Mesh = chairArt->Mesh;
					spawn.Material = chairArt->MaterialSet;
					spawn.Position = home;
					spawn.Rotation = chair.Rotation;
					chair.Entity = Engine::SpawnMesh(*this, spawn);
				}

				chairs.push_back(chair);
			}
		}

		if (drawn)
		{
			Engine::MeshSpawn line;
			line.Name = "Grapnel line";
			line.Mesh = render->Meshes->Get(Engine::BuiltinMesh::Cube);
			line.Material = GetMaterial(*this, "Props/Rope");
			line.Scale = glm::vec3(0.0f);
			line.Flags = Swim::Render::RenderObjectFlags::Visible;
			rope = Engine::SpawnMesh(*this, line);
			line.Name = "Claw";
			line.Material = GetMaterial(*this, "Props/Hook");
			claw = Engine::SpawnMesh(*this, line);
		}

		// The hero, on the stone cat he watches the city from.
		Perch start = city->Start;
		const int arena = GetSession().StartArena;

		if (arena >= 0 && arena < int(city->Arenas.size()))
		{
			const Arena& a = city->Arenas[std::size_t(arena)];
			start.Position = a.Centre + glm::vec3(0.0f, 0.0f, a.Radius + 8.0f);
			start.Position.y = GroundAt(*city, start.Position.x, start.Position.z, a.Centre.y + 2.0f);
			start.Yaw = 0.0f;
		}

		player = Player{};
		SpawnActor(player, Look::Hero, start.Position, start.Yaw);
		player.Lives = GetLevel().Rules.Lives;
		player.Health = GetLevel().Rules.Health;
		player.Mode = arena >= 0 ? PlayerMode::Ground : PlayerMode::Perch;
		player.Respawn = start;
		cameraYaw = start.Yaw;
		cameraPitch = -0.25f;
		cameraPivot = start.Position + glm::vec3(0.0f, 1.4f, 0.0f);
		cape = Cape{};
	}

	int ManCatGame::Exit()
	{
		if (appliedScale != 1.0f)
		{
			DispatchCommand("timescale 1 normal");
			appliedScale = 1.0f;
		}

		CaptureMouse(false);
		props.Stop();
		sounds.Stop();
		pause.Reset();

		for (Enemy& enemy : enemies)
		{
			DestroyActor(enemy);
		}

		DestroyActor(player);

		for (entt::entity* e : { &heldGadget, &aimRing })
		{
			if (*e != entt::null && GetRegistry().valid(*e))
			{
				DestroyEntity(*e);
			}

			*e = entt::null;
		}

		for (entt::entity& dot : arcDots)
		{
			if (dot != entt::null && GetRegistry().valid(dot))
			{
				DestroyEntity(dot);
			}

			dot = entt::null;
		}

		enemies.clear();
		chairs.clear();
		projectiles.clear();
		gels.clear();
		gelLooked = -1;
		visionHandles.clear();
		effects.reset();
		autopilot.reset();

		if (auto* render = GetRenderServices(); render && render->Renderer && pyro)
		{
			render->Renderer->RemoveFeature(pyro.get());
		}

		night.Leave(*this);
		look.Leave(*this);
		hud.reset();
		return 0;
	}

	void ManCatGame::Update(double dtIn)
	{
		const Engine::GameGraphics::FrameScope graphics(*this);
		props.Update();
		UpdateMoves();
		const bool paused = pause.Update(*this, std::min(static_cast<float>(GetTime().RealDelta), 0.1f));
		const auto* pad = GetInputSystem();
		const bool start = pad && pad->IsAnyGamepadButtonDown(Swim::Platform::GamepadButton::Start);
		const bool startPressed = start && !startWas;
		startWas = start;
		const auto* clock = GetClock();
		const float scale = clock ? float(clock->GetTimeScale()) : 1.0f;
		const float dt = static_cast<float>(dtIn);
		// Seconds of wall time (the camera, the UI and double taps ignore slow motion).
		const float realDt = scale > 0.001f ? std::min(dt / scale, 0.1f) : 1.0f / 60.0f;

		if (paused || GetExecutionState() != Engine::EngineState::Playing)
		{
			CaptureMouse(false);
			sounds.SetPaused(true);
			return;
		}

		sounds.SetPaused(false);
		CaptureMouse(true);
		realTime += realDt;

		if (startPressed)
		{
			pause.Show(*this);
			return;
		}

		const bool fighting = InFight();
		const bool airborne = player.Mode == PlayerMode::Air || player.Mode == PlayerMode::Glide || player.Mode == PlayerMode::Grapple ||
			player.Mode == PlayerMode::WallRun;
		reader.SetSensitivity(GetSettings().LookScale());
		reader.SetInvertY(GetSettings().InvertY);
		controls = reader.Read(*this, realDt, fighting, airborne, glm::length(glm::vec2(player.Velocity.x, player.Velocity.z)) > 8.5f);

		if (autopilot)
		{
			autopilot->Drive(*this, controls, realDt);
		}

		if (controls.Help)
		{
			showHelp = !showHelp;
		}

		if (controls.CatVision)
		{
			vision = !vision;
			sounds.Play(vision ? "vision_on" : "vision_off");
		}

		// Development captures and timing: SWIM_VISION=1 holds Cat Vision on.
		if (static const bool forceVision = std::getenv("SWIM_VISION") != nullptr; forceVision)
		{
			vision = true;
		}

		UpdatePlayer(dt, realDt, controls);
		UpdateCombat(dt, realDt, controls);
		UpdateEnemies(dt, realDt);
		UpdateChairs(dt);
		UpdateProjectiles(dt);
		UpdateGadgetVisuals(realDt);
		UpdateGel(dt, controls);
		UpdateStreaks(realDt);
		UpdateArenas();
		UpdateCamera(realDt, controls);
		UpdateVision(realDt);
		UpdateWorld(dt, realDt);
		UpdateAudio(dt, realDt);
		UpdateHud(realDt);

		// Development frames (mancat_shots).
		if (const Session& session = GetSession(); session.ShotEvery > 0.0f && shotsTaken < session.ShotCount)
		{
			shotClock += dt;

			if (shotClock >= session.ShotEvery)
			{
				shotClock = 0.0f;
				char command[512];
				std::snprintf(command, sizeof(command), "capture \"%s/shot_%02d.ppm\"", session.ShotFolder.c_str(), shotsTaken++);
				DispatchCommand(command);
			}
		}

		// Slow motion and hit stops (wall-clock timers).
		slowLeft = std::max(0.0f, slowLeft - realDt);
		stopLeft = std::max(0.0f, stopLeft - realDt);
		const float wanted = stopLeft > 0.0f ? 0.05f : (slowLeft > 0.0f ? slowScale : 1.0f);

		if (std::abs(wanted - appliedScale) > 1e-3f)
		{
			char command[48];
			// Smooth: the physics steps shrink with the scale, so ragdolls fly every frame.
			std::snprintf(command, sizeof(command), "timescale %.3f smooth", wanted);
			DispatchCommand(command);
			appliedScale = wanted;
		}
	}

	void ManCatGame::BuildPause()
	{
		Engine::ApplyVolume(*this);
		const auto* render = GetRenderServices();

		if (!render || !render->Ui)
		{
			return;
		}

		std::vector<Engine::PausePage> pages;
		Engine::PausePage menu;
		menu.Name = "MENU";
		const auto button = [&](const char* label, const char* detail, std::function<void()> press)
		{
			Engine::PauseRow row;
			row.Label = label;
			row.Detail = detail;
			row.Press = std::move(press);
			menu.Rows.push_back(std::move(row));
		};
		button("Resume", "Back to the rooftops.", [this] { pause.Close(*this); });
		button("Restart the night", "Start the city over from the first perch. The thugs come back.",
			[this] { pause.Leave(*this, "load " + GetName() + " Man Cat"); });
		button("Title screen", "Back to Man Cat's title screen.", [this] { pause.Leave(*this, "load ManCatMenu Title screen"); });
		button("Quit", "Leave Man Cat.", [this] { DispatchCommand("quit"); });
		pages.push_back(std::move(menu));

		for (auto& page : MakeSettingsPages(*this))
		{
			pages.push_back(std::move(page));
		}

		pause.Build(*this, "Assets/Ui/Pause.swimprefab", std::move(pages), true);
		pause.OnSound = [this](bool press) { sounds.Play("ui", press ? 0.9f : 0.45f); };
	}

	void ManCatGame::SetSlowMotion(float scale, float realSeconds)
	{
		if (!GetSettings().SlowMotion)
		{
			scale = std::max(scale, 0.75f);
		}

		slowScale = slowLeft > 0.0f ? std::min(slowScale, scale) : scale;
		slowLeft = std::max(slowLeft, realSeconds);
	}

	void ManCatGame::HitStop(float realSeconds)
	{
		stopLeft = std::max(stopLeft, realSeconds);
	}

	void ManCatGame::Shake(float amount)
	{
		shake = std::min(1.0f, shake + amount * GetSettings().Shake);

		// Felt in the hands as well: the heavier, the longer.
		if (const float heavy = std::min(amount * 1.5f, 1.0f); heavy >= 0.12f)
		{
			Rumble(heavy, heavy * 0.7f, 0.1f + heavy * 0.3f);
		}
	}

	void ManCatGame::Rumble(float low, float high, float seconds)
	{
		if (auto* pads = GetInputSystem(); pads && !autopilot)
		{
			pads->Rumble(low, high, seconds);
		}
	}

	void ManCatGame::Spark(const glm::vec3& at, const glm::vec3& colour, int count, float speed)
	{
		if (!effects)
		{
			return;
		}

		Engine::SimpleParticle particle;
		particle.Hint = Engine::ParticleHint::Spark;
		particle.Color = { colour.r, colour.g, colour.b, 1.0f };
		particle.Size = 0.05f;
		particle.Velocity = { 0.0f, speed * 0.4f, 0.0f };
		particle.Spread = 2.6f;
		particle.SpeedVariance = 0.6f;
		particle.Count = std::uint32_t(count);
		particle.Lifetime = 0.35f;
		particle.Gravity = { 0.0f, -9.0f, 0.0f };
		particle.Emissive = 2.5f;
		particle.Seed = std::uint32_t(random());
		effects->SpawnParticles(particle, { at.x, at.y, at.z });

		if (count < 8 || GetSettings().Effects < 0.05f)
		{
			return;
		}

		// The blow's core: a white-hot flash that swells and is gone, under the sparks.
		Engine::SimpleParticle flash;
		flash.Hint = Engine::ParticleHint::Magic;
		flash.Color = { 0.55f + colour.r * 0.45f, 0.55f + colour.g * 0.45f, 0.55f + colour.b * 0.45f, 0.9f };
		flash.Size = 0.16f + 0.006f * float(std::min(count, 40));
		flash.SizeVariance = 0.4f;
		flash.Velocity = { 0.0f, 0.2f, 0.0f };
		flash.Spread = 3.14f;
		flash.Count = 3;
		flash.Lifetime = 0.11f;
		flash.LifetimeVariance = 0.2f;
		flash.Emissive = 3.5f;
		flash.Seed = std::uint32_t(random());
		effects->SpawnParticles(flash, { at.x, at.y, at.z });

		if (count >= 14)
		{
			// Heavy hits knock grit and rain off the target.
			Engine::SimpleParticle puff;
			puff.Hint = Engine::ParticleHint::Dust;
			puff.Color = { 0.42f, 0.46f, 0.52f, 0.5f };
			puff.Size = 0.32f;
			puff.Velocity = { 0.0f, 0.6f, 0.0f };
			puff.Spread = 1.9f;
			puff.SpeedVariance = 0.5f;
			puff.Count = std::uint32_t(std::min(4 + count / 6, 12));
			puff.Lifetime = 0.55f;
			puff.Drag = 2.5f;
			puff.Seed = std::uint32_t(random());
			effects->SpawnParticles(puff, { at.x, at.y, at.z });
		}
	}

	void ManCatGame::Dust(const glm::vec3& at, float amount)
	{
		if (!effects || amount <= 0.0f || GetSettings().Effects < 0.05f)
		{
			return;
		}

		Engine::SimpleParticle ring;
		ring.Hint = Engine::ParticleHint::Dust;
		ring.Color = { 0.4f, 0.43f, 0.48f, std::min(0.65f, 0.3f + amount * 0.2f) };
		ring.Size = 0.35f + 0.25f * amount;
		ring.Velocity = { 0.0f, 0.3f, 0.0f };
		ring.Spread = 1.5f; // Nearly flat: out along the ground.
		ring.SpeedVariance = 0.35f;
		ring.Area = { 0.25f, 0.02f, 0.25f };
		ring.Count = std::uint32_t(std::clamp(8.0f + amount * 14.0f, 6.0f, 40.0f));
		ring.Lifetime = 0.7f + 0.3f * amount;
		ring.Drag = 3.2f;
		ring.Seed = std::uint32_t(random());
		// The ring spreads from the spawn velocity: push it out fast and let drag stop it.
		ring.Velocity = { 0.0f, 0.15f, 0.0f };
		ring.Gravity = { 0.0f, 0.4f, 0.0f };
		ring.SpeedVariance = 0.6f;
		effects->SpawnParticles(ring, { at.x, at.y + 0.05f, at.z });
		Engine::SimpleParticle burst = ring;
		burst.Velocity = { 0.0f, 0.4f, 0.0f };
		burst.Spread = 1.56f;
		burst.Size *= 0.6f;
		burst.Count /= 2;
		burst.Seed = std::uint32_t(random());
		burst.Velocity = { 0.0f, 3.0f + 2.5f * amount, 0.0f };
		burst.Spread = 1.45f;
		effects->SpawnParticles(burst, { at.x, at.y + 0.05f, at.z });
	}

	void ManCatGame::UpdateStreaks(float realDt)
	{
		if (!effects || GetSettings().Effects < 0.05f)
		{
			return;
		}

		const float speed = glm::length(player.Velocity);
		const bool flying = player.Mode == PlayerMode::Glide || player.Mode == PlayerMode::Grapple || (player.Mode == PlayerMode::Air && speed > 16.0f);

		if (!flying || speed < 11.0f)
		{
			streakClock = 0.0f;
			return;
		}

		streakClock += realDt;
		const float every = std::clamp(0.09f - (speed - 11.0f) * 0.003f, 0.035f, 0.09f);

		while (streakClock >= every)
		{
			streakClock -= every;
			// Lines of rain and air flung past: still in the world, so they rush by as he flies
			// through them, stretched along his motion.
			const glm::vec3 ahead = player.Position + glm::vec3(0.0f, 1.0f, 0.0f) + player.Velocity * 0.12f;
			Engine::SimpleParticle streak;
			streak.Hint = Engine::ParticleHint::Spark;
			const float strength = std::clamp((speed - 11.0f) / 20.0f, 0.15f, 1.0f);
			streak.Color = { 0.62f, 0.78f, 1.0f, 0.25f + 0.3f * strength };
			streak.Size = 0.02f;
			streak.Velocity = { -player.Velocity.x * 0.35f, -player.Velocity.y * 0.35f, -player.Velocity.z * 0.35f };
			streak.Spread = 0.08f;
			streak.SpeedVariance = 0.2f;
			streak.Area = { 1.6f, 1.2f, 1.6f };
			streak.Count = std::uint32_t(2 + int(strength * 4.0f));
			streak.Lifetime = 0.2f;
			streak.Emissive = 0.6f;
			streak.Seed = std::uint32_t(random());
			effects->SpawnParticles(streak, { ahead.x, ahead.y, ahead.z });
		}
	}

	void ManCatGame::Message(const std::string& text, float seconds, bool big)
	{
		messageText = text;
		messageTime = seconds;
		messageBig = big;
	}

	void ManCatGame::UpdateCamera(float realDt, const Controls& input)
	{
		auto* cameras = GetCameraSystem();

		if (!cameras)
		{
			return;
		}

		cameraYaw -= input.Look.x;
		cameraPitch = std::clamp(cameraPitch + input.Look.y, -1.25f, 0.75f);
		const float speed = glm::length(glm::vec2(player.Velocity.x, player.Velocity.z));
		float distance = 4.3f;
		float height = 1.5f;
		float shoulder = 0.35f;
		float fov = 60.0f;

		switch (player.Mode)
		{
		case PlayerMode::Perch:
			distance = 3.6f;
			height = 1.0f;
			break;
		case PlayerMode::Glide:
			distance = 6.2f + player.Dive * 2.0f;
			fov = 66.0f + 12.0f * player.Dive;
			shoulder = 0.0f;
			break;
		case PlayerMode::Grapple:
			distance = 5.2f;
			fov = 66.0f;
			break;
		case PlayerMode::Dead:
			distance = 6.5f;
			break;
		case PlayerMode::WallRun:
			distance = 5.0f;
			fov = 66.0f;
			shoulder = 0.0f;
			break;
		default:
			fov = 60.0f + std::clamp(speed - 6.0f, 0.0f, 6.0f) * 1.2f;
			distance = 4.3f + std::clamp(speed - 6.0f, 0.0f, 6.0f) * 0.12f;
			break;
		}

		if (InFight())
		{
			// Pull back to frame the crowd.
			distance = std::max(distance, 6.4f);
			height = 1.7f;
			shoulder = 0.0f;
		}

		if (player.Aiming)
		{
			distance = 2.0f;
			shoulder = 0.6f;
			fov = 46.0f;
			height = 1.6f;
		}

		if (slowLeft > 0.0f && slowScale < 0.5f)
		{
			fov -= 8.0f; // Specials and finishing blows: tighter.
			distance *= 0.8f;
		}

		// Gliding: the camera drifts round behind the heading when left alone.
		if (player.Mode == PlayerMode::Glide && std::abs(input.Look.x) < 1e-4f)
		{
			float delta = player.Yaw - cameraYaw;
			delta = std::atan2(std::sin(delta), std::cos(delta));
			cameraYaw += delta * (1.0f - std::exp(-realDt * 1.6f));
		}

		if (player.Mode == PlayerMode::Air && player.AutoGlide)
		{
			// The grapnel launch: pull back and widen to sell the height.
			distance = 6.8f;
			fov = 72.0f;
			shoulder = 0.0f;
		}

		// Into and out of flight the framing eases slowly, so opening the wings is one long move.
		const float ease = player.Mode == PlayerMode::Glide || player.AutoGlide ? 2.2f : 4.0f;
		cameraDistance += (distance - cameraDistance) * (1.0f - std::exp(-realDt * ease));
		cameraFov += (fov - cameraFov) * (1.0f - std::exp(-realDt * ease));
		const glm::vec3 target = player.Position + glm::vec3(0.0f, height, 0.0f);

		// The pivot rides along with the hero (as far as he plausibly moved), then trails him by a
		// set fraction of his eased velocity: the same lag at 60 or 40 frames a second, so a dive
		// at 40 m/s never shudders as frame times wobble. A snap (a lunge, a respawn) still eases.
		if (cameraCut)
		{
			cameraPivot = target;
			cameraFollowed = target;
			cameraLagVelocity = glm::vec3(0.0f);
		}
		else
		{
			glm::vec3 moved = target - cameraFollowed;
			const float plausible = glm::length(player.Velocity) * realDt * 1.5f + 0.05f;

			if (glm::length(moved) > plausible)
			{
				moved *= plausible / glm::length(moved);
			}

			cameraPivot += moved;
			cameraFollowed = target;
			const glm::vec3 velocity = player.Mode == PlayerMode::Dead ? glm::vec3(0.0f) : player.Velocity;
			cameraLagVelocity += (velocity - cameraLagVelocity) * (1.0f - std::exp(-realDt * 5.0f));
			const bool flying = player.Mode == PlayerMode::Glide || player.Mode == PlayerMode::Grapple || player.Mode == PlayerMode::Air;
			const glm::vec3 wanted = target - cameraLagVelocity * (flying ? 0.05f : 0.03f);
			cameraPivot += (wanted - cameraPivot) * (1.0f - std::exp(-realDt * 9.0f));
		}
		const glm::vec3 look(-std::sin(cameraYaw) * std::cos(cameraPitch), std::sin(cameraPitch), -std::cos(cameraYaw) * std::cos(cameraPitch));
		const glm::vec3 side = Right(cameraYaw) * shoulder;
		glm::vec3 eye = cameraPivot - look * cameraDistance + side;
		const glm::vec3 toEye = eye - cameraPivot;
		const float wanted = glm::length(toEye);

		if (wanted > 0.01f)
		{
			// In front of a wall: in fast (a few hundredths of a second, never a one-frame pop),
			// back out slowly once it has passed.
			float allowed = wanted;

			if (const auto hit = Raycast(cameraPivot, toEye / wanted, wanted + 0.3f); hit && hit->Distance < wanted + 0.3f)
			{
				allowed = std::max(0.4f, hit->Distance - 0.3f);
			}

			if (cameraCut)
			{
				cameraHold = allowed;
			}
			else
			{
				cameraHold += (allowed - cameraHold) * (1.0f - std::exp(-realDt * (allowed < cameraHold ? 28.0f : 2.5f)));
			}

			eye = cameraPivot + toEye / wanted * std::min(wanted, cameraHold);

			// Squeezed between a wall and his back it goes up over his head, not into it.
			const float squeezed = 1.0f - Engine::Smooth01((std::min(wanted, cameraHold) - 0.8f) / 1.1f);

			if (squeezed > 0.0f)
			{
				const float rise = 1.0f * squeezed;
				const auto ceiling = Raycast(eye, glm::vec3(0.0f, 1.0f, 0.0f), rise + 0.3f);
				eye.y += ceiling ? std::clamp(ceiling->Distance - 0.3f, 0.0f, rise) : rise;
			}
		}

		// Never under the street or the sea: lifted quickly over a rooftop edge, let down gently.
		const float under = std::max(0.0f, GroundAt(*city, eye.x, eye.z, eye.y + 0.2f + cameraLift) + 0.3f - eye.y);
		cameraLift = cameraCut ? under : cameraLift + (under - cameraLift) * (1.0f - std::exp(-realDt * (under > cameraLift ? 22.0f : 4.0f)));
		eye.y += std::max(cameraLift, under - 0.25f);

		if (shake > 0.0f)
		{
			const float s = shake * shake * 0.18f;
			eye += glm::vec3(std::sin(realTime * 47.0f), std::sin(realTime * 61.0f + 1.0f), std::sin(realTime * 53.0f + 2.0f)) * s;
			shake = std::max(0.0f, shake - realDt * 2.2f);
		}

		if (rumble > 0.001f)
		{
			// A steady judder while reeling in or dive bombing (low and high frequencies mixed).
			const float r = rumble * 0.05f;
			eye += glm::vec3(std::sin(realTime * 31.0f) + 0.5f * std::sin(realTime * 77.0f), std::sin(realTime * 37.0f + 0.7f),
					   std::sin(realTime * 29.0f + 1.9f)) *
				r;
		}

		cameraEye = eye;
		auto& camera = cameras->GetCamera();
		camera.LookAt(eye, cameraPivot + side + look * 2.0f);
		camera.SetFieldOfView(std::clamp(cameraFov + fovKick + speedFeel * 9.0f, 30.0f, 100.0f));
		ApplyScreenJuice();

		if (cameraCut)
		{
			cameras->RequestCameraCut();
			cameraCut = false;
		}
	}

	void ManCatGame::ApplyScreenJuice()
	{
		auto* render = GetRenderServices();

		if (!render || !render->Settings)
		{
			return;
		}

		// Speed reads at the edges of the frame: a radial blur toward the hero (the middle of the
		// frame stays sharp), a touch of colour split, the corners closing in, and per-object
		// motion blur for thugs flying past and debris. Kicks punch on top for launches, boosts,
		// dive bombs, crits and finishers.
		auto& effects = render->Settings->Effects;
		const float edge = std::pow(speedFeel, 1.3f);
		effects.ZoomBlur = std::min(0.32f, edge * 0.16f + zoomKick * 0.14f);
		effects.ZoomCenter = { 0.5f, 0.52f };
		effects.ChromaticAberration = std::min(0.012f, 0.0006f + edge * 0.0016f + aberrationKick * 0.005f);
		effects.Flash = flash * 0.6f;
		effects.FlashColor = { flashColour.r, flashColour.g, flashColour.b };
		effects.Vignette = std::min(1.0f, 0.38f + 0.18f * edge + 0.12f * zoomKick + 0.25f * (slowLeft > 0.0f && slowScale < 0.5f ? 1.0f : 0.0f));
		// While a blow, a counter or a fast move plays, the shutter opens right up: fists, feet,
		// the cape and a thug flying off a hit smear across the frame in world space (each
		// skinned vertex streaks by its own motion), then it closes again for clean reads.
		const bool blow = player.Mode == PlayerMode::Fight && player.Kind != Player::Move::Hurt;
		const float speed = glm::length(player.Velocity);
		const float wanted = std::max(blow ? 1.0f : 0.0f, std::clamp((speed - 10.0f) / 14.0f, 0.0f, 0.7f));
		moveBlur += (wanted - moveBlur) * std::min(1.0f, (1.0f / 60.0f) * (wanted > moveBlur ? 30.0f : 6.0f));
		auto& blur = render->Settings->MotionBlur;
		blur.Enabled = true;
		blur.Mode = Swim::Render::MotionBlurMode::Objects;
		blur.CameraShare = 0.05f + 0.25f * edge;
		blur.Exposure = 0.5f + 0.5f * moveBlur;
		blur.Strength = 0.9f + 0.7f * moveBlur;
		blur.MaxBlur = 40.0f + 40.0f * moveBlur;
		blur.Samples = moveBlur > 0.1f ? 12u : 8u;
	}

	void ManCatGame::UpdateVision(float realDt)
	{
		visionBlend = std::clamp(visionBlend + (vision ? realDt : -realDt) * 3.0f, 0.0f, 1.0f);
		night.SetVision(*this, visionBlend);
		const auto outline = night.GetOutline();

		if (!outline)
		{
			return;
		}

		// The sonar: a strong sweep out from him as the vision comes on, then a softer ping
		// every few seconds.
		if (visionBlend > 0.01f)
		{
			constexpr float Period = 3.5f;
			const bool first = scanClock < Period;
			const float since = first ? scanClock : std::fmod(scanClock, Period);
			const float radius = since * (first ? 38.0f : 30.0f);
			const float fade = 1.0f - glm::smoothstep(35.0f, 75.0f, radius);
			night.SetScanPulse(player.Position + glm::vec3(0.0f, 1.0f, 0.0f), radius, (first ? 1.0f : 0.45f) * fade);
			scanClock += realDt;
		}
		else
		{
			scanClock = 0.0f;
			night.SetScanPulse(player.Position, -1.0f, 0.0f);
		}

		if (visionBlend <= 0.01f)
		{
			// Only the vision's own outlines (gel charges keep theirs).
			for (const std::uint32_t handle : visionHandles)
			{
				outline->Remove(handle);
			}

			visionHandles.clear();

			return;
		}

		// Every body as a glowing skeleton, through walls: red armed, amber unarmed, blue
		// unconscious; the chairs a thug could throw in green.
		static constexpr std::array<std::pair<Joint, Joint>, 18> Bones = { {
			{ Pelvis, Spine }, { Spine, Chest }, { Chest, Neck }, { Neck, Head }, { Chest, ArmL }, { ArmL, ForearmL }, { ForearmL, HandL }, { Chest, ArmR },
			{ ArmR, ForearmR }, { ForearmR, HandR }, { Pelvis, ThighL }, { ThighL, ShinL }, { ShinL, FootL }, { Pelvis, ThighR }, { ThighR, ShinR },
			{ ShinR, FootR }, { Pelvis, Pelvis }, { Head, Head },
		} };
		std::size_t used = 0;
		const auto set = [&](const Engine::Outline::Object& object)
		{
			if (used < visionHandles.size())
			{
				outline->Set(object, visionHandles[used]);
			}
			else
			{
				visionHandles.push_back(outline->Set(object));
			}

			++used;
		};

		// The nearest few dozen only: each skeleton is ray cast per pixel it covers.
		constexpr std::size_t MaxSkeletons = 24;
		std::vector<std::pair<float, std::size_t>> near;
		near.reserve(enemies.size());

		for (std::size_t i = 0; i < enemies.size(); ++i)
		{
			const float d = glm::length(enemies[i].Position - player.Position);

			if (d < 50.0f)
			{
				near.emplace_back(d, i);
			}
		}

		if (near.size() > MaxSkeletons)
		{
			std::nth_element(near.begin(), near.begin() + MaxSkeletons, near.end());
			near.resize(MaxSkeletons);
		}

		for (const auto& [distance, index] : near)
		{
			const Enemy& enemy = enemies[index];
			Engine::Outline::Object object;

			// A rod for every bone (thicker down the spine), a ball for the skull and the hips:
			// an x-ray of the skeleton, each shape ray cast per pixel it covers.
			const glm::mat4 world = ActorWorld(enemy);
			const auto joint = [&](Joint j) { return glm::vec3(world * enemy.Joints[j][3]); };

			for (const auto& [a, b] : Bones)
			{
				const glm::vec3 pa = joint(a);
				const glm::vec3 pb = joint(b);

				if (a == b)
				{
					const bool head = a == Head;
					object.Spheres.push_back({ { pa.x, pa.y + (head ? 0.1f : 0.0f), pa.z }, head ? 0.12f : 0.09f });
					continue;
				}

				const bool spine = (a == Pelvis && b == Spine) || (a == Spine && b == Chest);
				const float radius = spine ? 0.07f : (a == Chest || a == Neck ? 0.04f : 0.045f);
				object.Capsules.push_back({ { pa.x, pa.y, pa.z }, { pb.x, pb.y, pb.z }, radius });
			}

			glm::vec4 colour = enemy.Armed ? glm::vec4(1.0f, 0.18f, 0.12f, 1.0f) : glm::vec4(1.0f, 0.62f, 0.12f, 1.0f);

			if (!enemy.Alive())
			{
				colour = glm::vec4(0.25f, 0.55f, 1.0f, 1.0f);
			}
			else if (enemy.State == EnemyState::Down || enemy.State == EnemyState::Stunned || enemy.State == EnemyState::Frozen)
			{
				colour = glm::vec4(0.6f, 0.75f, 1.0f, 1.0f);
			}

			object.Color = { colour.r, colour.g, colour.b, 0.95f * visionBlend };
			object.Width = 2.0f;
			// The bones glow through: a broad rim fills each one, hottest at its edges.
			object.Rim = { colour.r, colour.g, colour.b, 1.7f * visionBlend };
			object.RimPower = 0.6f;
			object.HiddenOpacity = 1.0f;
			set(object);
		}

		for (const Chair& chair : chairs)
		{
			if (chair.Status != Chair::State::Resting || glm::length(chair.Position - player.Position) > 60.0f)
			{
				continue;
			}

			Engine::Outline::Object object;
			object.Boxes.push_back({ { -0.25f, 0.0f, -0.25f }, { 0.25f, 0.95f, 0.25f } });
			object.Transform = { 1, 0, 0, chair.Position.x, 0, 1, 0, chair.Position.y, 0, 0, 1, chair.Position.z };
			object.Color = { 0.3f, 1.0f, 0.45f, 0.8f * visionBlend };
			object.Width = 1.5f;
			object.HiddenOpacity = 0.6f;
			set(object);
		}

		while (visionHandles.size() > used)
		{
			outline->Remove(visionHandles.back());
			visionHandles.pop_back();
		}
	}

	void ManCatGame::UpdateWorld(float dt, float realDt)
	{
		const auto thunder = night.Update(*this, dt, cameraEye);

		if (thunder.Delay > 0.0f)
		{
			pending.push_back({ "thunder", thunder.Delay, thunder.Loudness, glm::vec3(0.0f), false });
		}

		if (effects)
		{
			effects->Update(dt, { cameraEye.x, cameraEye.y, cameraEye.z });
		}

		messageTime = std::max(0.0f, messageTime - realDt);
		critFlash = std::max(0.0f, critFlash - realDt * 2.5f);
		comboPulse = std::max(0.0f, comboPulse - realDt * 4.0f);
		bannerTime = std::max(0.0f, bannerTime - realDt);
		arenaBanner = std::max(0.0f, arenaBanner - realDt);
	}

	void ManCatGame::UpdateAudio(float dt, float realDt)
	{
		(void)dt;

		for (auto it = pending.begin(); it != pending.end();)
		{
			it->Delay -= realDt;

			if (it->Delay <= 0.0f)
			{
				if (it->Positional)
				{
					sounds.PlayAt(it->Name, it->Position, it->Volume);
				}
				else
				{
					sounds.Play(it->Name, it->Volume);
				}

				it = pending.erase(it);
			}
			else
			{
				++it;
			}
		}

		const float height = std::max(0.0f, player.Position.y);
		const float speed = glm::length(player.Velocity);
		const bool slow = slowLeft > 0.0f && slowScale < 0.6f;
		const float pitch = slow ? 0.7f : 1.0f;
		sounds.SetLoop(cityLoop, 0.45f * std::clamp(1.0f - height / 120.0f, 0.3f, 1.0f), pitch);
		// The wind is weather: a bed that grows with height, barely with speed.
		sounds.SetLoop(windLoop, std::clamp(0.08f + height / 160.0f + speed / 140.0f, 0.0f, 0.45f), 0.85f + std::min(speed, 30.0f) / 120.0f);
		// The rush of air past him: only moving fast through the air (a glide, a dive, the
		// grapnel, a boost), easing in and out, a little brighter the faster he goes.
		const bool airborne = player.Mode == PlayerMode::Glide || player.Mode == PlayerMode::Grapple || player.Mode == PlayerMode::Air ||
			player.Mode == PlayerMode::WallRun;
		// A glide always has some air on it; speed brings it up to a full rush.
		const float fast = std::clamp((speed - 6.0f) / 24.0f, 0.0f, 1.0f);
		const float floor = player.Mode == PlayerMode::Glide ? 0.2f : 0.0f;
		const float rushWanted = airborne ? std::max(floor, 0.8f * fast * fast * (3.0f - 2.0f * fast)) : 0.0f;
		rushLevel += (rushWanted - rushLevel) * std::min(1.0f, realDt * (rushWanted > rushLevel ? 2.5f : 4.0f));
		sounds.SetLoop(glideLoop, rushLevel, 0.85f + 0.3f * fast);

		// The fight score rises when a fight starts and falls away once it is won.
		const bool fight = activeArena >= 0 && arenas[std::size_t(activeArena)] == ArenaState::Active;
		fightMix = std::clamp(fightMix + (fight ? realDt / 1.2f : -realDt / 3.0f), 0.0f, 1.0f);
		duck = std::max(0.0f, duck - realDt * 0.8f);
		sounds.SetLoop(ambientMusic, 0.5f * (1.0f - fightMix) * (1.0f - duck), 1.0f);
		sounds.SetLoop(fightMusic, 0.62f * fightMix * (1.0f - 0.75f * duck), slow ? 0.94f : 1.0f);

		// Footsteps in the puddles.
		if (player.Mode == PlayerMode::Ground)
		{
			const float ground = glm::length(glm::vec2(player.Velocity.x, player.Velocity.z));

			if (ground > 1.0f)
			{
				stepTimer -= dt * (0.9f + ground * 0.28f);

				if (stepTimer <= 0.0f)
				{
					sounds.PlayAt("step", player.Position, std::clamp(0.4f + ground / 14.0f, 0.0f, 1.0f));
					stepTimer = 1.0f;
				}
			}
		}
	}

} // namespace ManCat

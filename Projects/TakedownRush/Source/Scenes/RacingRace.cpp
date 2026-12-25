#include "Scenes/RacingRace.h"
#include "Engine/Runtime/Volumes.h"
#include "Engine/Runtime/GameGraphics.h"

#include "Engine/Runtime/LoadingScreen.h"
#include "Engine/Runtime/ScreenSwipe.h"
#include "Racing/CourseFile.h"
#include "Racing/PreparedTrack.h"
#include "Racing/RaceLoadingCard.h"
#include "Racing/RaceCommands.h"
#include "Racing/RaceProgress.h"
#include "Racing/RaceSounds.h"

#include "Engine/Logging/Log.h"
#include "Engine/Components/Transform.h"
#include "Engine/Platform/FileSystem.h"
#include "Engine/Runtime/UiRuntime.h"
#include "Engine/Systems/Camera/CameraSystem.h"
#include "Engine/Systems/Renderer/Runtime/RenderServices.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <iostream>
#include <map>

namespace TakedownRush
{


	namespace
	{

		constexpr float LeastSeconds = 2.8f; // Long enough to see a shot, short enough not to wait.
		constexpr float AgainSeconds = 1.6f; // The same course again: it is there already.
		constexpr int SettleFrames = 12;
		const glm::vec3 ReelOrigin(9000.0f, 0.0f, 0.0f); // Its street runs along -Z, past the far hills of any course (TrackLand): under them no light gets in.

		// Where a car's boost comes out: its own pipes, or a pair low at the back.
		const std::vector<glm::vec3>& PipesOf(Engine::Scene& scene, const RaceCar& car)
		{
			static std::map<BodyStyle, std::vector<glm::vec3>> cache;
			const auto [found, added] = cache.try_emplace(car.Setup.Style);

			if (added)
			{
				found->second = GetCarModel(scene, car.Setup.Style).Exhausts;

				if (found->second.empty())
				{
					const glm::vec3 half = car.Tuning.HalfExtents;
					found->second = { { -half.x * 0.45f, -half.y * 0.6f, half.z }, { half.x * 0.45f, -half.y * 0.6f, half.z } };
				}
			}

			return found->second;
		}

	} // namespace

	int RacingRace::Init()
	{
		LoadTimer timer("race");
		look.Enter(*this);
		const Engine::GameGraphics::FrameScope graphics(*this);
		leaving = turning = false;
		started = false;
		resultsFor = 0.0f;
		stunt = -1;
		stuntClock = 0.0f;
		filmed = 0;
		run = {};
		Session& session = CurrentSession();
		session.HasResult = false;
		session.Standings.clear();
		session.Track = std::clamp(session.Track, 0, TrackCount - 1);
		session.Route = std::clamp(session.Route, 0, GetRouteCount(session.Track) - 1);

		Engine::ApplyVolume(*this);
		stage = Stage::Course;
		loadTime = 0.0f;
		shownFor = arriving = 0;
		settle = 0;
		auto* render = GetRenderServices();
		CourseLoader::Begin(*this, session.Track + session.Route * TrackCount);
		leastTime = CourseLoader::GetProgress() >= 1.0f ? AgainSeconds : LeastSeconds;

		if (!render || !render->HasRenderer())
		{
			// Nobody is watching: all of it at once.
			for (int guard = 0; stage != Stage::Racing && guard < 100000; ++guard)
			{
				Load(1.0f);
			}

			return 0;
		}

		reel.Build(*this, Showreel::Mode::Loading, ReelOrigin, session.CarType, session.Look, session.Track);

		if (render->Ui)
		{
			LoadingCard::Hold(*render->Ui, true);
			LoadingCard::SetBacking(!reel.Complete());
		}

		AttachMusic(*this);
		timer.Mark("reel");
		return 0;
	}

	void RacingRace::Load(float realDt)
	{
		auto* render = GetRenderServices();
		const bool shown = render && render->HasRenderer();
		loadTime += realDt;
		const Session& session = CurrentSession();
		const Stage was = stage;
		props.Update();
		const auto began = std::chrono::steady_clock::now();

		switch (stage)
		{
		case Stage::Course:
		{
			const bool vehicles = !shown || (VehicleContent::Update(*this) && VehicleContent::IsResident(*this));
			const bool ready = !shown || CourseLoader::Update(*this);

			// Entities can wait until the reel has had its moment; the work cannot be felt anyway.
			if (vehicles && ready)
			{
				course = CourseLoader::Take(*this, session.Track + session.Route * TrackCount);
				stage = Stage::Scenery;

				if (!course)
				{
					stage = Stage::Leaving; // Its files are missing or old: the console says which.
					DispatchCommand("load RacingMenu Racing menu");
				}
			}

			break;
		}
		case Stage::Scenery:
			if (course->Scenery.Spawn(*this, shown ? 0.003 : 1.0e9))
			{
				props.Start(*this, *course);
				stage = Stage::Grid;
			}

			break;
		case Stage::Grid:
			stage = race.StartGrid(*this, session, *course->Road) ? Stage::Traffic : stage;
			break;
		case Stage::Traffic:
			race.StartTraffic(*this);
			stage = Stage::Effects;
			break;
		case Stage::Effects:
			fx.Start(*this);
			drivers.Start();
			smash.Start(*this, course->Scenery);
			BuildPause(EventName(session) + " - " + course->Road->GetTheme().Name);
			stage = Stage::Settle;
			break;
		case Stage::Settle:
			if (++settle > SettleFrames && loadTime >= leastTime && !Engine::ScreenSwipe::Active() && props.IsReady())
			{
				stage = Stage::Leaving;
				Engine::ScreenSwipe::Cut(*this, [this] { Reveal(); });
			}

			break;
		default:
			break;
		}

		// What makes the reel stutter.
		if (Engine::Logging::GetDebugLevel() >= 2)
		{
			if (const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - began).count(); ms > 5.0)
			{
				Engine::Logging::WriteDeferred(Engine::Logging::Level::Debug, "[Racing] load stage " + std::to_string(static_cast<int>(was)) + " took " + std::to_string(ms) + " ms");
			}
		}

		if (!shown)
		{
			return;
		}

		LoadingCard::SetBacking(!reel.Complete());
		const float done = stage == Stage::Course ? 0.8f * CourseLoader::GetProgress() + 0.12f * (1.0f - std::exp(-loadTime * 0.5f)) : 0.9f + 0.02f * static_cast<float>(stage);
		LoadingCard::Update(*this, realDt, stage == Stage::Racing ? 1.0f : std::min(loadTime / leastTime, done), stage >= Stage::Settle, 1.0f);
	}

	// The cut: the reel goes, the race's own light, sound and camera come.
	void RacingRace::Reveal()
	{
		LoadTimer timer("cut to the race");
		reel.Destroy(*this);
		raceLook.Apply(*this, course->Road->GetTheme(), course->Scenery);
		audio.Start(*this, race);
		AttachMusic(*this);
		camera.Reset(*this, race);
		hud.Build(*this, race);

		if (auto* cameras = GetCameraSystem())
		{
			cameras->RequestCameraCut();
		}

		if (auto* render = GetRenderServices(); render && render->Ui)
		{
			LoadingCard::SetBacking(false);
			LoadingCard::Hold(*render->Ui, false);
		}

		stage = Stage::Racing;
		arriving = 3;
		started = true;
	}

	void RacingRace::Turn(std::function<void()> change)
	{
		turning = true;
		Engine::ScreenSwipe::Cut(*this,
			[this, change = std::move(change)]
			{
				turning = false;

				if (started) // Not left meanwhile.
				{
					change();
					arriving = 1;
				}
			});
	}

	void RacingRace::BuildPause(const std::string& title)
	{
		Engine::ApplyVolume(*this);
		const auto button = [](Engine::PausePage& page, const char* label, const char* detail, std::function<void()> press, std::function<std::string()> text = {})
		{
			Engine::PauseRow row;
			row.Label = label;
			row.Detail = detail;
			row.Press = std::move(press);
			row.Text = std::move(text);
			page.Rows.push_back(std::move(row));
		};
		const auto info = [](Engine::PausePage& page, const char* label, std::function<std::string()> text)
		{
			Engine::PauseRow row;
			row.Type = Engine::PauseRow::Kind::Info;
			row.Label = label;
			row.Text = std::move(text);
			page.Rows.push_back(std::move(row));
		};
		const auto ordinal = [](int place)
		{
			const char* suffix = (place % 100) / 10 == 1 ? "th" : place % 10 == 1 ? "st" : place % 10 == 2 ? "nd" : place % 10 == 3 ? "rd" : "th";
			return std::to_string(place) + suffix;
		};

		std::vector<Engine::PausePage> pages;
		Engine::PausePage racePage;
		racePage.Name = "RACE";
		button(racePage, "Resume", "Back on the gas.", [this] { pause.Close(*this); });
		button(racePage, "Restart race", "Same track, same rivals, from the grid.", [this, title] { pause.Leave(*this, "load RacingRace " + title); });
		button(racePage, "Racing menu", "Pick another event, track or car.", [this] { pause.Leave(*this, "load RacingMenu Racing menu"); });
		button(racePage, "Quit", "Leave Takedown Rush.", [this] { DispatchCommand("quit"); });
		info(racePage, "Position",
			[this, ordinal]
			{
				return race.Cars().empty() ? std::string("-") : ordinal(race.Player().Place) + " of " + std::to_string(race.Cars().size());
			});
		info(racePage, "Lap",
			[this]
			{
				return race.Cars().empty() || race.Laps() <= 0 || race.GetSession().Mode == TakedownRush::GameMode::RoadRage ? std::string("-") : std::to_string(race.LapOf(race.Player())) + " / " + std::to_string(race.Laps());
			});
		info(racePage, "Takedowns", [this] { return race.Cars().empty() ? std::string("0") : std::to_string(race.Player().Takedowns); });
		info(racePage, "Race time",
			[this]
			{
				const float t = std::max(0.0f, race.RaceTime());
				char text[32];
				std::snprintf(text, sizeof(text), "%d:%05.2f", static_cast<int>(t) / 60, std::fmod(t, 60.0f));
				return std::string(text);
			});
		pages.push_back(std::move(racePage));

		Engine::PausePage music;
		music.Name = "MUSIC";
		info(music, "Now playing", [] { return Music().NowPlaying().empty() ? std::string("-") : Music().NowPlaying(); });
		button(music, "Next song", "Skip to another track. In the race: RB, Tab or Y.", [] { Music().Skip(); });
		button(music, "Previous song", "Back to the song before. In the race: LB.", [] { Music().Previous(); });
		pages.push_back(std::move(music));

		pages.push_back(Engine::MakeGraphicsPage(TakedownRush::GraphicsSettings()));
		pages.push_back(Engine::MakeAudioPage(*this));

		Engine::PausePage controls;
		controls.Name = "CONTROLS";
		Engine::PauseRow vibration;
		vibration.Type = Engine::PauseRow::Kind::Slider;
		vibration.Label = "Controller vibration";
		vibration.Detail = "How hard the controller shakes in crashes, takedowns and landings.";
		vibration.Get = [] { return Vibration(); };
		vibration.Set = [](float value) { SetVibration(value); };
		vibration.Step = 0.1f;
		controls.Rows.push_back(std::move(vibration));
		const auto key = [&](const char* action, const char* keys)
		{
			Engine::PauseRow row;
			row.Type = Engine::PauseRow::Kind::Info;
			row.Label = action;
			row.Detail = keys;
			controls.Rows.push_back(std::move(row));
		};
		key("Accelerate", "W   /   RT");
		key("Brake  /  reverse", "S   /   B");
		key("Steer", "A D   /   left stick");
		key("Boost", "Space   /   A");
		key("Drift", "Shift   /   X");
		key("Look  /  look back", "Mouse   Q   /   right stick   R3");
		key("Camera", "C   /   Back");
		key("Wreck: detonate  /  respawn", "B   /   Y");
		key("Song", "Tab next   /   LB previous, RB next");
		pages.push_back(std::move(controls));

		pause.Build(*this, title, std::move(pages));
		pause.OnLeave = [this](std::function<void()> go)
		{
			leaving = true;
			Engine::ScreenSwipe::Cut(*this,
				[go = std::move(go)]
				{
					Engine::LoadingScreen::CoverAtOnce();
					go();
				});
		};
		pause.OnSound = [this](bool press) { RaceAudio::PlayUi(GetAudio(), press ? RaceSound::Select : RaceSound::Move, press ? 0.6f : 0.4f); };
	}

	void RacingRace::LogEvent(const RaceEvent& event)
	{
		const auto& cars = race.Cars();
		const auto name = [&](int car) { return car >= 0 && car < static_cast<int>(cars.size()) ? cars[static_cast<std::size_t>(car)].Setup.Name : std::string("-"); };
		const bool mine = event.Car == race.PlayerIndex();

		switch (event.Kind)
		{
		case RaceEventKind::Takedown:
			++run.Takedowns;
			break;
		case RaceEventKind::Wrecked:
			(mine ? run.PlayerWrecks : run.CpuWrecks) += 1;
			run.WallWrecks += event.Cause == WreckCause::Wall ? 1 : 0;
			run.TrafficWrecks += event.Cause == WreckCause::Traffic ? 1 : 0;
			break;
		case RaceEventKind::TrafficCheck:
			run.TrafficChecks += mine ? 1 : 0;
			break;
		case RaceEventKind::NearMiss:
			run.NearMisses += mine ? 1 : 0;
			break;
		case RaceEventKind::Respawn:
			run.Respawns += 1;
			break;
		default:
			break;
		}

		if (RaceLogLevel() < 1)
		{
			return;
		}

		const char* what = nullptr;

		switch (event.Kind)
		{
		case RaceEventKind::Go:
			what = "GO";
			break;
		case RaceEventKind::Takedown:
			what = "takedown";
			break;
		case RaceEventKind::Revenge:
			what = "revenge";
			break;
		case RaceEventKind::Wrecked:
			what = "wrecked";
			break;
		case RaceEventKind::Lap:
			what = mine ? "lap" : nullptr;
			break;
		case RaceEventKind::Eliminated:
			what = "eliminated";
			break;
		case RaceEventKind::Finished:
			what = "finished";
			break;
		case RaceEventKind::Totalled:
			what = "totalled";
			break;
		case RaceEventKind::CrashBreaker:
			what = "crash breaker";
			break;
		case RaceEventKind::TargetReached:
			what = "target reached";
			break;
		default:
			break;
		}

		if (what)
		{
			char line[256];
			std::snprintf(line, sizeof(line), "[Racing] %7.2f  %-14s %-6s -> %-6s value %.1f cause %d", race.RaceTime(), what, name(event.Car).c_str(),
				name(event.Other).c_str(), event.Value, static_cast<int>(event.Cause));
			std::cout << line << '\n';
		}
	}

	void RacingRace::LogStatus(float realDt)
	{
		++run.Frames;
		run.FrameSeconds += realDt;
		run.WorstFrame = race.Phase() == RacePhase::Racing ? std::max(run.WorstFrame, realDt) : run.WorstFrame;

		if (RaceLogLevel() >= 3 && race.Phase() == RacePhase::Racing)
		{
			// The frame time against the place on the course: where a course is slow.
			++run.PaceFrames;
			run.PaceSeconds += realDt;

			if (run.PaceSeconds >= 1.0)
			{
				char pace[96];
				std::snprintf(pace, sizeof(pace), "[Racing] pace %5.0f m  road %d  %.2f ms", race.Player().MainDistance, race.Player().Location.Path, run.PaceSeconds * 1000.0 / run.PaceFrames);
				std::cout << pace << '\n';
				run.PaceFrames = 0;
				run.PaceSeconds = 0.0;
			}
		}

		if (RaceLogLevel() < 2 || race.Phase() != RacePhase::Racing || race.RaceTime() < run.NextReport)
		{
			return;
		}

		run.NextReport += 10.0f;
		const RaceCar& me = race.Player();
		char line[320];
		std::snprintf(line, sizeof(line),
			"[Racing] %7.2f  place %d/%zu lap %d progress %.0f m  %.0f km/h boost %.2f  takedowns %d wrecks %d  traffic %d  fps %.0f worst %.1f ms",
			race.RaceTime(), me.Place, race.Cars().size(), race.LapOf(me), me.Progress, me.Speed() * 3.6f, me.Boost, me.Takedowns, me.Wrecks,
			static_cast<int>(race.GetTraffic().Cars().size()), run.Frames / std::max(run.FrameSeconds, 1e-3), run.WorstFrame * 1000.0f);
		std::cout << line << '\n';

		// Where the rivals are: gap to the player (m) and the rubber band's pace.
		std::cout << "[Racing]          gaps";

		for (const RaceCar& car : race.Cars())
		{
			if (&car != &me)
			{
				std::snprintf(line, sizeof(line), "  %s %+.0f x%.2f", car.Setup.Name.c_str(), car.Progress - me.Progress, car.GetPace());
				std::cout << line;
			}
		}

		std::cout << '\n';
		run.Frames = 0;
		run.FrameSeconds = 0.0;
		run.WorstFrame = 0.0f;
	}

	void RacingRace::LogResults()
	{
		if (run.Logged || RaceLogLevel() < 1)
		{
			return;
		}

		run.Logged = true;
		const Session& session = CurrentSession();
		std::cout << "[Racing] RESULT " << ModeName(race.GetSession().Mode) << " on " << course->Road->GetTheme().Name << " (route " << session.Route << "): " << session.ResultHeadline << " place "
				  << session.ResultPlace << " time " << FormatTime(race.RaceTime()) << '\n';
		std::cout << "[Racing]   player wrecks " << run.PlayerWrecks << ", cpu wrecks " << run.CpuWrecks << " (wall " << run.WallWrecks << ", traffic "
				  << run.TrafficWrecks << "), takedowns " << run.Takedowns << ", respawns " << run.Respawns << ", traffic checks " << run.TrafficChecks
				  << ", near misses " << run.NearMisses << '\n';
		int place = 1;

		for (const PodiumEntry& entry : session.Standings)
		{
			std::cout << "[Racing]   " << place++ << ". " << entry.Name << "  " << (entry.Time > 0.0f ? FormatTime(entry.Time) : "--") << "  takedowns "
					  << entry.Takedowns << '\n';
		}
	}

	void RacingRace::HandleEvent(const RaceEvent& event)
	{
		LogEvent(event);
		hud.OnEvent(event, race);
		audio.OnEvent(event, race);
		camera.OnEvent(*this, event, race);

		if (auto* controls = GetInputSystem())
		{
			rumble.OnEvent(*controls, event, race.PlayerIndex(), race.Player());
		}

		const auto& cars = race.Cars();
		const RaceCar* car = event.Car >= 0 && event.Car < static_cast<int>(cars.size()) ? &cars[static_cast<std::size_t>(event.Car)] : nullptr;

		if (event.Kind == RaceEventKind::Takedown && event.Car == race.PlayerIndex() && event.Other >= 0 && event.Other < static_cast<int>(cars.size()))
		{
			const glm::vec3 at = cars[static_cast<std::size_t>(event.Other)].Position;

			for (const TakedownRush::TargetSpot& spot : course->Scenery.Extras().Targets)
			{
				if (glm::distance(at, spot.At) < TakedownRush::TargetSpot::Reach)
				{
					targetHits.push_back({ spot.Id, spot.Name });
					break;
				}
			}
		}

		jumpLanded = jumpLanded || (event.Kind == RaceEventKind::StuntDone && event.Car == race.PlayerIndex());

		switch (event.Kind)
		{
		case RaceEventKind::Impact:
			fx.Sparks(event.Position, glm::vec3(0.0f, 1.0f, 0.0f), 0.3f + event.Value, car ? car->Velocity : glm::vec3(0.0f));

			// A hard knock the player is in: a big shower of streaks over the contact.
			if (car && (event.Car == race.PlayerIndex() || event.Other == race.PlayerIndex()) && event.Value >= 0.45f)
			{
				fx.Burst(event.Position, car->Velocity, event.Value);
			}

			break;
		case RaceEventKind::Shunt:
		case RaceEventKind::Takedown:
		case RaceEventKind::TrafficCheck:
			if (car)
			{
				// Metal on metal: a shower off the contact, thrown along with the car (it used to
				// be left hanging in the air behind a car doing 200 km/h).
				const glm::vec3 up(0.0f, 1.0f, 0.0f);
				fx.Sparks(event.Position, glm::normalize(car->Right() * (sparkSide = -sparkSide) + up * 1.2f), event.Kind == RaceEventKind::Takedown ? 1.6f : 1.1f,
					car->Velocity);
				fx.Burst(event.Position, car->Velocity, event.Kind == RaceEventKind::Takedown ? 1.4f : (event.Kind == RaceEventKind::Shunt ? 1.0f : 0.8f));
			}

			break;
		case RaceEventKind::Scrape:
			if (car)
			{
				fx.Sparks(event.Position, -car->Forward() * 0.6f + glm::vec3(0.0f, 0.5f, 0.0f), 0.35f);
			}

			break;
		case RaceEventKind::Wrecked:
			if (car)
			{
				const float strength = std::clamp(glm::length(car->PreStepVelocity) / 40.0f, 0.4f, 1.0f);
				fx.Crash(event.Position, car->PreStepVelocity, strength, false); // The fire comes a moment later: WreckFires.

				// The big ones throw the driver out through the screen.
				const float speed = glm::length(car->PreStepVelocity);

				if (ThrownDrivers() && (speed > 25.0f || (event.Cause == WreckCause::Takedown && speed > 15.0f)) && glm::distance(car->Position, camera.Position()) < 220.0f)
				{
					drivers.Eject(*this, *car);

					if (RaceLogLevel() >= 2)
					{
						std::cout << "[Racing] driver thrown from " << car->Setup.Name << " at " << speed << " m/s, " << drivers.Count() << " out" << std::endl;
					}
				}
			}

			break;
		case RaceEventKind::Totalled:
			if (car)
			{
				fx.Crash(car->Position, car->Velocity, 1.0f, true);
			}

			break;
		case RaceEventKind::CrashBreaker:
			// The blast: a fireball and a ring of debris thrown out to the reach of it.
			fx.Crash(event.Position, glm::vec3(0.0f), 1.0f, true);
			fx.Burst(event.Position, glm::vec3(0.0f), 1.6f);

			for (int k = 0; k < 6; ++k)
			{
				const float a = static_cast<float>(k) * 1.0472f;
				const glm::vec3 out(std::cos(a), 0.0f, std::sin(a));
				fx.Crash(event.Position + out * 3.5f + glm::vec3(0.0f, 0.6f, 0.0f), out * 18.0f, 0.7f, k % 2 == 0);
			}

			break;
		default:
			break;
		}
	}

	void RacingRace::SmashThings(float dt)
	{
		const int track = race.GetSession().Track;
		const auto count = [&](TakedownRush::Find what)
		{
			const TakedownRush::FindCount c = TakedownRush::CountFinds(track, what);
			return std::to_string(c.Found) + " OF " + std::to_string(c.Total) + (TakedownRush::MapComplete(track) ? "  -  MAP COMPLETE: NEW PAINT IN THE GARAGE" : "");
		};

		for (const TakedownRush::SmashHit& hit : smash.Update(*this, course->Scenery, race, dt))
		{
			const bool mine = hit.Car == race.PlayerIndex();
			const bool board = hit.Kind == TakedownRush::LooseKind::Board;

			if (mine && TakedownRush::RaceLogLevel() > 0)
			{
				std::cout << "[Racing] smashed " << static_cast<int>(hit.Kind) << (board ? " billboard " + std::to_string(hit.Board) : "") << " at " << race.Time() << '\n';
			}

			if (glm::distance(hit.At, camera.Position()) < 160.0f)
			{
				TakedownRush::SceneryBurst dust;
				dust.Kind = TakedownRush::SceneryBurst::Dust;
				dust.Position = hit.At;
				dust.Velocity = hit.Velocity * 0.45f + glm::vec3(0.0f, 1.5f, 0.0f);
				dust.Size = board ? 0.9f : 0.6f;
				fx.Show(dust);
				audio.Smashed(hit.At, hit.Kind, mine);
			}

			if (mine)
			{
				// Every one is worth boost, and one after another is worth more.
				smashRun = race.Time() - smashedAt < 2.5f ? smashRun + 1 : 1;
				smashedAt = race.Time();
				race.Player().AddBoost(board ? 0.15f : 0.05f + 0.01f * static_cast<float>(std::min(smashRun - 1, 5)));

				if (!board)
				{
					hud.Found(smashRun > 1 ? "SMASH x" + std::to_string(smashRun) : "SMASH!", "+BOOST", false);
				}
			}

			if (mine && board)
			{
				const bool first = TakedownRush::MarkFound(track, TakedownRush::Find::Board, hit.Board);
				hud.Found("BILLBOARD SMASHED", first ? count(TakedownRush::Find::Board) : "+BOOST", first);
			}
		}

		for (const TakedownRush::TargetHit& hit : std::exchange(targetHits, {}))
		{
			const bool first = TakedownRush::MarkFound(track, TakedownRush::Find::Target, hit.Spot);
			race.Player().Boost = std::min(race.Player().Boost + 0.15f, 1.0f);
			hud.Found("SIGNATURE TAKEDOWN", hit.Name + (first ? "  -  " + count(TakedownRush::Find::Target) : ""), first);
		}

		if (std::exchange(jumpLanded, false) && TakedownRush::MarkFound(track, TakedownRush::Find::Jump, 0))
		{
			hud.Found("BIG JUMP LANDED", count(TakedownRush::Find::Jump), true);
		}
	}

	void RacingRace::BurnThings()
	{
		// The nearest of what burns all race long.
		constexpr float InSight = 240.0f;
		constexpr std::size_t Most = 14;
		const glm::vec3 eye = camera.Position();
		std::vector<std::pair<float, std::size_t>> near;
		const auto& fires = course->Scenery.Data().Fires;

		for (std::size_t k = 0; k < fires.size(); ++k)
		{
			if (const float d = glm::distance(eye, glm::vec3(fires[k])); d < InSight)
			{
				near.push_back({ d, k });
			}
		}

		std::sort(near.begin(), near.end());
		near.resize(std::min(near.size(), Most));

		for (const auto& [distance, k] : near)
		{
			const glm::vec4& fire = fires[k];
			fx.Flame(glm::vec3(fire), fire.w, fire.w * 0.42f, static_cast<float>(k) * 5.7f, 1.15f);

			if (k % 3 == 0)
			{
				fx.BlackSmoke(glm::vec3(fire) + glm::vec3(0.0f, fire.w * 0.7f, 0.0f), fire.w * 4.0f, fire.w * 0.5f, 0.8f, static_cast<float>(k) * 3.1f);
			}
		}
	}

	void RacingRace::PlayStunts(float dt)
	{
		constexpr float Over = 10.0f;
		const TakedownRush::Track& track = *course->Road;
		const RaceCar& me = race.Player();

		if (stunt >= 0)
		{
			stuntClock += dt;

			if (stuntClock > Over)
			{
				stunt = -1;
			}
		}

		if (me.Location.Valid && me.Location.Path == 0 && !me.Wrecked && (stunt < 0 || stuntClock < 0.0f))
		{
			const auto& stunts = track.GetStunts();

			for (std::size_t k = 0; k < stunts.size(); ++k)
			{
				const float length = track.GetLength();
				const float left = std::fmod(stunts[k].Lip - me.Location.Along + length, length);
				// Nobody comes over the lip slower than this (the run-up sees to it).
				const float clock = -left / std::max(me.ForwardSpeed, 52.0f);

				const float start = course->Scenery.ShowStart(static_cast<int>(k)) - 0.3f;

				if (clock > start)
				{
					// Always from its beginning: whoever is there late (or starts here again after a
					// crash) sees it hurry, never stand in the middle of the sky at once.
					stuntClock = stunt < 0 ? start : stuntClock + dt * (std::clamp(1.0f + (clock - stuntClock) * 1.6f, 0.3f, 4.0f) - 1.0f);
					stunt = static_cast<int>(k);
				}
			}
		}

		if (stunt >= 0)
		{
			course->Scenery.Show(stunt, stuntClock);

			// racing_film: eight pictures of the show as the player sees it.
			constexpr float Moments[] = { -1.6f, -0.9f, -0.3f, 0.08f, 0.22f, 0.4f, 0.6f, 0.8f, 1.3f };

			if (const std::string& to = TakedownRush::FilmFolder(); !to.empty() && filmed <= static_cast<int>(std::size(Moments)))
			{
				if (filmed == static_cast<int>(std::size(Moments)))
				{
					filmed = stuntClock > 1.6f ? filmed + 1 : filmed;

					if (stuntClock > 1.6f)
					{
						DispatchCommand("quit");
					}
				}
				else if (stuntClock >= Moments[filmed])
				{
					DispatchCommand("capture " + to + "_" + std::to_string(filmed++) + ".ppm");
				}
			}
		}

		for (const TakedownRush::SceneryBurst& burst : course->Scenery.TakeBursts())
		{
			fx.Show(burst);
			audio.Show(burst);
		}
	}

	void RacingRace::CarEffects(float dt)
	{
		const glm::vec3 eye = camera.Position();
		const float wet = raceLook.Wetness();

		// Windows that broke since last frame.
		for (RaceCar& car : race.Cars())
		{
			if (car.GlassBits.empty())
			{
				continue;
			}

			if (glm::distance(car.Position, eye) < 160.0f)
			{
				const std::size_t stride = car.GlassBits.size() / 40 + 1;

				for (std::size_t i = 0; i < car.GlassBits.size(); i += stride)
				{
					const GlassBit& bit = car.GlassBits[i];
					fx.GlassShard(bit.Position, bit.Velocity, bit.Size, static_cast<std::uint32_t>(2 + stride));
				}
			}

			car.GlassBits.clear();
		}

		// Boost flames sit on the body as it is shown (leaning on its springs), pipe by pipe.
		for (std::size_t i = 0; i < race.Cars().size(); ++i)
		{
			const RaceCar& car = race.Cars()[i];
			const bool near = !car.Eliminated && !car.Wrecked && glm::distance(car.Position, eye) < 160.0f;

			if (GetRegistry().valid(car.BodyEntity))
			{
				const auto& shown = GetRegistry().get<Engine::Transform>(car.BodyEntity);

				// A little haze right behind the pipes, most when they burn.
				if (near && Engine::GameGraphics::EffectsLevel() > 0 && glm::distance(car.Position, eye) < 60.0f)
				{
					const glm::vec3 back = shown.GetRotation() * glm::vec3(0.0f, 0.0f, 1.0f);

					for (const glm::vec3& pipe : PipesOf(*this, car))
					{
						fx.Heat(shown.GetPosition() + shown.GetRotation() * pipe + back * 0.22f + glm::vec3(0.0f, 0.05f, 0.0f), car.Boosting ? 0.30f : 0.22f, car.Boosting ? 0.35f : 0.2f);
					}
				}

				fx.BoostFlame(*this, static_cast<int>(i), PipesOf(*this, car), shown.GetPosition(), shown.GetRotation(), near && car.Boosting, eye, dt);
			}
		}

		for (const RaceCar& car : race.Cars())
		{
			if (car.Eliminated || glm::distance(car.Position, eye) > 140.0f)
			{
				continue;
			}

			const glm::vec3 forward = car.Forward();
			const glm::vec3 rear = car.Position - forward * car.Tuning.HalfExtents.z * 0.8f - car.Up() * car.Tuning.HalfExtents.y * 0.7f;
			const float speed = car.Speed();

			if (car.Grounded && !car.Wrecked)
			{
				const float slip = std::abs(car.SlipAngle);

				if ((car.Drifting || slip > 0.22f) && speed > 7.0f)
				{
					fx.TyreSmoke(rear, car.Velocity, std::clamp(slip * 2.2f, 0.3f, 1.0f), dt);
				}

				if (wet > 0.15f && speed > 12.0f)
				{
					fx.Spray(rear, car.Velocity, std::clamp(wet * speed / 55.0f, 0.0f, 1.0f), dt);
				}
			}

			if (car.JustLanded && car.LastAirTime > 0.3f)
			{
				fx.Sparks(car.Position - car.Up() * car.Tuning.HalfExtents.y, glm::vec3(0.0f, 0.4f, 0.0f) - forward, 0.4f);
			}
		}
	}

	void RacingRace::Update(double dt)
	{
		const Engine::GameGraphics::FrameScope graphics(*this);
		const float realDt = static_cast<float>(GetTime().RealDelta);
		Engine::ScreenSwipe::Update(*this, realDt);

		if (!started)
		{
			if (++shownFor >= 3 && (reel.Complete() || shownFor > 20))
			{
				Engine::ScreenSwipe::Arrive(*this);
			}

			const float reelDt = std::min(realDt, 0.05f);
			Music().Update();
			input.Poll(*this, realDt);

			if (input.Pressed(Pad::Skip))
			{
				Music().Skip();
			}

			if (input.Pressed(Pad::SongPrev))
			{
				Music().Previous();
			}

			reel.Update(*this, reelDt, true);
			Load(reelDt);
			return;
		}

		if (arriving > 0 && --arriving == 0)
		{
			Engine::ScreenSwipe::Arrive(*this);
		}

		const float simDt = static_cast<float>(dt);
		input.Poll(*this, realDt);
		const bool paused = pause.Update(*this, input, realDt);
		hud.Cover(paused);
		audio.SetPaused(paused || leaving || GetExecutionState() != Engine::EngineState::Playing);
		Music().Update();

		if (paused)
		{
			return; // The pause screen's MUSIC page changes the songs.
		}

		// Test runs (racing_breaker_test): wreck the autopilot car once, with a rival close by
		// when possible, and set it off shortly after.
		if (const float at = TakedownRush::BreakerTestTime(); at > 0.0f && race.GetSession().Autopilot && race.Phase() == TakedownRush::RacePhase::Racing)
		{
			if (!breakerTested && race.RaceTime() > at)
			{
				breakerTested = true;
				race.WreckPlayer(*this);
			}

			if (race.BreakerReady() && race.Player().WreckTime > 0.6f)
			{
				race.Detonate();
			}
		}

		if (TakedownRush::TakeWreck())
		{
			race.WreckPlayer(*this);
		}

		// Crash breaker: B sets the wreck off, Y (also the next-song button) respawns.
		const bool breaker = race.BreakerOn();

		if (breaker)
		{
			if (input.Pressed(Pad::Detonate) && race.BreakerReady())
			{
				race.Detonate();
			}

			if (input.Pressed(Pad::Respawn))
			{
				race.RequestRespawn();
			}
		}

		if (input.Pressed(Pad::Skip) && !(breaker && input.Pressed(Pad::Respawn)))
		{
			Music().Skip();
		}

		if (input.Pressed(Pad::SongPrev))
		{
			Music().Previous();
		}

		camera.Update(*this, race, realDt, input.Camera(), fx.Shake());
		wreckRight = breaker ? camera.ScreenRight() : glm::vec3(0.0f);

		for (const RaceEvent& event : race.TakeEvents())
		{
			HandleEvent(event);
		}

		race.FollowData();
		race.Present(*this, static_cast<float>(GetTime().Alpha), simDt);
		BurnThings();
		CarEffects(simDt);
		wreckFires.Update(*this, race, fx, camera.Position(), simDt);
		SmashThings(simDt);
		raceLook.Update(*this, simDt);
		PlayStunts(simDt);
		course->Scenery.Animate(*this, simDt);
		fx.Update(simDt, camera.Position());
		drivers.Update(*this, simDt);

		const RaceCar& me = race.Player();
		const float air = me.Grounded || me.Wrecked ? 0.0f : std::clamp((me.AirTime - 0.06f) / 0.12f, 0.0f, 1.0f);
		audio.Update(realDt, race, camera.Position(), camera.Enclosure(), air, camera.SlowMotion());

		if (auto* controls = GetInputSystem())
		{
			rumble.Update(*controls, me, realDt);
		}


		const auto shot = camera.GetShot();
		const bool cinematic = shot == RaceCamera::Shot::Crash || shot == RaceCamera::Shot::Takedown || shot == RaceCamera::Shot::Finish;
		hud.Update(*this, race, realDt, cinematic, Music().NowPlaying());
		LogStatus(realDt);

		// Test runs never hang: an autopilot event that runs too long ends.
		if (race.GetSession().Autopilot && race.RaceTime() > 480.0f && !leaving)
		{
			std::cout << "[Racing] TIMEOUT after " << race.RaceTime() << " s, place " << race.Player().Place << '\n';
			leaving = true;
			Engine::ScreenSwipe::Go(*this, "load RacingPodium Podium");
		}

		// The results, then the podium.
		if (hud.ResultsDue() && !turning && !leaving)
		{
			Turn([this] { hud.ShowResults(*this, race); });
		}

		if (hud.ResultsShown() && !turning && !leaving)
		{
			resultsFor += realDt;
			const bool autopilot = race.GetSession().Autopilot;

			if ((resultsFor > 0.6f && input.Pressed(Pad::Confirm)) || (autopilot && resultsFor > 5.0f) || resultsFor > 45.0f)
			{
				RaceAudio::PlayUi(GetAudio(), RaceSound::Select);
				race.SettleResults();
				LogResults();
				Session& session = CurrentSession();

				if (session.Cup.On && !hud.CupShown() && !session.Cup.Last())
				{
					// The points first.
					ScoreRace(session);
					Turn([this] { hud.ShowCup(*this); });
					resultsFor = 0.0f;
				}
				else if (session.Cup.On && !session.Cup.Last())
				{
					leaving = true;
					NextRace(session);
					Engine::ScreenSwipe::Go(*this, "load RacingRace");
				}
				else
				{
					if (session.Cup.On)
					{
						CrownChampion(session);
					}

					leaving = true;
					Engine::ScreenSwipe::Go(*this, "load RacingPodium Podium");
				}
			}
		}
	}

	void RacingRace::FixedUpdate(unsigned int tickThisSecond)
	{
		(void)tickThisSecond;

		if (!started)
		{
			// Behind the loading screen the grid settles on its springs.
			if (stage > Stage::Traffic)
			{
				race.FixedStep(*this, static_cast<float>(GetTime().FixedDelta), {});
			}

			return;
		}

		TakedownRush::DriveInput drive = input.Drive();
		drive.WreckRight = wreckRight;
		race.FixedStep(*this, static_cast<float>(GetTime().FixedDelta), drive);
	}

	int RacingRace::Exit()
	{
		if (auto* render = GetRenderServices(); render && render->Ui && !started)
		{
			LoadingCard::Hold(*render->Ui, false);
		}

		reel.Destroy(*this);

		if (started)
		{
			hud.Destroy(*this);
			camera.Release(*this);
			audio.Stop();
			raceLook.Remove(*this);
		}

		started = false;
		smash.Stop(*this);
		drivers.Stop(*this);
		wreckFires.Clear(*this);
		fx.Stop(*this);
		race.Stop(*this);
		props.Stop();

		if (course)
		{
			course->Scenery.Destroy(*this);
		}

		pause.Reset();
		look.Leave(*this);
		// The race holds a pointer to the track; it goes last (and stays loaded, for a restart).
		if (course)
		{
			CourseLoader::Keep(std::move(course));
		}

		return 0;
	}

} // namespace TakedownRush

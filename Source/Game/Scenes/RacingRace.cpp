#include "Game/Scenes/RacingRace.h"

#include "Game/DemoMenu.h"
#include "Game/Racing/RaceCommands.h"
#include "Game/Racing/RaceSounds.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <iostream>

namespace Game
{

	using namespace Racing;

	int RacingRace::Init()
	{
		look.Enter(*this);
		leaving = false;
		started = false;
		resultsFor = 0.0f;
		run = {};
		Session& session = CurrentSession();
		session.HasResult = false;
		session.Standings.clear();
		session.Track = std::clamp(session.Track, 0, TrackCount - 1);

		track = std::make_unique<Track>();
		track->Generate(GetTrackTheme(session.Track));
		scenery.Build(*this, *track, session.Track);
		raceLook.Apply(*this, track->GetTheme(), scenery);
		race.Start(*this, session, *track);
		fx.Start(*this);
		drivers.Start(*this);
		audio.Start(*this, race);
		Music().Attach(*this);
		camera.Reset(*this, race);
		hud.Build(*this, race);
		BuildPauseMenu(pause, *this, std::string(ModeName(session.Mode)) + " - " + track->GetTheme().Name,
			{ "Accelerate: W / RT     Brake & reverse: S / B     Steer: A D / left stick",
				"Boost: Space / RB     Drift: Shift / X     Look: mouse / right stick     Look back: Q / LB",
				"Camera: C / Back     Next song: Tab / LT / Y" },
			"RacingMenu", "Racing menu");
		started = true;
		return 0;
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
		std::cout << "[Racing] RESULT " << ModeName(race.GetSession().Mode) << " on " << track->GetTheme().Name << ": " << session.ResultHeadline << " place "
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
		const auto& cars = race.Cars();
		const RaceCar* car = event.Car >= 0 && event.Car < static_cast<int>(cars.size()) ? &cars[static_cast<std::size_t>(event.Car)] : nullptr;

		switch (event.Kind)
		{
		case RaceEventKind::Impact:
			fx.Sparks(event.Position, glm::vec3(0.0f, 1.0f, 0.0f), 0.3f + event.Value);
			break;
		case RaceEventKind::Shunt:
		case RaceEventKind::Takedown:
		case RaceEventKind::TrafficCheck:
			if (car)
			{
				// Metal on metal: a shower off the contact, thrown along with the car.
				fx.Sparks(event.Position, glm::normalize(car->Velocity * 0.03f + glm::vec3(0.0f, 1.0f, 0.0f)), event.Kind == RaceEventKind::Takedown ? 1.5f : 0.9f);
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
				fx.Crash(event.Position, car->PreStepVelocity, strength, strength > 0.8f || event.Cause == WreckCause::Takedown);

				// The big ones throw the driver out through the screen.
				const float speed = glm::length(car->PreStepVelocity);

				if ((speed > 25.0f || (event.Cause == WreckCause::Takedown && speed > 15.0f)) && glm::distance(car->Position, camera.Position()) < 220.0f)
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
		default:
			break;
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

			if (car.Boosting && !car.Wrecked)
			{
				fx.BoostFlame(car.Position - forward * (car.Tuning.HalfExtents.z + 0.15f) - car.Up() * car.Tuning.HalfExtents.y * 0.3f, -forward, dt);
			}

			if (car.JustLanded && car.LastAirTime > 0.3f)
			{
				fx.Sparks(car.Position - car.Up() * car.Tuning.HalfExtents.y, glm::vec3(0.0f, 0.4f, 0.0f) - forward, 0.4f);
			}
		}
	}

	void RacingRace::Update(double dt)
	{
		if (!started)
		{
			return;
		}

		const float realDt = static_cast<float>(GetTime().RealDelta);
		const float simDt = static_cast<float>(dt);
		const bool paused = pause.Update(*this);
		input.Poll(*this, realDt);
		Music().Update();

		if (paused)
		{
			return;
		}

		if (input.Pressed(Pad::Pause))
		{
			pause.Open(*this);
			return;
		}

		if (input.Pressed(Pad::Skip))
		{
			Music().Skip();
		}

		camera.Update(*this, race, realDt, input.Camera(), fx.Shake());

		for (const RaceEvent& event : race.TakeEvents())
		{
			HandleEvent(event);
		}

		race.Present(*this, static_cast<float>(GetTime().Alpha), simDt);
		CarEffects(simDt);
		raceLook.Update(*this, simDt);
		fx.Update(simDt, camera.Position());
		drivers.Update(*this, simDt);

		const RaceCar& me = race.Player();
		const float air = me.Grounded || me.Wrecked ? 0.0f : std::clamp((me.AirTime - 0.06f) / 0.12f, 0.0f, 1.0f);
		audio.Update(realDt, race, camera.Enclosure(), air, camera.SlowMotion());

		const auto shot = camera.GetShot();
		const bool cinematic = shot == RaceCamera::Shot::Crash || shot == RaceCamera::Shot::Takedown || shot == RaceCamera::Shot::Finish;
		hud.Update(*this, race, realDt, cinematic, Music().NowPlaying(), Music().SinceChange());
		LogStatus(realDt);

		// Test runs never hang: an autopilot event that runs too long ends.
		if (race.GetSession().Autopilot && race.RaceTime() > 480.0f && !leaving)
		{
			std::cout << "[Racing] TIMEOUT after " << race.RaceTime() << " s, place " << race.Player().Place << '\n';
			leaving = true;
			DispatchCommand("load RacingPodium Podium");
		}

		// The results, then the podium.
		if (hud.ResultsShown() && !leaving)
		{
			LogResults();
			resultsFor += realDt;
			const bool autopilot = race.GetSession().Autopilot;

			if ((resultsFor > 0.6f && input.Pressed(Pad::Confirm)) || (autopilot && resultsFor > 5.0f) || resultsFor > 45.0f)
			{
				leaving = true;
				RaceAudio::PlayUi(GetAudio(), RaceSound::Select);
				DispatchCommand("load RacingPodium Podium");
			}
		}
	}

	void RacingRace::FixedUpdate(unsigned int tickThisSecond)
	{
		(void)tickThisSecond;

		if (!started)
		{
			return;
		}

		race.FixedStep(*this, static_cast<float>(GetTime().FixedDelta), input.Drive());
	}

	int RacingRace::Exit()
	{
		started = false;
		hud.Destroy(*this);
		camera.Release(*this);
		audio.Stop();
		drivers.Stop(*this);
		fx.Stop(*this);
		race.Stop(*this);
		raceLook.Remove(*this);
		scenery.Destroy(*this);
		pause.Reset();
		look.Leave(*this);
		// The race holds a pointer to the track; it goes last.
		track.reset();
		return 0;
	}

} // namespace Game

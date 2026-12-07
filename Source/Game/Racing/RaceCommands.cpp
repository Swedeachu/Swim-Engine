#include "Game/Racing/RaceCommands.h"

#include "Engine/Commands/CommandRegistry.h"
#include "Game/Racing/RaceAudio.h"
#include "Game/Racing/RaceTypes.h"
#include "Game/Racing/Track.h"

#include <algorithm>
#include <iostream>
#include <string>

namespace Game::Racing
{

	namespace
	{

		Swim::Commands::ConsoleVariable* logLevel = nullptr;
		Swim::Commands::ConsoleVariable* chain = nullptr;
		Swim::Commands::ConsoleVariable* breakerTest = nullptr;
		Swim::Commands::ConsoleVariable* lookStyle = nullptr;
		Swim::Commands::ConsoleVariable* driftAssist = nullptr;

		int Number(const std::vector<std::string>& arguments, std::size_t index, int fallback)
		{
			if (index >= arguments.size())
			{
				return fallback;
			}

			try
			{
				return std::stoi(arguments[index]);
			}
			catch (...)
			{
				return fallback;
			}
		}

		GameMode ParseMode(const std::string& text, GameMode fallback)
		{
			std::string lower = text;
			std::transform(lower.begin(), lower.end(), lower.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });

			if (lower == "race")
			{
				return GameMode::Race;
			}

			if (lower == "roadrage" || lower == "rage")
			{
				return GameMode::RoadRage;
			}

			if (lower == "eliminator" || lower == "elim")
			{
				return GameMode::Eliminator;
			}

			return fallback;
		}

	} // namespace

	int RaceLogLevel() { return logLevel ? static_cast<int>(logLevel->GetInt()) : 0; }

	bool ChainRuns() { return chain && chain->GetBool(); }

	float BreakerTestTime() { return breakerTest ? static_cast<float>(breakerTest->GetInt()) : 0.0f; }

	int RaceLookStyle() { return lookStyle ? static_cast<int>(lookStyle->GetInt()) : 0; }

	int DriftAssistLevel() { return driftAssist ? std::clamp(static_cast<int>(driftAssist->GetInt()), 0, 3) : 1; }

	void SetDriftAssistLevel(int level)
	{
		if (driftAssist)
		{
			driftAssist->SetInt(((level % 4) + 4) % 4);
		}
	}

	float DriftAssistStrength()
	{
		constexpr float strengths[] = { 0.0f, 0.35f, 0.65f, 1.0f };
		return strengths[DriftAssistLevel()];
	}

	const char* DriftAssistName(int level)
	{
		constexpr const char* names[] = { "OFF", "LOW", "MEDIUM", "STRONG" };
		return names[std::clamp(level, 0, 3)];
	}

	void RegisterRaceCommands(Swim::Commands::CommandRegistry& commands)
	{
		logLevel = &commands.AddInt("racing_log", 0, 0, 2, "Takedown Rush race reports on stdout (1 events and results, 2 also every 10 s)", "Racing");
		if (!commands.FindVariable("racing_look"))
		{
			lookStyle = &commands.AddInt("racing_look", 0, 0, 2,
				"Takedown Rush picture: 0 PS2/PS3 console (sharp, glowing), 1 soft TV (380 lines, composite bleed), 2 blocky pixels", "Racing",
				Swim::Commands::VariableFlags::Saved);
		}
		else
		{
			lookStyle = commands.FindVariable("racing_look");
		}

		driftAssist = commands.FindVariable("racing_drift_assist_level");

		if (!driftAssist)
		{
			driftAssist = &commands.AddInt("racing_drift_assist_level", 1, 0, 3,
				"Takedown Rush drift assist: 0 off, 1 low, 2 medium, 3 strong. Only through corners: a drift into a bend follows it and keeps off the "
				"walls (the player still sets the angle)",
				"Racing", Swim::Commands::VariableFlags::Saved);
		}

		chain = &commands.AddBool("racing_chain", false, "Autopilot runs go on to the next track and mode after the podium", "Racing");
		breakerTest = &commands.AddInt("racing_breaker_test", 0, 0, 600,
			"Test runs: wreck the autopilot player this many race seconds in and set off its crash breaker (0 off)", "Racing");

		if (!commands.FindVariable("racing_music_folder"))
		{
			commands.AddString("racing_music_folder", DefaultMusicFolder().string(), "Folder the racing game streams its music from (shuffled)", "Racing",
				Swim::Commands::VariableFlags::Saved);
		}

		commands.Register({ "racing_race", "Starts a Takedown Rush event", "Racing", "[track 0-9] [race|roadrage|eliminator] [autopilot 0/1] [opponents] [traffic 0-2] [car type]" },
			[&commands](const std::vector<std::string>& arguments)
			{
				Session& session = CurrentSession();
				session.Track = std::clamp(Number(arguments, 0, session.Track), 0, TrackCount - 1);
				session.Mode = arguments.size() > 1 ? ParseMode(arguments[1], session.Mode) : session.Mode;
				session.Autopilot = Number(arguments, 2, session.Autopilot ? 1 : 0) != 0;
				session.Opponents = std::clamp(Number(arguments, 3, session.Opponents), 1, 7);
				session.TrafficDensity = static_cast<float>(std::clamp(Number(arguments, 4, static_cast<int>(session.TrafficDensity + 0.5f)), 0, 2));
				if (arguments.size() > 5)
				{
					session.CarType = std::clamp(Number(arguments, 5, session.CarType), 0, CarTypeCount - 1);
					session.Stats = GetCarType(session.CarType).Stats;
				}

				session.Seed = static_cast<std::uint32_t>(session.Track * 7919 + static_cast<int>(session.Mode) * 104729 + 17);
				std::cout << "[Racing] " << ModeName(session.Mode) << " on " << GetTrackTheme(session.Track).Name << (session.Autopilot ? " (autopilot)" : "")
						  << '\n';
				commands.ParseAndDispatch(std::string("load RacingRace ") + ModeName(session.Mode));
			});

		commands.Register({ "racing_next_song", "Skips to the next song", "Racing", "" }, [](const std::vector<std::string>&) { Music().Skip(); });
	}

} // namespace Game::Racing

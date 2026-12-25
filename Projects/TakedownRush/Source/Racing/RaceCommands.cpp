#include "Racing/RaceCommands.h"
#include "Engine/Runtime/GameGraphics.h"

#include "Engine/Commands/CommandRegistry.h"
#include "Racing/CourseFile.h"
#include "Racing/PreparedTrack.h"
#include "Racing/RaceInput.h"
#include "Racing/RaceAudio.h"
#include "Racing/RaceProgress.h"
#include "Racing/RaceTypes.h"
#include "Scenes/RacingTour.h"
#include "Racing/Track.h"

#include <algorithm>
#include <iostream>
#include <string>
#include <utility>

namespace TakedownRush
{

	namespace
	{

		Swim::Commands::ConsoleVariable* logLevel = nullptr;
		Swim::Commands::ConsoleVariable* chain = nullptr;
		Swim::Commands::ConsoleVariable* ragdolls = nullptr;
		Swim::Commands::ConsoleVariable* breakerTest = nullptr;
		Swim::Commands::ConsoleVariable* boostTest = nullptr;
		Swim::Commands::ConsoleVariable* ramTest = nullptr;
		Swim::Commands::ConsoleVariable* reelShot = nullptr;
		Swim::Commands::ConsoleVariable* lookStyle = nullptr;
		Swim::Commands::ConsoleVariable* driftAssist = nullptr;
		Swim::Commands::CommandRegistry* registry = nullptr;
		bool wreckNow = false;	// racing_wreck, the same.
		std::optional<CalloutLine> calloutLine;
		std::optional<Pad> press;
		bool raceStart = false; // racing_start, not taken yet.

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

	std::optional<Pad> TakePress() { return std::exchange(press, std::nullopt); }

	std::optional<CalloutLine> TakeCallout() { return std::exchange(calloutLine, std::nullopt); }

	bool TakeWreck() { return std::exchange(wreckNow, false); }

	bool TakeRaceStart() { return std::exchange(raceStart, false); }

	bool ChainRuns() { return chain && chain->GetBool(); }

	bool ThrownDrivers() { return ragdolls && ragdolls->GetBool(); }

	int ReelShot() { return reelShot ? static_cast<int>(reelShot->GetInt()) : -1; }
	int RamTest() { return ramTest ? static_cast<int>(ramTest->GetInt()) : 0; }

	bool BoostTest() { return boostTest && boostTest->GetInt() != 0; }

	float BreakerTestTime() { return breakerTest ? static_cast<float>(breakerTest->GetInt()) : 0.0f; }

	namespace
	{
		std::string menuPage;
		std::optional<std::pair<int, int>> pausePage;
	}

	namespace
	{
		std::string filmFolder;
	}

	const std::string& FilmFolder() { return filmFolder; }

	std::string TakeMenuPage() { return std::exchange(menuPage, {}); }

	std::optional<std::pair<int, int>> TakePausePage() { return std::exchange(pausePage, std::nullopt); }

	int RaceLookStyle()
	{
		// The picture setting both games share, or this game's older racing_look.
		switch (Engine::GameGraphics::GetPicture())
		{
		case Engine::GameGraphics::Picture::Television: return 1;
		case Engine::GameGraphics::Picture::Pixels: return 2;
		default: return lookStyle ? static_cast<int>(lookStyle->GetInt()) : 0;
		}
	}

	int DriftAssistLevel() { return driftAssist ? std::clamp(static_cast<int>(driftAssist->GetInt()), 0, 3) : 1; }

	void SetDriftAssistLevel(int level)
	{
		if (driftAssist)
		{
			driftAssist->SetInt(((level % 4) + 4) % 4);
		}
	}

	float Vibration()
	{
		const auto* variable = registry ? registry->FindVariable("input_rumble") : nullptr;
		return variable ? std::clamp(static_cast<float>(variable->GetFloat()), 0.0f, 1.0f) : 1.0f;
	}

	void SetVibration(float value)
	{
		if (auto* variable = registry ? registry->FindVariable("input_rumble") : nullptr)
		{
			variable->SetFloat(std::clamp(value, 0.0f, 1.0f));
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

	Engine::GameGraphics::Game& GraphicsSettings()
	{
		static Engine::GameGraphics::Game& settings = Engine::GameGraphics::GetGame("racing_", "Takedown Rush");
		return settings;
	}

	void RegisterRaceCommands(Swim::Commands::CommandRegistry& commands)
	{
		registry = &commands;
		Engine::GameGraphics::RegisterCommands(commands, GraphicsSettings());
		logLevel = &commands.AddInt("racing_log", 0, 0, 3, "Takedown Rush race reports on stdout (1 events and results, 2 also every 10 s, 3 also the frame time by place)", "Racing");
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

		RegisterProgress(commands);
		driftAssist = commands.FindVariable("racing_drift_assist_level");

		if (!driftAssist)
		{
			driftAssist = &commands.AddInt("racing_drift_assist_level", 1, 0, 3,
				"Takedown Rush drift assist: 0 off, 1 low, 2 medium, 3 strong. Only through corners: a drift into a bend follows it and keeps off the "
				"walls (the player still sets the angle)",
				"Racing", Swim::Commands::VariableFlags::Saved);
		}

		ragdolls = &commands.AddBool("racing_ragdolls", false, "Takedown Rush: hard crashes throw the driver out", "Racing");
		chain = &commands.AddBool("racing_chain", false, "Autopilot runs go on to the next track and mode after the podium", "Racing");
		boostTest = &commands.AddInt("racing_boost_test", 0, 0, 1, "Test runs: the autopilot player boosts all the way", "Racing");
		ramTest = &commands.AddInt("racing_ram_test", 0, 0, 5,
			"Test runs: the autopilot player drives at every bus and truck (2: off centre; 3: at wall ends instead; 4: leans on the barriers, every step reported; 5: at billboards, carts and stalls)", "Racing");
		reelShot = &commands.AddInt("racing_reel_shot", -1, -1, 8, "Pictures: hold the loading reel to one camera (0 front, 1 side, 3 low rear, 4 orbit, 5 wheel, 8 close; -1 mixed)", "Racing");
		breakerTest = &commands.AddInt("racing_breaker_test", 0, 0, 600,
			"Test runs: wreck the autopilot player this many race seconds in and set off its crash breaker (0 off)", "Racing");

		Music().SetDefaultFolder("racing_music_folder", DefaultMusicFolder());

		if (!commands.FindVariable("racing_music_folder"))
		{
			commands.AddString("racing_music_folder", DefaultMusicFolder().string(), "Folder the racing game streams its music from (shuffled)", "Racing",
				Swim::Commands::VariableFlags::Saved);
		}

		commands.Register({ "racing_race", "Starts a Takedown Rush event", "Racing", "[course 0-29: track + 10 x route] [race|roadrage|eliminator] [autopilot 0/1] [opponents] [traffic 0-2] [car type]" },
			[&commands](const std::vector<std::string>& arguments)
			{
				Session& session = CurrentSession();
				{
					// 10 and up: the other way round course 0 and up.
					const int course = std::clamp(Number(arguments, 0, session.Track), 0, CourseCount - 1);
					session.Track = course % TrackCount;
					session.Route = std::min(course / TrackCount, GetRouteCount(session.Track) - 1);
				}
				session.Cup.On = false;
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

		commands.Register({ "racing_cup", "Starts a Takedown Rush Grand Prix", "Racing", "[races 1-10] [one|random] [autopilot 0/1] [laps] [track 0-9]" },
			[&commands](const std::vector<std::string>& arguments)
			{
				Session& session = CurrentSession();
				session.Cup.Races = Number(arguments, 0, 3);
				session.Cup.Where = arguments.size() > 1 && arguments[1] == "one" ? GrandPrix::Venue::OneMap : GrandPrix::Venue::Random;
				session.Autopilot = Number(arguments, 2, 0) != 0;
				session.Laps = std::clamp(Number(arguments, 3, session.Laps), 1, 9);
				session.Cup.Picks[0].Track = std::clamp(Number(arguments, 4, 0), 0, TrackCount - 1);
				StartCup(session, 4711u);
				commands.ParseAndDispatch("load RacingRace Grand Prix");
			});

		commands.Register({ "racing_film", "Takes pictures of the player's next stunt jump in a race, start to finish, then quits", "Racing", "<path and prefix>" },
			[](const std::vector<std::string>& arguments) { filmFolder = arguments.empty() ? "" : arguments[0]; });

		commands.Register({ "racing_tour", "Photographs a Takedown Rush course from the air, the road, its sides and its shortcuts, for checking it", "Racing",
							  "<track 0-9> <folder> [all|air|road|side|shortcuts|forks|roads|stunts|tunnels|photo] [quit]" },
			[&commands](const std::vector<std::string>& arguments)
			{
				RacingTour::Request& next = RacingTour::Next();
				next = {};
				next.Track = std::clamp(Number(arguments, 0, 0), 0, CourseCount - 1);
				next.Folder = arguments.size() > 1 ? arguments[1] : "";
				next.Set = arguments.size() > 2 ? arguments[2] : "all";
				next.Quit = !arguments.empty() && arguments.back() == "quit";
				commands.ParseAndDispatch("load RacingTour");
			});

		commands.Register({ "racing_view", "Stands on a Takedown Rush course without a race", "Racing",
							  "<track 0-9> <metres along> [height] [yaw] [pitch] [metres right]" },
			[&commands](const std::vector<std::string>& arguments)
			{
				RacingTour::Request& next = RacingTour::Next();
				next = {};
				next.Track = std::clamp(Number(arguments, 0, 0), 0, CourseCount - 1);
				next.Set = "at";

				for (std::size_t i = 1; i < arguments.size(); ++i)
				{
					next.Set += " " + arguments[i];
				}

				commands.ParseAndDispatch("load RacingTour");
			});

		commands.Register({ "racing_garage", "Opens the garage", "Racing", "[car 0-9] [paint 0-21] [finish -1..7] [accents 0-5] [accent paint -1..21] [wheels -1..6]" },
			[&commands](const std::vector<std::string>& arguments)
			{
				Session& session = CurrentSession();
				session.CarType = std::clamp(Number(arguments, 0, session.CarType), 0, CarTypeCount - 1);
				session.Stats = GetCarType(session.CarType).Stats;
				CarLook& look = session.Look;
				look.Paint = std::clamp(Number(arguments, 1, look.Paint), 0, PaintCount + WonPaintCount - 1);
				look.Finish = std::clamp(Number(arguments, 2, look.Finish), -1, static_cast<int>(PaintFinish::Count) - 1);
				look.Accents = static_cast<CarAccents>(std::clamp(Number(arguments, 3, static_cast<int>(look.Accents)), 0, static_cast<int>(CarAccents::Count) - 1));
				look.AccentPaint = std::clamp(Number(arguments, 4, look.AccentPaint), -1, PaintCount + WonPaintCount - 1);
				look.Rims = std::clamp(Number(arguments, 5, look.Rims), -1, static_cast<int>(RimColor::Count) - 1);
				menuPage = "car";
				commands.ParseAndDispatch("load RacingMenu Takedown Rush");
			});

		commands.Register({ "racing_menu", "Opens a page of the menu", "Racing", "[main|cup|track|event|car|options|graphics|audio] [track 0-9]" },
			[&commands](const std::vector<std::string>& arguments)
			{
				menuPage = arguments.empty() ? "main" : arguments[0];

				if (menuPage == "cup")
				{
					CurrentSession().Cup.On = true;
					DefaultPicks(CurrentSession().Cup);
				}

				CurrentSession().Track = std::clamp(Number(arguments, 1, CurrentSession().Track), 0, TrackCount - 1);
				commands.ParseAndDispatch("load RacingMenu Takedown Rush");
			});

		commands.Register({ "racing_pause", "Opens a page of the pause screen in a race", "Racing", "[page 0-4] [row]" },
			[](const std::vector<std::string>& arguments) { pausePage = std::pair(Number(arguments, 0, 0), Number(arguments, 1, 0)); });
		commands.Register({ "racing_start", "Presses START RACE in the menu, for test runs", "Racing", "" }, [](const std::vector<std::string>&) { raceStart = true; });
		commands.Register({ "racing_wreck", "Wrecks the player's car, for test runs", "Racing", "" }, [](const std::vector<std::string>&) { wreckNow = true; });
		commands.Register({ "racing_press", "Presses a button of the menus, for test runs", "Racing", "<confirm|back|up|down|left|right|pause>" },
			[](const std::vector<std::string>& arguments)
			{
				constexpr std::pair<const char*, Pad> pads[] = { { "confirm", Pad::Confirm }, { "back", Pad::Back }, { "up", Pad::Up }, { "down", Pad::Down }, { "left", Pad::Left },
					{ "right", Pad::Right }, { "pause", Pad::Pause } };

				for (const auto& [name, pad] : pads)
				{
					if (!arguments.empty() && arguments[0] == name)
					{
						press = pad;
					}
				}
			});
		commands.Register({ "racing_callout", "Shows a line in the middle of the race, for checking its banner", "Racing", "<size, 80 the usual> <text> [/ smaller text]" },
			[](const std::vector<std::string>& arguments)
			{
				CalloutLine line;
				line.Size = static_cast<float>(std::clamp(Number(arguments, 0, 80), 20, 120));
				std::string* part = &line.Text;

				for (std::size_t i = 1; i < arguments.size(); ++i)
				{
					if (arguments[i] == "/")
					{
						part = &line.Under;
						continue;
					}

					*part += (part->empty() ? "" : " ") + arguments[i];
				}

				calloutLine = std::move(line);
			});
		commands.Register({ "racing_podium", "Opens the podium, with the last race's winners or made-up ones", "Racing", "" },
			[&commands](const std::vector<std::string>&)
			{
				Session& session = CurrentSession();

				if (session.Standings.empty())
				{
					const BodyStyle styles[] = { BodyStyle::Coupe, BodyStyle::Muscle, BodyStyle::Hatch };

					for (int i = 0; i < 3; ++i)
					{
						PodiumEntry entry;
						entry.Name = i == 0 ? "YOU" : "RIVAL " + std::to_string(i);
						entry.Player = i == 0;
						entry.Style = styles[i];
						entry.Time = 141.2f + 2.3f * static_cast<float>(i);
						session.Standings.push_back(entry);
					}
				}

				commands.ParseAndDispatch("load RacingPodium");
			});

		commands.Register({ "racing_reload", "Reads the courses and cars again (Projects/TakedownRush), for the next race or racing_view", "Racing", "" },
			[](const std::vector<std::string>&)
			{
				CourseLoader::Reload();
			});

		commands.Register({ "racing_next_song", "Skips to the next song", "Racing", "" }, [](const std::vector<std::string>&) { Music().Skip(); });
	}

} // namespace TakedownRush

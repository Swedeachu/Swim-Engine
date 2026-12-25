#include "StrikersCommands.h"

#include "Engine/Commands/CommandRegistry.h"
#include "Engine/Commands/ConsoleVariable.h"
#include "StrikersSession.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <iostream>
#include <utility>
#include <vector>

namespace SuperStrikers
{

	namespace
	{

		const Swim::Commands::ConsoleVariable* logLevel = nullptr;
		Swim::Commands::ConsoleVariable* rumble = nullptr;
		std::string menuPage;

		using Arguments = std::vector<std::string>;

		int Number(const Arguments& arguments, std::size_t index, int otherwise)
		{
			if (index >= arguments.size())
			{
				return otherwise;
			}

			char* end = nullptr;
			const long value = std::strtol(arguments[index].c_str(), &end, 10);
			return end == arguments[index].c_str() ? otherwise : static_cast<int>(std::clamp(value, -1000000000L, 1000000000L));
		}

		std::string Plain(std::string_view text)
		{
			std::string out;

			for (const char c : text)
			{
				if (std::isalnum(static_cast<unsigned char>(c)))
				{
					out += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
				}
			}

			return out;
		}

		// A number, or the start of any of the names an entry goes by.
		template <typename Names> int Find(const Arguments& arguments, std::size_t index, int otherwise, int count, Names&& names)
		{
			if (index >= arguments.size())
			{
				return otherwise;
			}

			if (const std::string wanted = Plain(arguments[index]); !wanted.empty() && !std::isdigit(static_cast<unsigned char>(wanted[0])))
			{
				for (int i = 0; i < count; ++i)
				{
					for (const char* name : names(i))
					{
						if (Plain(name).starts_with(wanted))
						{
							return i;
						}
					}
				}

				return otherwise;
			}

			const int value = Number(arguments, index, otherwise);
			return value >= 0 && value < count ? value : otherwise;
		}

		int Team(const Arguments& arguments, std::size_t index, int otherwise)
		{
			return Find(arguments, index, otherwise, TeamCount, [](int i) { return std::vector<const char*>{ GetTeam(i).Name, GetTeam(i).Short, GetTeam(i).Captain }; });
		}

		int Ground(const Arguments& arguments, std::size_t index, int otherwise)
		{
			return Find(arguments, index, otherwise, StadiumCount, [](int i) { return std::vector<const char*>{ GetStadium(i).Name }; });
		}

		void Pair(Session& session, const Arguments& arguments)
		{
			session.Home = Team(arguments, 0, session.Home);
			session.Away = Team(arguments, 1, session.Away);

			// Its own twin is only who was asked for.
			if (session.Home == session.Away && arguments.size() == 1)
			{
				session.Away = (session.Home + 1) % TeamCount;
			}

			session.Stadium = Ground(arguments, 2, session.Stadium);
			session.CupFixture = -1;
			session.Seed = static_cast<std::uint32_t>(session.Home * 7919 + session.Away * 104729 + 17);
		}

		void Announce(const Session& session, const char* what)
		{
			const auto sides = SidesOf(session.Home, session.Away);
			std::cout << "[Strikers] " << what << ": " << GetTeam(sides[0]).Name << " - " << GetTeam(sides[1]).Name << '\n';
		}

	} // namespace

	int LogLevel() { return logLevel ? static_cast<int>(logLevel->GetInt()) : 0; }

	std::string TakeMenuPage() { return std::exchange(menuPage, {}); }

	float Rumble() { return rumble ? static_cast<float>(rumble->GetFloat()) : 0.0f; }

	void SetRumble(float strength)
	{
		if (rumble)
		{
			rumble->SetFloat(strength);
		}
	}

	void SetMenuPage(std::string page) { menuPage = std::move(page); }

	void RegisterCommands(Swim::Commands::CommandRegistry& commands)
	{
		constexpr const char* Category = "Strikers";
		RegisterSession(commands);
		rumble = commands.FindVariable("input_rumble");
		logLevel = &commands.AddInt("strikers_log", 0, 0, 3, "Super Strikers reports on stdout: 1 results, 2 what the game decides, 3 every event", Category);

		commands.Register({ "strikers_match", "Starts a Super Strikers match", Category, "[home] [away] [stadium] [autopilot 0/1] [preset] [minutes]" },
			[&commands](const Arguments& arguments)
			{
				Session& session = CurrentSession();
				session.Mode = PlayMode::Exhibition;
				Pair(session, arguments);
				session.PlayerAway = false;
				session.Autopilot = Number(arguments, 3, 0) != 0;
				const auto presets = Presets();

				if (const int preset = Find(arguments, 4, -1, static_cast<int>(presets.size()), [&](int i) { return std::vector<const char*>{ presets[static_cast<std::size_t>(i)].Name }; }); preset >= 0)
				{
					session.PresetIndex = preset;
					presets[static_cast<std::size_t>(preset)].Apply(session.Rules, session.Tune);
				}

				session.Rules.Minutes = std::clamp(Number(arguments, 5, session.Rules.Minutes), 1, 20);
				Announce(session, "match");
				commands.ParseAndDispatch("load StrikersMatch Super Strikers");
			});

		commands.Register({ "strikers_watch", "Computer against computer in Super Strikers, as a broadcast", Category, "[home] [away] [stadium] [minutes]" },
			[&commands](const Arguments& arguments)
			{
				Session& session = CurrentSession();
				session.Mode = PlayMode::Watch;
				session.Autopilot = false;
				Pair(session, arguments);
				session.Rules.Minutes = std::clamp(Number(arguments, 3, session.Rules.Minutes), 1, 20);
				Announce(session, "watching");
				commands.ParseAndDispatch("load StrikersMatch Super Strikers");
			});

		commands.Register({ "strikers_arena", "Training against the keeper in Super Strikers", Category, "[captain] [drill 0-3] [stadium]" },
			[&commands](const Arguments& arguments)
			{
				Session& session = CurrentSession();
				session.Mode = PlayMode::Arena;
				session.Home = Team(arguments, 0, session.Home);
				session.Drill = static_cast<ArenaDrill>(std::clamp(Number(arguments, 1, static_cast<int>(session.Drill)), 0, 3));
				session.Stadium = Ground(arguments, 2, session.Stadium);
				session.Autopilot = false;
				commands.ParseAndDispatch("load StrikersMatch Super Strikers");
			});

		commands.Register({ "strikers_cup", "Starts a Super Strikers cup and shows its page", Category, "[format 0-3: four, eight, groups, league] [team, or -1 to watch] [minutes] [seed]" },
			[&commands](const Arguments& arguments)
			{
				Session& session = CurrentSession();
				const auto format = static_cast<CupFormat>(std::clamp(Number(arguments, 0, 1), 0, 3));
				const int player = Number(arguments, 1, 0) == -1 ? -1 : Team(arguments, 1, session.Home);
				session.CupMinutes = std::clamp(Number(arguments, 2, session.CupMinutes), 0, 20);
				session.Cup.Start(format, player, static_cast<std::uint32_t>(Number(arguments, 3, 4711)));
				session.CupFixture = -1;
				session.Autopilot = false;
				SaveSession();
				menuPage = "board";
				commands.ParseAndDispatch("load StrikersMenu Super Strikers");
			});

		commands.Register({ "strikers_menu", "Opens Super Strikers' menu", Category, "[page]" },
			[&commands](const Arguments& arguments)
			{
				menuPage = arguments.empty() ? "main" : arguments[0];
				commands.ParseAndDispatch("load StrikersMenu Super Strikers");
			});

		commands.Register({ "strikers_results", "Plays a Super Strikers match out unseen and shows its results", Category, "[home] [away] [seed]" },
			[&commands](const Arguments& arguments)
			{
				Session& session = CurrentSession();
				session.Mode = PlayMode::Exhibition;
				Pair(session, arguments);
				session.Seed = static_cast<std::uint32_t>(Number(arguments, 2, 17));
				MatchSetup setup = MakeSetup(session);
				setup.Controls = { Control::Computer, Control::Computer };
				setup.Fast = true;
				Match match(setup);
				PlayOut(match);
				session.HasResult = true;
				session.ResultTeams = setup.Teams;
				session.ResultScore = match.Score();
				session.ResultStats = { match.Stats(0), match.Stats(1) };
				session.ResultGoals = match.Goals();
				session.ResultWinner = match.Winner();
				session.ResultSuddenDeath = match.View().Half >= 3;
				session.ResultBest = match.Best();
				std::cout << "[Strikers] " << GetTeam(setup.Teams[0]).Name << ' ' << session.ResultScore[0] << " - " << session.ResultScore[1] << ' ' << GetTeam(setup.Teams[1]).Name << '\n';
				commands.ParseAndDispatch("load StrikersResults Super Strikers");
			});
	}

} // namespace SuperStrikers

#include "StrikersSession.h"

#include "Engine/Commands/CommandRegistry.h"
#include "Engine/Commands/ConsoleVariable.h"
#include "StrikersBindings.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

namespace SuperStrikers
{

	namespace
	{

		using Swim::Commands::ConsoleVariable;
		using Swim::Commands::VariableFlags;

		constexpr const char* Category = "Strikers";

		struct Variables
		{
			ConsoleVariable* Rules = nullptr;
			ConsoleVariable* Tuning = nullptr;
			ConsoleVariable* Weather = nullptr;
			ConsoleVariable* Options = nullptr;
			ConsoleVariable* Cup = nullptr;
			ConsoleVariable* Career = nullptr;
			ConsoleVariable* Controls = nullptr;
			bool Saving = false; // Writing them is not reading them.
		};

		Variables variables;
		Career career;

		// Whole numbers one after another; anything else ends the list.
		std::vector<long> Numbers(std::string_view text)
		{
			std::vector<long> values;
			const std::string copy(text);
			const char* at = copy.c_str();

			while (values.size() < 64)
			{
				char* end = nullptr;
				const long value = std::strtol(at, &end, 10);

				if (end == at)
				{
					break;
				}

				values.push_back(std::clamp(value, -2000000000L, 2000000000L));
				at = end;
			}

			return values;
		}

		// Sets `value` from the number at `index`, kept between low and high; missing ones change nothing.
		template <typename T> void Take(const std::vector<long>& numbers, std::size_t index, T& value, long low, long high)
		{
			if (index < numbers.size())
			{
				value = static_cast<T>(std::clamp(numbers[index], low, high));
			}
		}

		std::string SaveOptions(const Session& s)
		{
			const std::vector<int> values = { s.Home, s.Away, s.PlayerAway, s.Manager, s.Stadium, s.PresetIndex, static_cast<int>(s.Drill), static_cast<int>(s.Music), s.MusicFromStadium, s.Replays,
				s.Prompts, s.PowerBar, s.Commentary, s.CupMinutes, static_cast<int>(s.CameraShake * 100.0f + 0.5f) };
			std::string text;

			for (const int value : values)
			{
				text += (text.empty() ? "" : " ") + std::to_string(value);
			}

			return text;
		}

		void LoadOptions(Session& s, std::string_view text)
		{
			const std::vector<long> n = Numbers(text);
			Take(n, 0, s.Home, 0, TeamCount - 1);
			Take(n, 1, s.Away, 0, TeamCount - 1);
			Take(n, 2, s.PlayerAway, 0, 1);
			Take(n, 3, s.Manager, 0, 1);
			Take(n, 4, s.Stadium, -1, StadiumCount - 1);
			Take(n, 5, s.PresetIndex, -1, static_cast<long>(Presets().size()) - 1);
			Take(n, 6, s.Drill, 0, 3);
			Take(n, 7, s.Music, 0, 3);
			Take(n, 8, s.MusicFromStadium, 0, 1);
			Take(n, 9, s.Replays, 0, 1);
			Take(n, 10, s.Prompts, 0, 1);
			Take(n, 11, s.PowerBar, 0, 1);
			Take(n, 12, s.Commentary, 0, 1);
			Take(n, 13, s.CupMinutes, 0, 20);
			int shake = 100;
			Take(n, 14, shake, 0, 100);
			s.CameraShake = static_cast<float>(shake) * 0.01f;
		}

		std::string SaveCareer(const Career& c)
		{
			char text[160];
			std::snprintf(text, sizeof(text), "%d %d %d %d %d %d %u", c.Matches, c.Wins, c.Goals, c.SuperGoals, c.Cups, c.ArenaBest, c.CupsWith);
			return text;
		}

		void LoadCareer(Career& c, std::string_view text)
		{
			const std::vector<long> n = Numbers(text);
			constexpr long most = 1000000000L;
			Take(n, 0, c.Matches, 0, most);
			Take(n, 1, c.Wins, 0, most);
			Take(n, 2, c.Goals, 0, most);
			Take(n, 3, c.SuperGoals, 0, most);
			Take(n, 4, c.Cups, 0, most);
			Take(n, 5, c.ArenaBest, 0, most);
			Take(n, 6, c.CupsWith, 0, (1L << TeamCount) - 1);
			c.Wins = std::min(c.Wins, c.Matches);
			c.SuperGoals = std::min(c.SuperGoals, c.Goals);
		}

		// A string variable whose text is read into the session whenever it changes: from the config,
		// the console or --exec.
		ConsoleVariable* Kept(Swim::Commands::CommandRegistry& commands, const char* name, std::string usual, const char* text, std::function<void(std::string_view)> read)
		{
			ConsoleVariable* variable = commands.FindVariable(name);

			if (!variable)
			{
				variable = &commands.AddString(name, std::move(usual), text, Category, VariableFlags::Saved);
			}

			read(variable->GetString());
			variable->Subscribe(
				[read = std::move(read)](const ConsoleVariable& changed)
				{
					if (!variables.Saving)
					{
						read(changed.GetString());
					}
				});
			return variable;
		}

	} // namespace

	Session& CurrentSession()
	{
		static Session session;
		return session;
	}

	Career& GetCareer() { return career; }

	void RegisterSession(Swim::Commands::CommandRegistry& commands)
	{
		variables = {};
		const Session usual;
		variables.Rules = Kept(commands, "strikers_rules", SaveRules(usual.Rules), "Super Strikers: the rules of a match, as the menu saves them",
			[](std::string_view text) { LoadRules(CurrentSession().Rules, text); });
		variables.Tuning = Kept(commands, "strikers_tuning", "", "Super Strikers: the sliders that are not as usual, name=value or name=home/away",
			[](std::string_view text)
			{
				CurrentSession().Tune = {};
				LoadTuning(CurrentSession().Tune, text);
			});
		variables.Weather = Kept(commands, "strikers_weather", SaveWeather(usual.Sky), "Super Strikers: rain, snow, fog, hour, wind, its direction, clouds, storm",
			[](std::string_view text) { LoadWeather(CurrentSession().Sky, text); });
		variables.Options = Kept(commands, "strikers_options", SaveOptions(usual), "Super Strikers: sides, ground, music and the like, as the menu saves them",
			[](std::string_view text) { LoadOptions(CurrentSession(), text); });
		variables.Cup = Kept(commands, "strikers_cup_save", "", "Super Strikers: the cup being played",
			[](std::string_view text)
			{
				Tournament cup;

				if (!text.empty() && cup.Load(text))
				{
					CurrentSession().Cup = std::move(cup);
				}
			});
		variables.Career = Kept(commands, "strikers_career", "", "Super Strikers: matches, wins, goals, super strikes, cups, arena best, cups by team",
			[](std::string_view text) { LoadCareer(career, text); });
		variables.Controls = Kept(commands, "strikers_controls", "", "Super Strikers: the keys and buttons that are not as usual, action=key,key,button,button",
			[](std::string_view text) { CurrentBindings().Load(text); });

		// Empty: the folder the person's music is in (MusicPlayer::Attach reads it so).
		if (!commands.FindVariable("strikers_music_folder"))
		{
			commands.AddString("strikers_music_folder", "", "Folder Super Strikers streams its music from, shuffled (empty: your Music folder)", Category, VariableFlags::Saved);
		}
	}

	void SaveSession()
	{
		const Session& session = CurrentSession();
		variables.Saving = true;
		const auto keep = [](ConsoleVariable* variable, const std::string& text)
		{
			if (variable && variable->GetString() != text)
			{
				variable->SetString(text);
			}
		};
		keep(variables.Rules, SaveRules(session.Rules));
		keep(variables.Tuning, SaveTuning(session.Tune));
		keep(variables.Weather, SaveWeather(session.Sky));
		keep(variables.Options, SaveOptions(session));
		keep(variables.Cup, session.Cup.Running() ? session.Cup.Save() : std::string());
		keep(variables.Career, SaveCareer(career));
		keep(variables.Controls, CurrentBindings().Save());
		variables.Saving = false;
	}

	MatchSetup MakeSetup(const Session& session)
	{
		MatchSetup setup;
		setup.Rules = Sanitize(session.Rules);
		setup.Tune = session.Tune;
		setup.Sky = session.Sky;
		setup.Seed = session.Seed;
		setup.Teams = SidesOf(std::clamp(session.Home, 0, TeamCount - 1), std::clamp(session.Away, 0, TeamCount - 1));

		int person = session.PlayerAway ? 1 : 0; // -1: nobody.
		int stadium = session.Stadium;

		switch (session.Mode)
		{
		case PlayMode::Exhibition:
			break;
		case PlayMode::Watch:
			person = -1;
			break;
		case PlayMode::Arena:
			person = 0;
			setup.Rules.Minutes = 20;
			setup.Rules.Halves = false;
			setup.Rules.GoalLimit = 0;
			setup.Rules.Tie = TieBreak::Draw;
			break;
		case PlayMode::Cup:
		{
			const auto& fixtures = session.Cup.Fixtures();
			person = -1;

			if (session.CupFixture < 0 || session.CupFixture >= static_cast<int>(fixtures.size()))
			{
				break;
			}

			const Fixture& fixture = fixtures[static_cast<std::size_t>(session.CupFixture)];

			if (fixture.Home < 0 || fixture.Away < 0)
			{
				break;
			}

			setup.Teams = { fixture.Home, fixture.Away };
			setup.Seed = fixture.Seed;
			setup.Knockout = session.Cup.IsKnockout(fixture);
			setup.Rules.Tie = setup.Knockout ? TieBreak::SuddenDeath : TieBreak::Draw;
			stadium = fixture.Stadium;
			person = fixture.Home == session.Cup.Player() ? 0 : fixture.Away == session.Cup.Player() ? 1 : -1;

			if (session.CupMinutes > 0)
			{
				setup.Rules.Minutes = std::clamp(session.CupMinutes, 1, 20);
			}

			break;
		}
		}

		setup.Stadium = stadium < 0 ? static_cast<int>(GetTeam(setup.Teams[0]).Home) : std::clamp(stadium, 0, StadiumCount - 1);

		if (person >= 0 && !session.Autopilot && !session.Manager)
		{
			setup.Controls[static_cast<std::size_t>(person)] = Control::Person;
		}

		return setup;
	}

} // namespace SuperStrikers

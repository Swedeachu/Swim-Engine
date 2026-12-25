#include "Ui/StrikersOptions.h"

#include "StrikersCommands.h"

#include "Engine/Commands/CommandRegistry.h"
#include "Engine/Commands/ConsoleVariable.h"
#include "Engine/Systems/Scene/Scene.h"
#include "Engine/Runtime/MusicPlayer.h"
#include "Engine/Runtime/ThemedPause.h"
#include "StrikersGraphics.h"
#include "Ui/StrikersKit.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <numbers>
#include <utility>

namespace SuperStrikers::Options
{

	namespace
	{

		Option Heading(std::string label)
		{
			Option option;
			option.Label = std::move(label);
			option.Header = true;
			return option;
		}

		// Choices with a name each. `get` and `set` count from nothing.
		Option Among(std::string label, std::string detail, std::vector<std::string> names, std::function<int()> get, std::function<void(int)> set, int usual)
		{
			Option option;
			option.Label = std::move(label);
			option.Detail = std::move(detail);
			option.Count = static_cast<int>(names.size());
			const int last = std::max(1, option.Count - 1);
			option.Get = [get, last] { return static_cast<float>(get()) / static_cast<float>(last); };
			option.Set = [set, last](float share) { set(static_cast<int>(std::lround(std::clamp(share, 0.0f, 1.0f) * static_cast<float>(last)))); };
			option.Text = [get, names = std::move(names)] { return names[static_cast<std::size_t>(std::clamp(get(), 0, static_cast<int>(names.size()) - 1))]; };

			if (usual >= 0)
			{
				option.Reset = [set, usual] { set(usual); };
				option.Changed = [get, usual] { return get() != usual; };
			}

			return option;
		}

		Option Switch(std::string label, std::string detail, bool& value, const Done& changed, bool usual)
		{
			return Among(std::move(label), std::move(detail), { "OFF", "ON" }, [&value] { return value ? 1 : 0; },
				[&value, changed](int choice)
				{
					value = choice != 0;
					changed();
				},
				usual ? 1 : 0);
		}

		// A number from low to high in steps.
		Option Range(std::string label, std::string detail, float low, float high, float step, float usual, std::function<float()> get, std::function<void(float)> set, std::function<std::string(float)> text)
		{
			Option option;
			option.Label = std::move(label);
			option.Detail = std::move(detail);
			option.Step = step / (high - low);
			option.Get = [get, low, high] { return std::clamp((get() - low) / (high - low), 0.0f, 1.0f); };
			option.Set = [set, low, high, step](float share) { set(std::clamp(low + std::round(share * (high - low) / step) * step, low, high)); };
			option.Text = [get, text] { return text(get()); };
			option.Reset = [set, usual] { set(usual); };
			option.Changed = [get, usual, step] { return std::abs(get() - usual) > step * 0.25f; };
			return option;
		}

		std::string Whole(float value) { return std::to_string(static_cast<int>(std::lround(value))); }

		std::string Percent(float value) { return Whole(value) + "%"; }

		std::string Share(float value) { return value <= 0.004f ? std::string("NONE") : Percent(value * 100.0f); }

		template <typename T> Option Kind(std::string label, std::string detail, std::vector<std::string> names, T& value, const Done& changed, T usual)
		{
			return Among(std::move(label), std::move(detail), std::move(names), [&value] { return static_cast<int>(value); },
				[&value, changed](int choice)
				{
					value = static_cast<T>(choice);
					changed();
				},
				static_cast<int>(usual));
		}

	} // namespace

	List Rules(MatchRules& rules, Done changed, bool live)
	{
		const MatchRules usual;
		List list;
		const auto number = [&](std::string label, std::string detail, float low, float high, float step, int& value, int standard, std::function<std::string(float)> text)
		{
			return Range(std::move(label), std::move(detail), low, high, step, static_cast<float>(standard), [&value] { return static_cast<float>(value); },
				[&value, changed](float to)
				{
					value = static_cast<int>(std::lround(to));
					changed();
				},
				std::move(text));
		};
		const std::string later = live ? " Counts from the next match." : "";

		list.push_back(Heading("THE MATCH"));
		list.push_back(number("Length", "Real minutes, both halves together.", 1, 20, 1, rules.Minutes, usual.Minutes, [](float v) { return Whole(v) + " MIN"; }));
		list.push_back(Switch("Two halves", "A break in the middle.", rules.Halves, changed, usual.Halves));
		list.push_back(Switch("Clock stops", "While the ball is dead, the clock is too.", rules.LiveClock, changed, usual.LiveClock));
		list.push_back(number("First to", "So many goals end it at once.", 0, 15, 1, rules.GoalLimit, usual.GoalLimit, [](float v) { return v < 0.5f ? std::string("NO LIMIT") : Whole(v); }));
		list.push_back(Kind<TieBreak>("Level at the end", "Sudden death: the next goal wins. A cup tie always finds a winner.", { "SUDDEN DEATH", "A DRAW" }, rules.Tie, changed, usual.Tie));

		list.push_back(Heading("THE SHOW"));
		list.push_back(Kind<GameStyle>("Extras", "Super strikes, power-ups and the captains' own moves. Football only: none of them.",
			{ "EVERYTHING", "SUPER STRIKES", "POWER-UPS", "FOOTBALL ONLY" }, rules.Style, changed, usual.Style));
		list.push_back(number("Super strike counts", "Goals for one.", 1, 3, 1, rules.SuperGoals, usual.SuperGoals, Whole));
		list.back().Off = [&rules] { return !rules.SuperStrikesOn(); };

		list.push_back(Heading("THE GROUND"));
		list.push_back(Switch("Walls", "Boards and netting all round: the ball never leaves.", rules.Walls, changed, usual.Walls));
		list.push_back(Kind<OutOfPlay>("Over the touchline", "How the ball comes back without walls.", { "KICK-IN", "THROW-IN" }, rules.Lines, changed, usual.Lines));
		list.back().Off = [&rules] { return rules.Walls; };
		list.push_back(Kind<GoalSize>("Goals", "From a hockey goal to the full-size one." + later, { "SMALL", "STREET", "LARGE", "FULL SIZE" }, rules.Goals, changed, usual.Goals));
		list.push_back(number("Players a side", "The keeper included." + later, 3, 11, 1, rules.TeamSize, usual.TeamSize, Whole));
		list.push_back(number("Pitch", "Bigger or smaller than usual for that many players." + later, 70, 150, 5, rules.PitchSize, usual.PitchSize, Percent));

		list.push_back(Heading("THE REFEREE"));
		list.push_back(Switch("Lawless", "No fouls, no cards, no whistle but the clock's.", rules.Lawless, changed, usual.Lawless));
		const auto lawless = [&rules] { return rules.Lawless; };

		for (const auto& [label, detail, value, standard] : { std::tuple{ "Yellow cards", "A warning. Two of them are a red.", &rules.YellowCards, usual.YellowCards },
				 std::tuple{ "Blue cards", "The sin bin: a while on the side.", &rules.BlueCards, usual.BlueCards },
				 std::tuple{ "Red cards", "Off, and the side plays on without.", &rules.RedCards, usual.RedCards },
				 std::tuple{ "Advantage", "The referee lets play run when stopping it would help the wrong side.", &rules.Advantage, usual.Advantage } })
		{
			list.push_back(Switch(label, detail, *value, changed, standard));
			list.back().Off = lawless;
		}

		list.push_back(Switch("Offside", "As in the long game.", rules.Offside, changed, usual.Offside));
		list.push_back(Heading("THE KEEPERS"));
		list.push_back(Kind<KeeperNerve>("Keeper goes up", "When the keeper leaves the goal to join a late attack.", { "NEVER", "WHEN BEHIND, LATE", "GLADLY", "EVERY TIME" }, rules.Nerve, changed, usual.Nerve));
		return list;
	}

	List Sky(Weather& weather, Done changed)
	{
		const Weather usual;
		List list;
		const auto share = [&](std::string label, std::string detail, float& value, float standard)
		{
			return Range(std::move(label), std::move(detail), 0.0f, 1.0f, 0.05f, standard, [&value] { return value; },
				[&value, changed](float to)
				{
					value = to;
					changed();
				},
				Share);
		};
		list.push_back(Heading("THE HOUR"));
		list.push_back(Range("Time of day", "Floodlights come on when it gets dark.", 0.0f, 24.0f, 0.5f, usual.Hour, [&weather] { return weather.Hour; },
			[&weather, changed](float to)
			{
				weather.Hour = std::min(to, 23.99f);
				changed();
			},
			[](float hour)
			{
				char text[16];
				const int half = static_cast<int>(std::lround(hour * 2.0f)) % 48;
				std::snprintf(text, sizeof(text), "%02d:%02d", half / 2, half % 2 * 30);
				return std::string(text);
			}));
		list.push_back(share("Clouds", "How much of the sky they cover.", weather.Clouds, usual.Clouds));
		list.push_back(Heading("WHAT FALLS"));
		list.push_back(share("Rain", "The ball skids, slides run longer, and the pitch shines.", weather.Rain, usual.Rain));
		list.push_back(share("Snow", "Slows the ball and the legs.", weather.Snow, usual.Snow));
		list.push_back(share("Storm", "Thunder and lightning over the ground.", weather.Storm, usual.Storm));
		list.push_back(share("Fog", "Takes the far side away.", weather.Fog, usual.Fog));
		list.push_back(Heading("THE WIND"));
		list.push_back(Range("Wind", "Takes long balls along. How much: WIND ON THE BALL in the sliders.", 0.0f, 25.0f, 1.0f, usual.Wind, [&weather] { return weather.Wind; },
			[&weather, changed](float to)
			{
				weather.Wind = to;
				changed();
			},
			[](float speed) { return speed < 0.5f ? std::string("STILL") : Whole(speed) + " M/S"; }));
		constexpr float Eighth = std::numbers::pi_v<float> / 4.0f;
		list.push_back(Among("It blows", "Seen from the main camera.", { "TO THE RIGHT", "RIGHT, NEARER", "TOWARDS US", "LEFT, NEARER", "TO THE LEFT", "LEFT, AWAY", "AWAY FROM US", "RIGHT, AWAY" },
			[&weather] { return ((static_cast<int>(std::lround(weather.WindFrom / Eighth)) % 8) + 8) % 8; },
			[&weather, changed](int way)
			{
				weather.WindFrom = static_cast<float>(way) * Eighth;
				changed();
			},
			-1));
		list.back().Off = [&weather] { return weather.Wind < 0.5f; };
		return list;
	}

	List Sliders(Tuning& tuning, int& side, std::array<std::string, 3> names, SliderGroup group, Done changed)
	{
		List list;
		bool two = false;

		for (const SliderInfo& info : AllSliders())
		{
			two = two || (info.Group == group && info.PerSide);
		}

		if (two)
		{
			list.push_back(Among("Applies to", "Sliders marked with two values can differ between the sides. This is whose you turn.", { names[2], names[0], names[1] }, [&side] { return side + 1; },
				[&side](int choice) { side = choice - 1; }, -1));
		}

		for (const SliderInfo& info : AllSliders())
		{
			if (info.Group != group)
			{
				continue;
			}

			const Slider which = info.Which;
			const bool own = info.PerSide;
			Option option = Range(info.Label, info.Detail, info.Low, info.High, info.Step, info.Usual,
				[&tuning, &side, which] { return tuning.Get(which, std::max(side, 0)); },
				[&tuning, &side, which, changed](float to)
				{
					tuning.Set(which, to, side);
					changed();
				},
				Whole);
			option.Text = [&tuning, which, own]
			{
				const float a = tuning.Get(which, 0);
				const float b = tuning.Get(which, 1);
				return own && std::abs(a - b) > 0.01f ? Whole(a) + " / " + Whole(b) : Whole(a);
			};
			option.Changed = [&tuning, which]
			{
				const float standard = GetSlider(which).Usual;
				return std::abs(tuning.Get(which, 0) - standard) > 0.01f || std::abs(tuning.Get(which, 1) - standard) > 0.01f;
			};
			option.Reset = [&tuning, which, changed]
			{
				tuning.Reset(which);
				changed();
			};
			list.push_back(std::move(option));
		}

		return list;
	}

	std::vector<RowList::Row> SliderPage(Tuning& tuning, int& side, std::array<std::string, 3> names, SliderGroup group, Done changed, std::function<void(SliderGroup)> open)
	{
		if (group != SliderGroup::Count)
		{
			std::vector<RowList::Row> rows{ Header(GroupName(group)) };

			for (RowList::Row& row : ToRows(Sliders(tuning, side, std::move(names), group, std::move(changed))))
			{
				rows.push_back(std::move(row));
			}

			rows.push_back(PressRow("All sections", "Back to the list of them.", [open] { open(SliderGroup::Count); }));
			return rows;
		}

		// How many of a section's (of all: Count) are not as usual.
		const auto turned = [&tuning](SliderGroup which)
		{
			int count = 0;

			for (const SliderInfo& info : AllSliders())
			{
				const bool same = std::abs(tuning.Get(info.Which, 0) - info.Usual) < 0.01f && std::abs(tuning.Get(info.Which, 1) - info.Usual) < 0.01f;
				count += !same && (which == SliderGroup::Count || which == info.Group) ? 1 : 0;
			}

			return count;
		};
		std::vector<RowList::Row> rows;

		for (int i = 0; i < static_cast<int>(SliderGroup::Count); ++i)
		{
			const auto which = static_cast<SliderGroup>(i);
			RowList::Row row = PressRow(GroupName(which), GroupText(which), [open, which] { open(which); });
			row.Value = [turned, which]
			{
				const int count = turned(which);
				return count > 0 ? std::to_string(count) + " CHANGED" : std::string();
			};
			row.Reset = [&tuning, which, changed]
			{
				for (const SliderInfo& info : AllSliders())
				{
					if (info.Group == which)
					{
						tuning.Reset(info.Which);
					}
				}

				changed();
			};
			row.Changed = [turned, which] { return turned(which) > 0; };
			rows.push_back(std::move(row));
		}

		RowList::Row all = PressRow("All as usual", "Puts every slider back.",
			[&tuning, changed]
			{
				tuning = {};
				changed();
			});
		all.Off = [turned] { return turned(SliderGroup::Count) == 0; };
		rows.push_back(std::move(all));
		return rows;
	}

	List Presets(MatchRules& rules, Tuning& tuning, int& index, Done changed)
	{
		std::vector<std::string> names{ "YOUR OWN" };

		for (const Preset& preset : SuperStrikers::Presets())
		{
			names.emplace_back(preset.Name);
		}

		const int count = static_cast<int>(names.size());
		Option option = Among("Kind of football", "", std::move(names), [&index] { return index + 1; }, [](int) {}, -1);
		// Your own is where changing a rule leads, not something to pick: it is passed over.
		option.Set = [&rules, &tuning, &index, changed, count](float share)
		{
			int choice = static_cast<int>(std::lround(share * static_cast<float>(count - 1)));
			choice = choice == 0 ? (index == 0 ? count - 1 : 1) : choice;
			index = choice - 1;
			SuperStrikers::Presets()[static_cast<std::size_t>(index)].Apply(rules, tuning);
			changed();
		};
		return { std::move(option) };
	}

	List Music(Engine::Scene& scene, Done changed)
	{
		Session& session = CurrentSession();
		const Session usual;
		List list;
		list.push_back(Kind<MusicWhen>("Music", "When it plays.", { "NEVER", "IN THE MENUS", "MENUS AND REPLAYS", "ALWAYS" }, session.Music, changed, usual.Music));
		list.push_back(Switch("From the stadium", "In a match it comes from the ground's own loudspeakers, echo and all.", session.MusicFromStadium, changed, usual.MusicFromStadium));
		list.back().Off = [&session] { return session.Music == MusicWhen::Off || session.Music == MusicWhen::Menus; };

		for (const bool forward : { true, false })
		{
			Option song;
			song.Label = forward ? "Next song" : "Previous song";
			song.Detail = "Shuffled from the music folder.";
			song.Press = [forward] { forward ? Engine::SharedMusic().Skip() : Engine::SharedMusic().Previous(); };

			if (forward)
			{
				song.Text = []
				{
					std::string name = Engine::SharedMusic().NowPlaying();
					std::erase(name, '.'); // The label face has none that can be drawn.
					return name.size() > 38 ? name.substr(0, 38) : name;
				};
			}

			list.push_back(std::move(song));
		}

		(void)scene;
		return list;
	}

	List Game(Done changed)
	{
		Session& session = CurrentSession();
		const Session usual;
		return {
			Switch("Button hints", "What to press, until you have done it a few times.", session.Prompts, changed, usual.Prompts),
			Switch("Shot power bar", "Over the player who winds up.", session.PowerBar, changed, usual.PowerBar),
			Switch("Captions", "What just happened, in big letters. Goals are always called.", session.Commentary, changed, usual.Commentary),
			Switch("Goal replays", "Every goal again, from where it looked best.", session.Replays, changed, usual.Replays),
			Range("Controller vibration", "Tackles, posts and goals in your hands. The more a goal is worth, the harder.", 0.0f, 1.0f, 0.1f, 1.0f, [] { return Rumble(); }, [](float to) { SetRumble(to); },
				[](float value) { return value < 0.05f ? std::string("OFF") : Percent(value * 100.0f); }),
			Range("Camera shake", "Big hits, and a ground that jumps when a goal decides it.", 0.0f, 1.0f, 0.1f, usual.CameraShake, [&session] { return session.CameraShake; },
				[&session, changed](float to)
				{
					session.CameraShake = to;
					changed();
				},
				[](float value) { return value < 0.05f ? std::string("OFF") : Percent(value * 100.0f); }),
		};
	}

	List Bench(std::function<Style()> get, std::function<void(const Style&)> set)
	{
		List list;
		const auto one = [&](const char* label, const char* detail, float Style::* part, std::array<const char*, 5> words)
		{
			Option option = Range(label, detail, 0.0f, 1.0f, 0.05f, 0.5f, [get, part] { return get().*part; },
				[get, set, part](float to)
				{
					Style style = get();
					style.*part = to;
					set(style);
				},
				[words](float value) { return std::string(words[static_cast<std::size_t>(std::clamp(static_cast<int>(value * 5.0f), 0, 4))]); });
			option.Reset = nullptr;
			option.Changed = nullptr;
			list.push_back(std::move(option));
		};
		one("Pressing", "How many chase the ball, and how high up the pitch.", &Style::Press, { "SIT BACK", "PATIENT", "BALANCED", "HIGH", "HUNT THEM" });
		one("Width", "How far the side spreads with the ball.", &Style::Width, { "NARROW", "TIGHT", "BALANCED", "WIDE", "TOUCHLINES" });
		one("Way forward", "Patience, or the long ball at once.", &Style::Directness, { "SHORT", "PATIENT", "MIXED", "DIRECT", "LONG" });
		one("Tempo", "How soon the ball is moved on.", &Style::Tempo, { "SLOW", "CALM", "NORMAL", "QUICK", "ONE TOUCH" });
		one("Risk", "How many go forward.", &Style::Risk, { "ALL BEHIND", "CAREFUL", "BALANCED", "BOLD", "EVERYONE UP" });
		one("Flair", "Skill moves.", &Style::Flair, { "NONE", "RARELY", "SOME", "OFTEN", "SHOW OFF" });
		one("Violence", "Big hits, on the ball or off it.", &Style::Violence, { "CLEAN", "FAIR", "FIRM", "ROUGH", "BRUTAL" });
		one("Long shots", "How gladly they try from distance.", &Style::LongShots, { "NEVER", "RARELY", "SOMETIMES", "OFTEN", "ON SIGHT" });
		return list;
	}

	std::vector<RowList::Row> ToRows(const List& list)
	{
		std::vector<RowList::Row> rows;

		for (const Option& option : list)
		{
			RowList::Row row;
			row.Label = option.Label;
			row.Detail = option.Detail;
			row.Header = option.Header;
			row.Value = option.Text;
			row.Reset = option.Reset;
			row.Changed = option.Changed;
			row.Off = option.Off;
			row.Press = option.Press;

			if (option.Get && option.Set)
			{
				const float last = static_cast<float>(option.Count - 1);
				row.Adjust = [get = option.Get, set = option.Set, count = option.Count, last, step = option.Step](int by)
				{
					if (count > 0)
					{
						const int now = static_cast<int>(std::lround(get() * last));
						set(static_cast<float>(((now + by) % count + count) % count) / std::max(last, 1.0f));
						return;
					}

					set(std::clamp(get() + step * static_cast<float>(by), 0.0f, 1.0f));
				};

				if (option.Count == 0)
				{
					row.Share = option.Get;
					row.SetShare = option.Set;
				}
			}

			rows.push_back(std::move(row));
		}

		return rows;
	}

	RowList::Row PressRow(std::string label, std::string detail, std::function<void()> press, bool big)
	{
		RowList::Row row;
		row.Label = std::move(label);
		row.Detail = std::move(detail);
		row.Press = std::move(press);
		row.Big = big;
		return row;
	}

	RowList::Row Header(std::string label)
	{
		RowList::Row row;
		row.Label = std::move(label);
		row.Header = true;
		return row;
	}

	// One of several, round and round.
	RowList::Row Choice(std::string label, std::string detail, int count, std::function<int()> get, std::function<void(int)> set, std::function<std::string(int)> name)
	{
		RowList::Row row;
		row.Label = std::move(label);
		row.Detail = std::move(detail);
		row.Value = [get, name] { return name(get()); };
		row.Adjust = [get, set, count](int by) { set(((get() + by) % count + count) % count); };
		return row;
	}

	std::vector<RowList::Row> Graphics()
	{
		std::vector<RowList::Row> rows;

		for (const Engine::GameGraphics::Option& option : Engine::GameGraphics::Options(GraphicsSettings()))
		{
			rows.push_back(Choice(option.Label, option.Detail, option.Count, option.Get, option.Set, [&option](int i) { return Kit::Upper(option.Name(i)); }));
		}

		return rows;
	}

	std::vector<RowList::Row> Audio(Engine::Scene& scene)
	{
		std::vector<RowList::Row> rows;

		for (const Engine::PauseRow& volume : Engine::MakeAudioPage(scene).Rows)
		{
			RowList::Row row;
			row.Label = volume.Label;
			row.Detail = volume.Detail;
			row.Value = [get = volume.Get] { return Kit::Number(get() * 100.0f) + "%"; };
			row.Adjust = [get = volume.Get, set = volume.Set, step = volume.Step](int by) { set(std::clamp(get() + step * static_cast<float>(by), 0.0f, 1.0f)); };
			row.Share = volume.Get;
			row.SetShare = volume.Set;
			rows.push_back(std::move(row));
		}

		return rows;
	}

} // namespace SuperStrikers::Options

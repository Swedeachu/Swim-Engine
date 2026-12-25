#include "Sim/Rules.h"

#include <cstdio>
#include <cstdlib>
#include <vector>

namespace SuperStrikers
{

	namespace
	{

		void SetAll(Tuning& t, std::initializer_list<std::pair<Slider, float>> values)
		{
			t = {};

			for (const auto& [slider, value] : values)
			{
				t.Set(slider, value);
			}
		}

		using S = Slider;

		const Preset List[] = {
			{ "SUPER STRIKERS", "The house game: walls up, no referee, power-ups, captains' moves and super strikes worth two.",
				[](MatchRules& r, Tuning& t)
				{
					r = {};
					t = {};
				} },
			{ "STREET", "Skill moves, walls and one-touch play. Super strikes for the show, no power-ups, a referee who has seen worse.",
				[](MatchRules& r, Tuning& t)
				{
					r = {};
					r.Style = GameStyle::SuperStrikes;
					r.Lawless = false;
					r.BlueCards = true;
					r.RedCards = false;
					r.SuperGoals = 1;
					SetAll(t, { { S::SkillUse, 190 }, { S::Aggression, 60 }, { S::TouchError, 60 }, { S::HitForce, 70 }, { S::PassSpeed, 110 }, { S::WallBounce, 110 }, { S::RefStrictness, 70 },
								  { S::HypeGain, 120 } });
				} },
			{ "MUTANT MAYHEM", "Nobody is safe. Everybody hits everybody, the ball is enormous and the floor is where you live.",
				[](MatchRules& r, Tuning& t)
				{
					r = {};
					r.Goals = GoalSize::Large;
					r.SuperGoals = 3;
					r.Nerve = KeeperNerve::Reckless;
					SetAll(t, { { S::Aggression, 280 }, { S::HitForce, 260 }, { S::DownTime, 130 }, { S::WallPain, 240 }, { S::PowerRate, 280 }, { S::PowerStrength, 150 }, { S::GameSpeed, 115 },
								  { S::BallSize, 150 }, { S::HypeGain, 200 }, { S::AbilityRecharge, 220 }, { S::ShotPower, 130 }, { S::KeeperSkill, 80 }, { S::StaminaDrain, 0 }, { S::PlayerScale, 125 } });
				} },
			{ "CLASSIC FIVES", "Five a side as it is played on a wet Tuesday: walls, cards, kick-ins and nothing up anyone's sleeve.",
				[](MatchRules& r, Tuning& t)
				{
					r = {};
					r.Style = GameStyle::Classic;
					r.Lawless = false;
					r.BlueCards = true;
					r.Minutes = 6;
					SetAll(t, { { S::GameSpeed, 90 }, { S::SkillUse, 60 }, { S::Aggression, 45 }, { S::HitForce, 45 }, { S::SprintSpeed, 95 }, { S::WallBounce, 90 }, { S::KeeperSkill, 90 } });
				} },
			{ "PRO", "Grown-up football: no walls, throw-ins, offside, cards, tired legs, honest goals and a sharp referee.",
				[](MatchRules& r, Tuning& t)
				{
					r = {};
					r.Style = GameStyle::Classic;
					r.Lawless = false;
					r.Walls = false;
					r.Lines = OutOfPlay::ThrowIn;
					r.Offside = true;
					r.Goals = GoalSize::Large;
					r.TeamSize = 7;
					r.PitchSize = 115;
					r.Minutes = 8;
					r.Tie = TieBreak::Draw;
					SetAll(t, { { S::BallSize, 80 }, { S::GameSpeed, 82 }, { S::SprintSpeed, 88 }, { S::ShotError, 100 }, { S::PassError, 110 }, { S::TouchError, 100 }, { S::ShotPower, 108 }, { S::StaminaDrain, 150 }, { S::SkillUse, 40 },
								  { S::Aggression, 30 }, { S::HitForce, 25 }, { S::KeeperSkill, 78 }, { S::Tempo, 85 }, { S::Marking, 105 }, { S::ShotAppetite, 190 } });
				} },
			{ "MANAGER", "Eleven a side, twenty minutes, every decision theirs and every instruction yours. Best watched, best simulated.",
				[](MatchRules& r, Tuning& t)
				{
					r = {};
					r.Style = GameStyle::Classic;
					r.Lawless = false;
					r.Walls = false;
					r.Lines = OutOfPlay::ThrowIn;
					r.Offside = true;
					r.Goals = GoalSize::Full;
					r.TeamSize = 11;
					r.PitchSize = 120;
					r.Minutes = 12;
					r.Tie = TieBreak::Draw;
					SetAll(t, { { S::BallSize, 80 }, { S::GameSpeed, 85 }, { S::Difficulty, 75 }, { S::SprintSpeed, 90 }, { S::ShotError, 85 }, { S::PassError, 105 }, { S::TouchError, 95 }, { S::ShotPower, 112 }, { S::StaminaDrain, 160 },
								  { S::SkillUse, 30 }, { S::Aggression, 25 }, { S::HitForce, 20 }, { S::KeeperSkill, 65 }, { S::Marking, 100 }, { S::Tempo, 85 }, { S::LongShots, 130 }, { S::ShotAppetite, 250 },
								  { S::CameraZoom, 130 }, { S::CameraHeight, 125 } });
				} },
		};

		// One number after another; whatever is missing keeps what it was.
		std::vector<float> Numbers(std::string_view text)
		{
			std::vector<float> values;
			const std::string copy(text);
			const char* at = copy.c_str();

			while (*at)
			{
				char* end = nullptr;
				const float value = std::strtof(at, &end);

				if (end == at)
				{
					break;
				}

				values.push_back(value);
				at = end;

				while (*at == ' ' || *at == ',')
				{
					++at;
				}
			}

			return values;
		}

	} // namespace

	std::span<const Preset> Presets() { return List; }

	MatchRules Sanitize(MatchRules rules)
	{
		const auto fit = [](auto value, int count) { return static_cast<decltype(value)>(std::clamp(static_cast<int>(value), 0, count - 1)); };
		rules.Style = fit(rules.Style, 4);
		rules.Lines = fit(rules.Lines, 2);
		rules.Goals = fit(rules.Goals, 4);
		rules.Nerve = fit(rules.Nerve, 4);
		rules.Tie = fit(rules.Tie, 2);
		rules.Minutes = std::clamp(rules.Minutes, 1, 20);
		rules.TeamSize = std::clamp(rules.TeamSize, 3, MaxPerTeam);
		rules.PitchSize = std::clamp(rules.PitchSize, 70, 150);
		rules.SuperGoals = std::clamp(rules.SuperGoals, 1, 3);
		rules.GoalLimit = std::clamp(rules.GoalLimit, 0, 20);
		return rules;
	}

	std::string SaveRules(const MatchRules& r)
	{
		char text[256];
		std::snprintf(text, sizeof(text), "%d %d %d %d %d %d %d %d %d %d %d %d %d %d %d %d %d %d %d", static_cast<int>(r.Style), r.YellowCards, r.BlueCards, r.RedCards, r.Lawless, r.Offside, r.Advantage,
			r.Walls, static_cast<int>(r.Lines), static_cast<int>(r.Goals), static_cast<int>(r.Nerve), static_cast<int>(r.Tie), r.Minutes, r.Halves, r.TeamSize, r.PitchSize, r.SuperGoals, r.GoalLimit,
			r.LiveClock);
		return text;
	}

	void LoadRules(MatchRules& r, std::string_view text)
	{
		const std::vector<float> n = Numbers(text);
		std::size_t i = 0;
		const auto next = [&](auto& value)
		{
			if (i < n.size() && std::isfinite(n[i]))
			{
				value = static_cast<std::remove_reference_t<decltype(value)>>(static_cast<int>(std::clamp(n[i], -1000.0f, 1000.0f)));
			}

			++i;
		};
		next(r.Style);
		next(r.YellowCards);
		next(r.BlueCards);
		next(r.RedCards);
		next(r.Lawless);
		next(r.Offside);
		next(r.Advantage);
		next(r.Walls);
		next(r.Lines);
		next(r.Goals);
		next(r.Nerve);
		next(r.Tie);
		next(r.Minutes);
		next(r.Halves);
		next(r.TeamSize);
		next(r.PitchSize);
		next(r.SuperGoals);
		next(r.GoalLimit);
		next(r.LiveClock);
		r = Sanitize(r);
	}

	std::string SaveWeather(const Weather& w)
	{
		char text[160];
		std::snprintf(text, sizeof(text), "%.2f %.2f %.2f %.2f %.2f %.3f %.2f %.2f", static_cast<double>(w.Rain), static_cast<double>(w.Snow), static_cast<double>(w.Fog), static_cast<double>(w.Hour),
			static_cast<double>(w.Wind), static_cast<double>(w.WindFrom), static_cast<double>(w.Clouds), static_cast<double>(w.Storm));
		return text;
	}

	void LoadWeather(Weather& w, std::string_view text)
	{
		const std::vector<float> n = Numbers(text);
		float* const into[] = { &w.Rain, &w.Snow, &w.Fog, &w.Hour, &w.Wind, &w.WindFrom, &w.Clouds, &w.Storm };
		constexpr float most[] = { 1.0f, 1.0f, 1.0f, 24.0f, 20.0f, 7.0f, 1.0f, 1.0f };

		for (std::size_t i = 0; i < n.size() && i < std::size(into); ++i)
		{
			*into[i] = std::isfinite(n[i]) ? std::clamp(n[i], 0.0f, most[i]) : *into[i];
		}
	}

	Pitch MakePitch(const MatchRules& rules)
	{
		Pitch pitch;
		// Fives on 44 x 26 m; elevens on 100 x 64 at 100%.
		const float more = Saturate(static_cast<float>(rules.TeamSize - 5) / 6.0f);
		const float fewer = rules.TeamSize < 5 ? 1.0f - 0.09f * static_cast<float>(5 - rules.TeamSize) : 1.0f;
		const float scale = fewer * static_cast<float>(rules.PitchSize) * 0.01f;
		pitch.HalfLength = Mix(22.0f, 42.0f, more) * scale;
		pitch.HalfWidth = Mix(13.0f, 27.0f, more) * scale;
		pitch.Walls = rules.Walls;
		constexpr float widths[] = { 1.5f, 2.1f, 2.75f, 3.66f };
		constexpr float heights[] = { 1.9f, 2.2f, 2.44f, 2.44f };
		pitch.GoalHalfWidth = widths[static_cast<std::size_t>(rules.Goals)];
		pitch.GoalHeight = heights[static_cast<std::size_t>(rules.Goals)];
		pitch.GoalDepth = 1.5f + 0.12f * static_cast<float>(static_cast<int>(rules.Goals));
		pitch.BoxLength = Mix(6.5f, 13.5f, more) * std::sqrt(scale);
		pitch.BoxHalfWidth = std::min(Mix(6.0f, 16.0f, more) * std::sqrt(scale), pitch.HalfWidth - 1.5f);
		pitch.SpotDistance = Mix(6.5f, 10.5f, more);
		pitch.CircleRadius = Mix(3.6f, 7.5f, more) * std::sqrt(scale);
		pitch.CornerRadius = rules.Walls ? 3.0f : 0.0f;
		return pitch;
	}

} // namespace SuperStrikers

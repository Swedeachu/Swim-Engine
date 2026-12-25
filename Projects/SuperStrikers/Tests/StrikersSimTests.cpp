#include "Play/ArenaCoach.h"
#include "Play/MatchCamera.h"
#include "Play/MatchFeel.h"
#include "Play/MatchReel.h"
#include "Sim/Ball.h"
#include "Sim/MatchDay.h"
#include "Sim/Tournament.h"
#include "Tests/Framework/Test.h"

#include <cmath>
#include <future>
#include <iostream>
#include <map>
#include <set>
#include <thread>

// Super Strikers' football without a picture: the ball, the rules, the computer's play, a person's
// buttons, cups, several matches at once, training, replays and the camera.
namespace
{

	using namespace SuperStrikers;

	bool Finite(const glm::vec3& v) { return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z); }

	MatchSetup Quick(int minutes = 1)
	{
		MatchSetup setup;
		setup.Teams = { 0, 3 };
		setup.Rules.Minutes = minutes;
		setup.Fast = true;
		return setup;
	}

	BallWorld World(const Pitch& pitch)
	{
		BallWorld world;
		world.Field = &pitch;
		return world;
	}

	// Nothing outside of what can be: checked every tick of a match.
	void CheckSane(const Match& match)
	{
		const MatchSnapshot& view = match.View();
		const Pitch& pitch = match.Field();
		SWIM_REQUIRE(Finite(view.Ball.Position) && Finite(view.Ball.Velocity) && Finite(view.Ball.Spin));
		SWIM_REQUIRE(view.Ball.Position.y > -0.2f && view.Ball.Position.y < 80.0f);

		if (pitch.Walls)
		{
			SWIM_REQUIRE(std::abs(view.Ball.Position.x) < pitch.HalfLength + pitch.GoalDepth + 1.0f);
			SWIM_REQUIRE(std::abs(view.Ball.Position.z) < pitch.HalfWidth + 1.0f);
		}

		for (const PlayerView& player : view.Players)
		{
			SWIM_REQUIRE(Finite(player.Position) && std::isfinite(player.Heading) && std::isfinite(player.Velocity.x) && std::isfinite(player.Velocity.y));
			SWIM_REQUIRE(player.Stamina >= 0.0f && player.Stamina <= 1.0f);
		}

		SWIM_REQUIRE(view.HazardCount <= MaxHazards);
	}

} // namespace

SWIM_TEST("StrikersSim", "BallBouncesLowerAndComesToRest")
{
	const Pitch pitch;
	const BallWorld world = World(pitch);
	BallState ball;
	ball.Position = { 0.0f, 3.0f, 0.0f };
	ball.Velocity = { 4.0f, 0.0f, 0.0f };
	float peak = 3.0f;
	float highest = 0.0f;
	bool down = false;

	for (int i = 0; i < 60 * 20; ++i)
	{
		const float was = ball.Velocity.y;
		StepBall(ball, world, TickSeconds);
		SWIM_REQUIRE(Finite(ball.Position));

		if (was <= 0.0f && ball.Velocity.y > 0.0f)
		{
			if (down)
			{
				SWIM_CHECK(highest < peak + 1.0e-3f);
				peak = highest;
			}

			down = true;
			highest = 0.0f;
		}

		highest = std::max(highest, ball.Position.y);
	}

	SWIM_CHECK(down);
	SWIM_CHECK(glm::length(ball.Velocity) < 0.3f);
	SWIM_CHECK_NEAR(ball.Position.y, ball.Radius, 0.02f);
}

SWIM_TEST("StrikersSim", "NoShotLeavesAWalledPitch")
{
	const Pitch pitch;
	const BallWorld world = World(pitch);

	for (int shot = 0; shot < 400; ++shot)
	{
		const float a = static_cast<float>(shot) * 2.399f;
		const float up = static_cast<float>(shot % 11) * 1.4f;
		const float speed = 12.0f + static_cast<float>(shot % 7) * 7.0f; // To 54 m/s.
		BallState ball;
		ball.Position = { std::sin(a * 3.0f) * 15.0f, 0.3f, std::cos(a * 5.0f) * 9.0f };
		ball.Velocity = { std::cos(a) * speed, up, std::sin(a) * speed };
		ball.Spin = { std::sin(a) * 30.0f, std::cos(a) * 60.0f, 0.0f };

		for (int i = 0; i < 240; ++i)
		{
			StepBall(ball, world, TickSeconds);
			SWIM_REQUIRE(Finite(ball.Position));
			SWIM_REQUIRE(std::abs(ball.Position.x) < pitch.HalfLength + pitch.GoalDepth + 0.6f);
			SWIM_REQUIRE(std::abs(ball.Position.z) < pitch.HalfWidth + 0.6f);
			SWIM_REQUIRE(ball.Position.y > 0.0f && ball.Position.y < pitch.RoofHeight + 0.6f);
		}
	}
}

SWIM_TEST("StrikersSim", "SpinCurlsTheBallAndWindCarriesIt")
{
	const Pitch pitch = [] { Pitch p; p.HalfWidth = 100.0f; p.HalfLength = 100.0f; p.Walls = false; return p; }();
	const auto fly = [&](float spin, float wind)
	{
		BallWorld world = World(pitch);
		world.Wind = { 0.0f, 0.0f, wind };
		BallState ball;
		ball.Position = { 0.0f, 1.0f, 0.0f };
		ball.Velocity = { 24.0f, 5.0f, 0.0f };
		ball.Spin = { 0.0f, spin, 0.0f };

		for (int i = 0; i < 48; ++i)
		{
			StepBall(ball, world, TickSeconds);
		}

		return ball.Position.z;
	};
	SWIM_CHECK_NEAR(fly(0.0f, 0.0f), 0.0f, 0.01f);
	SWIM_CHECK(fly(50.0f, 0.0f) * fly(-50.0f, 0.0f) < 0.0f);
	SWIM_CHECK(std::abs(fly(50.0f, 0.0f)) > 0.5f);
	SWIM_CHECK(fly(0.0f, 9.0f) > 0.1f);
}

SWIM_TEST("StrikersSim", "GoalNeedsTheWholeBallOverTheLine")
{
	const Pitch pitch;
	BallState ball;
	ball.Position = { pitch.HalfLength, 0.5f, 0.0f };
	SWIM_CHECK_EQUAL(GoalAt(ball, pitch), -1);
	ball.Position.x = pitch.HalfLength + ball.Radius + 0.05f;
	SWIM_CHECK_EQUAL(GoalAt(ball, pitch), 0);
	ball.Position.x = -ball.Position.x;
	SWIM_CHECK_EQUAL(GoalAt(ball, pitch), 1);
	ball.Position.y = pitch.GoalHeight + 0.5f;
	SWIM_CHECK_EQUAL(GoalAt(ball, pitch), -1);
}

SWIM_TEST("StrikersSim", "SolvedKicksArrive")
{
	const Pitch pitch = [] { Pitch p; p.HalfWidth = 60.0f; p.HalfLength = 60.0f; p.Walls = false; return p; }();
	const BallWorld world = World(pitch);
	BallState ball;
	const glm::vec2 to(17.0f, -6.0f);
	ball.Velocity = SolveLob(ball.Position, to, 0.8f, world);

	for (int i = 0; i < 400; ++i)
	{
		BallHits hits;
		StepBall(ball, world, TickSeconds, &hits);

		if (hits.Count > 0 && i > 5)
		{
			break;
		}
	}

	SWIM_CHECK(glm::distance(Flat(ball.Position), to) < 0.8f);

	ball = {};
	const glm::vec3 target(18.0f, 1.6f, 2.0f);
	ball.Velocity = SolveShot(ball.Position, target, 26.0f, world);
	float nearest = 100.0f;

	for (int i = 0; i < 120; ++i)
	{
		StepBall(ball, world, TickSeconds);
		nearest = std::min(nearest, glm::distance(ball.Position, target));
	}

	SWIM_CHECK(nearest < 0.6f);
}

SWIM_TEST("StrikersSim", "SlidersAndRulesSurviveTheirText")
{
	Tuning tuning;

	for (const SliderInfo& info : AllSliders())
	{
		SWIM_CHECK(info.Low < info.High && info.Usual >= info.Low && info.Usual <= info.High);
		tuning.Set(info.Which, info.High * 100.0f);
		SWIM_CHECK_NEAR(tuning.Get(info.Which), info.High, 0.001f);
	}

	Tuning back;
	LoadTuning(back, SaveTuning(tuning));
	SWIM_CHECK(back == tuning);
	SWIM_CHECK(SaveTuning(Tuning{}).empty());

	for (const Preset& preset : Presets())
	{
		MatchRules rules;
		Tuning tune;
		preset.Apply(rules, tune);
		SWIM_CHECK(Sanitize(rules) == rules);
		MatchRules again;
		LoadRules(again, SaveRules(rules));
		SWIM_CHECK(again == rules);
	}
}

SWIM_TEST("StrikersSim", "EveryPresetPlaysAWholeMatch")
{
	std::vector<std::future<std::string>> runs;

	for (std::size_t p = 0; p < Presets().size(); ++p)
	{
		runs.push_back(std::async(std::launch::async,
			[p]
			{
				MatchSetup setup = Quick();
				Presets()[p].Apply(setup.Rules, setup.Tune);
				setup.Rules.Minutes = 2;
				setup.Rules.Tie = TieBreak::SuddenDeath;
				setup.Teams = { static_cast<int>(p) % TeamCount, static_cast<int>(p + 5) % TeamCount };
				setup.Seed = 11 + p;
				Match match(setup);
				int ticks = 0;

				for (; !match.Over() && ticks < 60 * 60 * 25; ++ticks)
				{
					match.Step();
					CheckSane(match);
				}

				const auto score = match.Score();

				if (!match.Over())
				{
					return std::string(Presets()[p].Name) + " never ended";
				}

				if (match.Winner() < 0 || (match.Winner() == 0) != (score[0] > score[1]))
				{
					return std::string(Presets()[p].Name) + " has no proper winner";
				}

				int counted[2] = {};

				for (const GoalRecord& goal : match.Goals())
				{
					counted[goal.Team] += goal.Worth;
				}

				return counted[0] == score[0] && counted[1] == score[1] ? std::string() : std::string(Presets()[p].Name) + " miscounts its goals";
			}));
	}

	for (auto& run : runs)
	{
		SWIM_CHECK_EQUAL(run.get(), std::string());
	}
}

SWIM_TEST("StrikersSim", "SameSeedSameMatch")
{
	Match a(Quick());
	Match b(Quick());

	for (int i = 0; i < 60 * 60; ++i)
	{
		a.Step();
		b.Step();
	}

	SWIM_CHECK(a.View().Ball.Position == b.View().Ball.Position);
	SWIM_CHECK(a.View().Players[7].Position == b.View().Players[7].Position);
	SWIM_CHECK(a.Score() == b.Score());
}

SWIM_TEST("StrikersSim", "ScoresAreBelievableAndTheBetterSideWins")
{
	struct Tally
	{
		int Goals = 0;
		int Shots = 0;
		int Wins = 0;
		int Passes = 0;
		int Done = 0;
	};

	constexpr int Matches = 24;
	std::vector<std::future<Tally>> runs;

	for (int m = 0; m < Matches; ++m)
	{
		runs.push_back(std::async(std::launch::async,
			[m]
			{
				MatchSetup setup = Quick(4);
				setup.Seed = 100 + static_cast<std::uint64_t>(m);
				setup.Teams = { m % TeamCount, (m * 5 + 3) % TeamCount };

				if (m % 2 == 1) // Every other one against a slow and clumsy side.
				{
					setup.Tune.Set(Slider::Reactions, 45.0f, 1);
					setup.Tune.Set(Slider::Decisions, 40.0f, 1);
					setup.Tune.Set(Slider::SprintSpeed, 90.0f, 1);
				}

				Match match(setup);
				PlayOut(match);
				Tally tally;
				tally.Goals = match.Score()[0] + match.Score()[1];
				tally.Shots = match.Stats(0).Shots + match.Stats(1).Shots;
				tally.Passes = match.Stats(0).Passes + match.Stats(1).Passes;
				tally.Done = match.Stats(0).PassesDone + match.Stats(1).PassesDone;
				tally.Wins = m % 2 == 1 && match.Winner() == 0 ? 1 : 0;
				return tally;
			}));
	}

	Tally even;
	int wins = 0;

	for (int m = 0; m < Matches; ++m)
	{
		const Tally tally = runs[static_cast<std::size_t>(m)].get();
		wins += tally.Wins;

		if (m % 2 == 0)
		{
			even.Goals += tally.Goals;
			even.Shots += tally.Shots;
			even.Passes += tally.Passes;
			even.Done += tally.Done;
		}
	}

	const float each = static_cast<float>(Matches / 2);
	SWIM_CHECK(static_cast<float>(even.Goals) / each > 3.0f && static_cast<float>(even.Goals) / each < 14.0f);
	SWIM_CHECK(static_cast<float>(even.Shots) / each > 10.0f);
	const float completed = static_cast<float>(even.Done) / static_cast<float>(std::max(1, even.Passes));
	SWIM_CHECK(completed > 0.5f && completed < 0.95f);
	SWIM_CHECK(wins >= 10); // Of twelve.
}

SWIM_TEST("StrikersSim", "ClassicHasNoShow")
{
	MatchSetup setup = Quick(3);
	setup.Rules.Style = GameStyle::Classic;
	Match match(setup);

	while (!match.Over())
	{
		match.Step();

		for (const MatchEvent& event : match.TakeEvents())
		{
			SWIM_CHECK(event.Kind != MatchEventKind::PowerUsed && event.Kind != MatchEventKind::Ability && event.Kind != MatchEventKind::SuperStrike);
		}
	}
}

SWIM_TEST("StrikersSim", "CardsFollowTheirSwitches")
{
	const auto count = [](bool lawless, bool yellow, bool red)
	{
		std::array<int, 4> cards{};

		for (std::uint64_t seed = 1; seed < 7; ++seed)
		{
			MatchSetup setup = Quick(4);
			setup.Seed = seed;
			setup.Rules.Lawless = lawless;
			setup.Rules.YellowCards = yellow;
			setup.Rules.RedCards = red;
			setup.Rules.BlueCards = false;
			setup.Tune.Set(Slider::Aggression, 280.0f);
			setup.Tune.Set(Slider::CardHaste, 300.0f);
			setup.Tune.Set(Slider::RefStrictness, 200.0f);
			Match match(setup);

			while (!match.Over())
			{
				match.Step();

				for (const MatchEvent& event : match.TakeEvents())
				{
					if (event.Kind == MatchEventKind::Card)
					{
						++cards[event.Variant & 3u];
					}
				}
			}
		}

		return cards;
	};
	const auto none = count(true, true, true);
	SWIM_CHECK_EQUAL(none[1] + none[2] + none[3], 0);
	const auto strict = count(false, true, true);
	SWIM_CHECK(strict[1] > 0);
	SWIM_CHECK_EQUAL(strict[2], 0);
	const auto noRed = count(false, true, false);
	SWIM_CHECK_EQUAL(noRed[3], 0);
}

SWIM_TEST("StrikersSim", "WithoutWallsTheBallGoesOutAndComesBack")
{
	MatchSetup setup = Quick(4);
	setup.Rules.Walls = false;
	setup.Rules.Lines = OutOfPlay::ThrowIn;
	Match match(setup);
	std::map<int, int> restarts;
	int stuck = 0;
	int longest = 0;

	while (!match.Over())
	{
		match.Step();
		stuck = match.View().Now == Phase::SetPiece ? stuck + 1 : 0;
		longest = std::max(longest, stuck);

		for (const MatchEvent& event : match.TakeEvents())
		{
			if (event.Kind == MatchEventKind::SetPiece)
			{
				++restarts[event.Variant];
			}
		}
	}

	SWIM_CHECK(restarts[static_cast<int>(Restart::ThrowIn)] > 0);
	SWIM_CHECK_EQUAL(restarts[static_cast<int>(Restart::KickIn)], 0);
	SWIM_CHECK(longest < 60 * 15);
}

SWIM_TEST("StrikersSim", "APersonsButtonsMoveTheirPlayer")
{
	MatchSetup setup = Quick(4);
	setup.Controls[0] = Control::Person;
	Match match(setup);
	std::array<PlayerInput, 2> inputs{};
	inputs[0].Move = { 1.0f, 0.0f };
	int controlled = 0;
	int passes = 0;
	int shots = 0;
	float forward = 0.0f;

	for (int i = 0; i < 60 * 90 && !match.Over(); ++i)
	{
		// Held a little, let go, again: passes, and now and then a shot.
		inputs[0].Pass = (i / 12) % 8 == 0;
		inputs[0].Shoot = (i / 30) % 5 == 3;
		inputs[0].Sprint = (i / 60) % 2 == 0;
		match.Step(inputs);
		CheckSane(match);
		int here = 0;

		for (int p = 0; p < MaxPlayers; ++p)
		{
			const PlayerView& player = match.View().Players[static_cast<std::size_t>(p)];

			if (player.Controlled)
			{
				++here;
				SWIM_REQUIRE_EQUAL(TeamOf(p), 0);
				forward += match.View().Now == Phase::Play ? player.Velocity.x : 0.0f;
			}
		}

		SWIM_REQUIRE(here <= 1);
		controlled += here;

		for (const MatchEvent& event : match.TakeEvents())
		{
			const bool mine = event.Player >= 0 && TeamOf(event.Player) == 0;
			passes += mine && event.Kind == MatchEventKind::Pass ? 1 : 0;
			shots += mine && event.Kind == MatchEventKind::Shot ? 1 : 0;
		}

		if (match.View().Now == Phase::Goal)
		{
			match.ContinueFromGoal();
		}
	}

	SWIM_CHECK(controlled > 60 * 45);
	SWIM_CHECK(forward > 0.0f);
	SWIM_CHECK(passes > 0);
	SWIM_CHECK(shots > 0);
}

namespace
{

	struct Tried
	{
		int Shots = 0;
		float Charge = 0.0f; // Mean.
		float Height = 0.0f; // Mean of the most in the half second after.
		int Clears = 0;		 // Kicked away high from the own third.
	};

	// A person who taps the shot near their goal, or at their own end, with things held beside it.
	Tried TapShots(bool chip, bool driven, bool back)
	{
		MatchSetup setup = Quick(6);
		setup.Controls[0] = Control::Person;
		setup.Rules.Style = GameStyle::Classic;
		setup.Tune.Set(Slider::Difficulty, back ? 50.0f : 0.0f, 1); // Or they take the ball while a shot is wound up.
		Match match(setup);
		std::array<PlayerInput, 2> inputs{};
		inputs[0].Chip = chip;
		inputs[0].Driven = driven;
		inputs[0].Sprint = true;
		Tried tried;
		int wait = 0;
		int watch = 0;
		float most = 0.0f;

		for (int i = 0; i < 60 * 60 * 5 && !match.Over(); ++i)
		{
			const MatchSnapshot& view = match.View();
			const int owner = view.Ball.Owner;
			const bool mine = owner >= 0 && TeamOf(owner) == 0 && view.Now == Phase::Play && view.Players[static_cast<std::size_t>(owner)].Doing != Action::KeeperHold;
			const float third = match.Field().HalfLength / 3.0f;
			const bool there = mine && (back ? view.Ball.Position.x < -third - 1.0f : view.Ball.Position.x > third);
			wait = std::max(0, wait - 1);

			if (there && wait == 0)
			{
				wait = 90;
			}

			inputs[0].Move = { 1.0f, 0.0f };
			inputs[0].Shoot = wait > 86;
			match.Step(inputs);

			for (const MatchEvent& event : match.TakeEvents())
			{
				const bool ours = event.Player >= 0 && TeamOf(event.Player) == 0;

				if (ours && event.Kind == MatchEventKind::Shot)
				{
					++tried.Shots;
					tried.Charge += event.Value;
					watch = 30;
					most = 0.0f;
				}

				tried.Clears += ours && event.Kind == MatchEventKind::Lob ? 1 : 0;
			}

			if (watch > 0)
			{
				most = std::max(most, match.View().Ball.Position.y);
				tried.Height += --watch == 0 ? most : 0.0f;
			}

			if (match.View().Now == Phase::Goal)
			{
				match.ContinueFromGoal();
			}
		}

		tried.Charge /= static_cast<float>(std::max(1, tried.Shots));
		tried.Height /= static_cast<float>(std::max(1, tried.Shots));
		return tried;
	}

} // namespace

SWIM_TEST("StrikersSim", "ChipAndDrivenChangeAShot")
{
	const Tried plain = TapShots(false, false, false);
	const Tried chip = TapShots(true, false, false);
	const Tried driven = TapShots(false, true, false);
	const Tried full = TapShots(true, true, false);
	SWIM_REQUIRE(plain.Shots > 2 && chip.Shots > 2 && driven.Shots > 2 && full.Shots > 2);
	SWIM_CHECK(plain.Charge < 0.4f);
	SWIM_CHECK(driven.Charge > plain.Charge + 0.15f);
	SWIM_CHECK(full.Charge > 0.9f);
	SWIM_CHECK(chip.Height > plain.Height + 0.5f);
	SWIM_CHECK(chip.Height > driven.Height + 0.5f);
}

SWIM_TEST("StrikersSim", "AShortShotAtTheOwnEndIsAClearance")
{
	const Tried tried = TapShots(false, false, true);
	SWIM_CHECK(tried.Clears > 2);
	SWIM_CHECK(tried.Clears > tried.Shots);
}

SWIM_TEST("StrikersSim", "TacklesHaveButtonsOfTheirOwn")
{
	// Four matches of a person who runs after the ball with one button: none, shoot, tackle, slide.
	std::array<int, 4> standing{};
	std::array<int, 4> sliding{};

	for (int run = 0; run < 4; ++run)
	{
		MatchSetup setup = Quick(2);
		setup.Controls[0] = Control::Person;
		Match match(setup);
		std::array<PlayerInput, 2> inputs{};

		for (int i = 0; i < 60 * 90 && !match.Over(); ++i)
		{
			const MatchSnapshot& view = match.View();
			const int owner = view.Ball.Owner;
			const bool theirs = owner >= 0 && TeamOf(owner) == 1;
			const bool press = theirs && i % 20 < 5;
			inputs[0].Shoot = run == 1 && press;
			inputs[0].Tackle = run == 2 && press;
			inputs[0].Slide = run == 3 && press;
			match.Step(inputs);

			for (const PlayerView& player : match.View().Players)
			{
				standing[static_cast<std::size_t>(run)] += player.Controlled && player.Doing == Action::StandTackle ? 1 : 0;
				sliding[static_cast<std::size_t>(run)] += player.Controlled && player.Doing == Action::SlideTackle ? 1 : 0;
			}

			(void)match.TakeEvents();

			if (match.View().Now == Phase::Goal)
			{
				match.ContinueFromGoal();
			}
		}
	}

	SWIM_CHECK(standing[2] > standing[1] + 60);
	SWIM_CHECK(standing[2] > standing[0] + 60);
	SWIM_CHECK(sliding[3] > sliding[1] + 60);
}

SWIM_TEST("StrikersSim", "EverySliderAtItsEndsStillPlays")
{
	std::vector<std::future<void>> runs;

	for (const bool high : { false, true })
	{
		for (int group = 0; group < 4; ++group)
		{
			runs.push_back(std::async(std::launch::async,
				[high, group]
				{
					MatchSetup setup = Quick(1);
					Match match(setup);
					Tuning tuning;

					for (const SliderInfo& info : AllSliders())
					{
						if (static_cast<int>(info.Which) % 4 == group)
						{
							tuning.Set(info.Which, high ? info.High : info.Low);
						}
					}

					for (int i = 0; i < 60 * 60 && !match.Over(); ++i)
					{
						if (i == 300)
						{
							match.SetTuning(tuning); // Mid-match, as the pause screen does.
						}

						match.Step();
						CheckSane(match);
					}
				}));
		}
	}

	for (auto& run : runs)
	{
		run.get();
	}
}

SWIM_TEST("StrikersSim", "CupsCrownAChampion")
{
	for (const CupFormat format : { CupFormat::Knockout4, CupFormat::Knockout8, CupFormat::GroupsThenKnockout, CupFormat::League })
	{
		Tournament cup;
		cup.Start(format, 4, 77);
		SWIM_CHECK(cup.Running());
		int guard = 0;

		while (!cup.Finished() && ++guard < 40)
		{
			for (const int index : cup.Current())
			{
				const Fixture fixture = cup.Fixtures()[static_cast<std::size_t>(index)];
				SWIM_REQUIRE(fixture.Home >= 0 && fixture.Away >= 0 && fixture.Home != fixture.Away);
				// Home by a number that depends on who they are; ties are never drawn here.
				const int home = 1 + fixture.Home % 3;
				const int away = 1 + fixture.Away % 3;
				const bool level = home == away;
				cup.Report(index, home + (level ? 1 : 0), away, home + (level ? 1 : 0) > away ? fixture.Home : fixture.Away, false);
			}

			// Half way through a save: nothing is lost.
			Tournament again;
			SWIM_REQUIRE(again.Load(cup.Save()));
			SWIM_CHECK_EQUAL(again.Save(), cup.Save());
			SWIM_REQUIRE(cup.RoundDone());
			cup.Advance();
		}

		SWIM_CHECK(cup.Finished());
		SWIM_CHECK(cup.Champion() >= 0 && cup.Champion() < TeamCount);
	}
}

SWIM_TEST("StrikersSim", "ARoundPlaysAtOnceAndCanBeSwitched")
{
	MatchDay day;

	for (int i = 0; i < 4; ++i)
	{
		MatchSetup setup = Quick(1);
		setup.Seed = 5 + static_cast<std::uint64_t>(i);
		setup.Teams = { i, i + 4 };
		day.Add(i, setup);
	}

	day.Begin(0);

	for (int i = 0; i < 300; ++i)
	{
		day.LiveMatch()->Step();
		day.Advance(TickSeconds);

		if (i % 60 == 30)
		{
			const int next = (day.Live() + 1) % day.Count();
			const std::uint32_t tick = day.Picture(next).Tick;
			day.Watch(next);
			SWIM_REQUIRE_EQUAL(day.Live(), next);
			SWIM_CHECK(day.LiveMatch()->View().Tick >= tick);
		}
	}

	PlayOut(*day.LiveMatch());
	day.Hurry();

	for (int wait = 0; !day.OthersOver() && wait < 3000; ++wait)
	{
		std::this_thread::sleep_for(std::chrono::milliseconds(10));
	}

	SWIM_REQUIRE(day.OthersOver());

	for (int i = 0; i < day.Count(); ++i)
	{
		SWIM_CHECK(day.Info(i).Over);
		SWIM_CHECK(day.Result(i).Winner() >= 0);
	}

	day.End();
}

SWIM_TEST("StrikersSim", "TrainingGoesOnForEver")
{
	for (const ArenaDrill drill : { ArenaDrill::Shooting, ArenaDrill::Defenders, ArenaDrill::Crosses, ArenaDrill::Penalties })
	{
		MatchSetup setup = Quick(1);
		setup.Rules.Lawless = false;
		Match match(setup);
		ArenaCoach coach;
		coach.Begin(match, drill, 0, 9);

		int gaveBack = -1000;
		Action keeperWas = Action::Move;

		for (int i = 0; i < 60 * 240; ++i)
		{
			match.Step();
			CheckSane(match);
			const auto& keeper = match.View().Players[static_cast<std::size_t>(PlayerIndex(1, 0))];
			gaveBack = keeperWas == Action::KeeperHold && keeper.Doing != Action::KeeperHold ? i : gaveBack;

			// The ball it has just given back is the striker's: it goes home first.
			SWIM_CHECK(keeper.Doing != Action::KeeperSmother || i - gaveBack > 120);
			keeperWas = keeper.Doing;
			coach.Tick(match, match.TakeEvents());
		}

		SWIM_CHECK(!match.Over());
		SWIM_CHECK(coach.Attempts() >= 12); // Four minutes: none may last much over fifteen seconds.
		SWIM_CHECK(coach.Goals() > 0);
		SWIM_CHECK(coach.Goals() < coach.Attempts());
	}
}

SWIM_TEST("StrikersSim", "ReplaysShowWhatHappened")
{
	Match match(Quick(2));
	MatchReel reel;
	SWIM_CHECK(reel.Empty());
	std::vector<glm::vec3> ball(4000, glm::vec3(0.0f));

	for (int i = 0; i < 2000; ++i)
	{
		match.Step();
		reel.Add(match.View());
		ball[match.View().Tick] = match.View().Ball.Position;
	}

	SWIM_CHECK_EQUAL(reel.Last(), match.View().Tick);
	SWIM_CHECK(reel.Last() - reel.First() >= 60u * 12u);

	for (std::uint32_t tick = reel.First(); tick <= reel.Last(); tick += 37)
	{
		SWIM_CHECK(glm::distance(reel.At(tick).Ball.Position, ball[tick]) < 1.0e-4f);
	}

	const MatchSnapshot half = Blend(reel.At(reel.Last() - 1), reel.At(reel.Last()), 0.5f);
	SWIM_CHECK(Finite(half.Ball.Position));

	// Both kinds end by themselves, within a sensible time.
	Highlight highlight;
	highlight.Goal = reel.Last() - 60;
	highlight.Kick = highlight.Goal - 40;

	for (const bool last : { false, true })
	{
		ReplayDirector director;

		if (last)
		{
			director.BeginLast(reel, match.Field(), {}, 5.0f);
		}
		else
		{
			director.Begin(reel, highlight, match.Field(), {}, 3);
		}

		SWIM_REQUIRE(director.Playing());
		int frames = 0;

		for (; director.Playing() && frames < 60 * 30; ++frames)
		{
			SWIM_REQUIRE(director.Tick() >= reel.First() && director.Tick() <= reel.Last() + 1.0);
			director.Update(reel.At(director.Tick()), TickSeconds);
			SWIM_REQUIRE(Finite(director.Get().Eye) && Finite(director.Get().Target));
			SWIM_REQUIRE(director.Get().Eye.y > 0.1f);
		}

		SWIM_CHECK(frames > 60 * 2 && frames < 60 * 14);
	}
}

SWIM_TEST("StrikersSim", "TheBroadcastKeepsTheBallInThePicture")
{
	MatchSetup setup = Quick(2);
	Match match(setup);
	MatchCamera camera;
	camera.Start(match.Field(), {}, 5);
	int seen = 0;
	int all = 0;

	while (!match.Over())
	{
		match.Step();

		for (const MatchEvent& event : match.TakeEvents())
		{
			camera.OnEvent(event, match.View());
		}

		Heads heads;

		for (std::size_t i = 0; i < heads.size(); ++i)
		{
			heads[i] = match.View().Players[i].Position + glm::vec3(0.0f, 1.7f, 0.0f);
		}

		camera.Update(match.View(), heads, setup.Tune, TickSeconds, 0);
		(void)camera.TakeCut();
		const View& view = camera.Get();
		SWIM_REQUIRE(Finite(view.Eye) && Finite(view.Target) && view.Fov > 5.0f && view.Fov < 100.0f);
		SWIM_REQUIRE(view.Eye.y > 0.1f);

		if (match.View().Now == Phase::Play && !camera.Close())
		{
			const glm::vec3 f = glm::normalize(view.Target - view.Eye);
			const glm::vec3 r = glm::normalize(glm::cross(f, glm::vec3(0, 1, 0)));
			const glm::vec3 u = glm::cross(r, f);
			const glm::vec3 to = match.View().Ball.Position - view.Eye;
			const float depth = glm::dot(to, f);
			const float half = std::tan(glm::radians(view.Fov) * 0.5f);
			++all;
			seen += depth > 0.0f && std::abs(glm::dot(to, u)) < depth * half && std::abs(glm::dot(to, r)) < depth * half * 1.77f ? 1 : 0;
		}
	}

	SWIM_REQUIRE(all > 1000);
	SWIM_CHECK(static_cast<float>(seen) / static_cast<float>(all) > 0.985f);
}

SWIM_TEST("StrikersSim", "NobodyIsLeftStandingWithTheBall")
{
	// A person who touches nothing: the others must come and take it off them.
	for (int i = 0; i < 6; ++i)
	{
		MatchSetup setup = Quick(3);
		setup.Teams = { i, i + 6 };
		setup.Seed = 40u + static_cast<std::uint32_t>(i);
		setup.Controls[0] = Control::Person;
		Match match(setup);
		int who = -1;
		int held = 0;
		int longest = 0;

		for (int tick = 0; tick < 60 * 150 && !match.Over(); ++tick)
		{
			match.Step();
			(void)match.TakeEvents();
			const MatchSnapshot& view = match.View();
			const int owner = view.Now == Phase::Play && view.Ball.Owner >= 0 && TeamOf(view.Ball.Owner) == 0 ? view.Ball.Owner : -1;
			held = owner >= 0 && owner == who ? held + 1 : 0;
			who = owner;
			longest = std::max(longest, held);
		}

		SWIM_CHECK(longest < 60 * 40);
	}
}

SWIM_TEST("StrikersSim", "EvilTwinsAreToldApart")
{
	const auto light = [](const glm::vec3& c) { return glm::dot(c, glm::vec3(0.3f, 0.59f, 0.11f)); };

	for (int i = 0; i < TeamCount; ++i)
	{
		const TeamInfo& good = GetTeam(i);
		const TeamInfo& evil = GetTeam(EvilOf(i));
		SWIM_CHECK(IsEvil(EvilOf(i)) && !IsEvil(i));
		SWIM_CHECK_EQUAL(ClubOf(EvilOf(i)), i);
		SWIM_CHECK_EQUAL(std::string(evil.Captain), std::string("Evil ") + good.Captain);
		SWIM_CHECK(std::string(evil.Name).starts_with("Evil "));
		SWIM_CHECK(std::string(evil.Short) != good.Short);
		SWIM_CHECK(PlayerName(EvilOf(i), 4) != PlayerName(i, 4));
		// As good as each other.
		SWIM_CHECK(evil.CaptainStats == good.CaptainStats && evil.KeeperStats == good.KeeperStats && evil.Ability == good.Ability);
		// The shirts, and either's shirt against the other's keeper.
		SWIM_CHECK(glm::length(evil.Primary - good.Primary) > 0.45f);
		SWIM_CHECK(std::abs(light(evil.Primary) - light(good.Primary)) > 0.17f);
		SWIM_CHECK(glm::length(evil.Primary - good.Accent) > 0.4f);
		SWIM_CHECK(glm::length(evil.Accent - good.Primary) > 0.4f);
		SWIM_CHECK(glm::length(evil.Accent - good.Accent) > 0.45f);
	}
}

SWIM_TEST("StrikersSim", "GreyWhiteAndBlackHaveOppositesToo")
{
	static League league;
	const std::array<glm::vec3, 5> plain{ glm::vec3(1.0f), glm::vec3(0.0f), glm::vec3(0.5f), glm::vec3(0.22f), glm::vec3(0.75f) };

	for (std::size_t i = 0; i < league.Teams.size(); ++i)
	{
		TeamInfo& team = league.Teams[i];
		team.Name = team.Captain = team.Minion = "Plain";
		team.Primary = plain[i % plain.size()];
		team.Accent = plain[(i / plain.size() + i) % plain.size()];
	}

	AddEvilTwins(league);

	for (std::size_t i = 0; i < league.Teams.size(); ++i)
	{
		const TeamInfo& evil = league.Evil[i].Info;
		SWIM_CHECK(glm::length(evil.Primary - league.Teams[i].Primary) > 0.45f);
		SWIM_CHECK(glm::length(evil.Accent - league.Teams[i].Accent) > 0.45f);

		for (int c = 0; c < 3; ++c)
		{
			SWIM_CHECK(evil.Primary[c] >= 0.0f && evil.Primary[c] <= 1.0f && evil.Accent[c] >= 0.0f && evil.Accent[c] <= 1.0f);
		}
	}
}

SWIM_TEST("StrikersSim", "MirrorMatchesArePlayedOut")
{
	for (const int club : { 0, 3, 11 })
	{
		MatchSetup setup = Quick(2);
		setup.Teams = SidesOf(club, club);
		Match match(setup);
		PlayOut(match);
		SWIM_CHECK_EQUAL(match.Setup().Teams[0], club);
		SWIM_CHECK_EQUAL(match.Setup().Teams[1], EvilOf(club));
		SWIM_CHECK(match.Stats(0).Passes + match.Stats(1).Passes > 0);
	}
}

SWIM_TEST("StrikersSim", "TwelveSidesAreTheirOwn")
{
	std::set<std::string> captains;
	std::set<int> abilities;

	for (int i = 0; i < TeamCount; ++i)
	{
		captains.insert(GetTeam(i).Captain);
		abilities.insert(static_cast<int>(GetTeam(i).Ability));
	}

	SWIM_CHECK_EQUAL(captains.size(), static_cast<std::size_t>(TeamCount));
	SWIM_CHECK_EQUAL(abilities.size(), static_cast<std::size_t>(TeamCount));
}

SWIM_TEST("StrikersSim", "TheBallIsNotGluedToTheFeet")
{
	// Watched over a match: hit ahead and run after, and still mostly under control.
	Match match(Quick(3));
	double sum = 0.0;
	int ticks = 0;
	int away = 0;

	for (int i = 0; i < 60 * 60 * 6 && !match.Over(); ++i)
	{
		match.Step();
		(void)match.TakeEvents();
		const MatchSnapshot& view = match.View();
		const int owner = view.Ball.Owner;

		if (view.Now == Phase::Play && owner >= 0 && SlotOf(owner) > 0)
		{
			const glm::vec3 gap = view.Ball.Position - view.Players[static_cast<std::size_t>(owner)].Position;
			const float d = std::hypot(gap.x, gap.z);
			sum += d;
			++ticks;
			away += d > 1.0f ? 1 : 0;
		}

		if (view.Now == Phase::Goal)
		{
			match.ContinueFromGoal();
		}
	}

	SWIM_REQUIRE(ticks > 600);
	SWIM_CHECK(sum / ticks > 0.45 && sum / ticks < 0.85);
	SWIM_CHECK(away * 20 > ticks); // More than a twentieth of the time it is a real stride away,
	SWIM_CHECK(away * 3 < ticks);  // and less than a third.
}

SWIM_TEST("StrikersSim", "AKnockOnAndAFlickUpLeaveTheFeet")
{
	int knocked = 0;
	int again = 0;
	int up = 0;
	int struck = 0;

	for (int run = 0; run < 12; ++run)
	{
		for (const bool flick : { false, true })
		{
			MatchSetup setup = Quick(4);
			setup.Seed = 40u + static_cast<std::uint32_t>(run);
			setup.Controls[0] = Control::Person;
			Match match(setup);
			Drill drill;
			drill.Start = { flick ? 5.0f : -8.0f, -3.0f };
			match.BeginDrill(drill);
			float most = 0.0f;
			float high = 0.0f;
			bool loose = false;
			bool had = false;
			bool hit = false;

			for (int i = 0; i < 230; ++i)
			{
				std::array<PlayerInput, 2> inputs{};
				inputs[0].Move = { flick ? 0.4f : 1.0f, 0.0f };
				inputs[0].Sprint = !flick;
				inputs[0].Close = flick;
				inputs[0].Chip = flick && i >= 50 && i < 55;
				inputs[0].Skill = i >= 50 && i < 55 ? glm::vec2(1.0f, 0.0f) : glm::vec2(0.0f);
				inputs[0].Shoot = flick && i > 66 && i < 84;
				match.Step(inputs);
				(void)match.TakeEvents();
				const MatchSnapshot& view = match.View();
				const PlayerView& me = view.Players[1];

				if (i > 50)
				{
					const glm::vec3 gap = view.Ball.Position - me.Position;
					most = std::max(most, std::hypot(gap.x, gap.z));
					high = i < 80 ? std::max(high, view.Ball.Position.y) : high;
					loose = loose || view.Ball.Owner < 0;
					had = had || (loose && view.Ball.Owner == 1);
					hit = hit || me.Doing == Action::Volley || me.Doing == Action::BicycleKick || me.Doing == Action::Header;
				}
			}

			if (flick)
			{
				up += high > 1.0f ? 1 : 0;
				struck += hit ? 1 : 0;
			}
			else
			{
				knocked += loose && most > 1.2f ? 1 : 0;
				again += had ? 1 : 0;
			}
		}
	}

	SWIM_CHECK(knocked >= 11);
	SWIM_CHECK(again >= 8);
	SWIM_CHECK(up >= 11);
	SWIM_CHECK(struck >= 10);
}

SWIM_TEST("StrikersSim", "TheGoalThatDecidesItWeighsMost")
{
	MatchSnapshot view;
	view.Half = 1;
	view.ClockLeft = 80.0f;
	view.Teams[0].Score = 1;
	const MatchWeight friendly;
	const MatchWeight final{ true, true, true };
	const float early = Stakes(view, 0, 1, friendly);
	view.Half = 2;
	view.ClockLeft = 5.0f;
	const float winner = Stakes(view, 0, 1, friendly);
	SWIM_CHECK(early < 0.5f && winner > 0.8f);
	SWIM_CHECK(Stakes(view, 0, 1, final) > winner && Stakes(view, 0, 1, final) <= 1.0f);
	view.Teams[1].Score = 1; // An equaliser weighs as much.
	SWIM_CHECK_NEAR(Stakes(view, 1, 1, friendly), winner, 1.0e-4f);
	view.Teams[0].Score = 6; // The sixth against one does not.
	SWIM_CHECK(Stakes(view, 0, 1, friendly) < 0.35f);
}

SWIM_TEST("StrikersSim", "EverySliderHasASection")
{
	std::array<int, static_cast<std::size_t>(SliderGroup::Count)> count{};

	for (const SliderInfo& info : AllSliders())
	{
		SWIM_REQUIRE(info.Group < SliderGroup::Count);
		++count[static_cast<std::size_t>(info.Group)];
	}

	for (const int sliders : count)
	{
		SWIM_CHECK(sliders > 0 && sliders <= 12); // One page each.
	}
}

namespace
{

	MatchSetup Seen(int seed, int minutes, const char* preset = nullptr)
	{
		MatchSetup setup = Quick(minutes);
		setup.Teams = { seed % 12, (seed * 5 + 3) % 12 };
		setup.Seed = static_cast<std::uint64_t>(seed + 1);

		for (const Preset& each : Presets())
		{
			if (preset != nullptr && std::string(each.Name) == preset)
			{
				each.Apply(setup.Rules, setup.Tune);
				setup.Rules.Minutes = minutes;
			}
		}

		return setup;
	}

} // namespace

SWIM_TEST("StrikersSim", "TheBallNeverJumps")
{
	// Off posts, off bodies, into a keeper's hands: it goes there, it is not put there.
	for (int seed = 0; seed < 6; ++seed)
	{
		Match match(Seen(seed, 2));
		MatchSnapshot last = match.View();
		// But for captains who are somewhere else all at once, and take it with them.
		const auto blinks = [](const MatchSnapshot& view) { return view.Ball.Owner >= 0 && view.Players[static_cast<std::size_t>(view.Ball.Owner)].Doing == Action::Ability; };

		for (int i = 0; i < 60 * 60 * 8 && !match.Over(); ++i)
		{
			match.Step();
			bool kicked = false;

			for (const MatchEvent& event : match.TakeEvents())
			{
				kicked = kicked || event.Kind == MatchEventKind::Pass || event.Kind == MatchEventKind::Lob || event.Kind == MatchEventKind::Shot || event.Kind == MatchEventKind::Clearance;
			}

			match.ContinueFromGoal();
			const MatchSnapshot& view = match.View();

			if (last.Now == Phase::Play && view.Now == Phase::Play && view.Cuts == last.Cuts && !blinks(view))
			{
				const float may = std::max(glm::length(last.Ball.Velocity), glm::length(view.Ball.Velocity)) * TickSeconds;
				SWIM_CHECK(glm::distance(view.Ball.Position, last.Ball.Position) < (kicked ? std::max(may, 34.0f * TickSeconds) : may) + 0.3f); // Kicked against a leg within the tick.

				if (glm::distance(view.Ball.Position, last.Ball.Position) >= may + 0.3f)
				{
					std::cerr << "ball: seed " << seed << " tick " << i << " moved " << glm::distance(view.Ball.Position, last.Ball.Position) << " may " << may << " owner " << last.Ball.Owner << " doing " << (last.Ball.Owner >= 0 ? static_cast<int>(last.Players[static_cast<std::size_t>(last.Ball.Owner)].Doing) : -1) << " to " << view.Ball.Owner << " doing " << (view.Ball.Owner >= 0 ? static_cast<int>(view.Players[static_cast<std::size_t>(view.Ball.Owner)].Doing) : -1) << " at " << view.Ball.Position.x << ' ' << view.Ball.Position.y << ' ' << view.Ball.Position.z << ' ' << last.Ball.Position.x << ' ' << last.Ball.Position.y << ' ' << last.Ball.Position.z << '\n';
				}
			}

			last = view;
		}
	}
}

SWIM_TEST("StrikersSim", "KeepersHaveNoHandsOutsideTheirBox")
{
	int held = 0;

	for (int seed = 0; seed < 6; ++seed)
	{
		Match match(Seen(seed, 2, seed % 2 == 0 ? "PRO" : nullptr));
		const Pitch& pitch = match.Field();

		for (int i = 0; i < 60 * 60 * 8 && !match.Over(); ++i)
		{
			match.Step();
			(void)match.TakeEvents();
			match.ContinueFromGoal();
			const MatchSnapshot& view = match.View();
			const int owner = view.Ball.Owner;

			if (view.Now == Phase::Play && owner >= 0 && view.Players[static_cast<std::size_t>(owner)].Doing == Action::KeeperHold)
			{
				++held;
				SWIM_CHECK(std::abs(view.Ball.Position.x) > pitch.HalfLength - pitch.BoxLength - 0.5f);
				SWIM_CHECK(std::abs(view.Ball.Position.z) < pitch.BoxHalfWidth + 0.5f);
			}
		}
	}

	SWIM_CHECK(held > 60);
}

SWIM_TEST("StrikersSim", "SuperStrikesCanBeSaved")
{
	int strikes = 0;
	int goals = 0;

	for (int seed = 0; seed < 16; ++seed)
	{
		Match match(Seen(seed, 3));

		for (int i = 0; i < 60 * 60 * 12 && !match.Over(); ++i)
		{
			match.Step();
			match.ContinueFromGoal();

			for (const MatchEvent& event : match.TakeEvents())
			{
				strikes += event.Kind == MatchEventKind::SuperStrike ? 1 : 0;
			}
		}

		for (const GoalRecord& goal : match.Goals())
		{
			goals += goal.Super ? 1 : 0;
		}
	}

	SWIM_REQUIRE(strikes > 10);
	SWIM_CHECK(goals * 10 > strikes * 2); // Still the best chance there is,
	SWIM_CHECK(goals * 10 < strikes * 8); // and no more than that.
}

SWIM_TEST("StrikersSim", "PassesGoWhereTheStickPoints")
{
	// A person passes ahead, up, down and back: it leaves that way, and soon.
	double off = 0.0;
	double ticks = 0.0;
	int asked = 0;
	int sent = 0;

	for (int seed = 0; seed < 6; ++seed)
	{
		MatchSetup setup = Seen(seed, 3);
		setup.Controls[0] = Control::Person;
		Match match(setup);
		std::array<PlayerInput, 2> inputs{};
		int wait = 30;
		int pressed = -1;
		int turn = 0;

		for (int i = 0; i < 60 * 60 * 6 && !match.Over(); ++i)
		{
			const MatchSnapshot& view = match.View();
			const int owner = view.Ball.Owner;
			const bool mine = view.Now == Phase::Play && owner >= 0 && TeamOf(owner) == 0 && SlotOf(owner) > 0;
			inputs[0].Pass = false;

			if (pressed >= 0 && i - pressed > 45)
			{
				pressed = -1;
			}

			if (mine && pressed < 0 && --wait <= 0)
			{
				inputs[0].Move = HeadingVector(static_cast<float>(turn++ % 8) * Pi / 4.0f);
				inputs[0].Pass = true;
				pressed = i;
				wait = 40;
				++asked;
			}

			match.Step(inputs);
			match.ContinueFromGoal();

			for (const MatchEvent& event : match.TakeEvents())
			{
				if (event.Kind == MatchEventKind::Pass && pressed >= 0 && event.Player >= 0 && TeamOf(event.Player) == 0)
				{
					off += std::abs(WrapAngle(HeadingOf(Flat(match.View().Ball.Velocity)) - HeadingOf(inputs[0].Move)));
					ticks += i - pressed;
					++sent;
					pressed = -1;
				}
			}
		}
	}

	SWIM_REQUIRE(asked > 40);
	SWIM_CHECK(sent * 10 > asked * 7);
	SWIM_CHECK(off / sent < 0.38);	// Radians, with a mate looked for near the line.
	SWIM_CHECK(ticks / sent < 25.0);
}

SWIM_TEST("StrikersSim", "EveryBreakCanBeSkipped")
{
	std::set<Phase> seen;

	for (int seed = 0; seed < 5; ++seed)
	{
		MatchSetup setup = Seen(seed, 2, "PRO");
		setup.Fast = false;
		Match match(setup);
		int stuck = 0;

		for (int i = 0; i < 60 * 60 * 12 && !match.Over(); ++i)
		{
			const Phase now = match.View().Now;

			if (now != Phase::Play && match.Skip())
			{
				seen.insert(now);
			}

			match.Step();
			(void)match.TakeEvents();
			// Nobody who keeps pressing waits for more than a few seconds, whatever it is.
			stuck = match.View().Now == Phase::Play ? 0 : stuck + 1;
			SWIM_REQUIRE(stuck < 60 * 7);
		}
	}

	SWIM_CHECK(seen.count(Phase::WalkOn) == 1);
	SWIM_CHECK(seen.count(Phase::Goal) == 1);
	SWIM_CHECK(seen.count(Phase::Stoppage) == 1);
}

#include "Engine/Commands/CommandRegistry.h"
#include "Engine/Commands/ConsoleVariable.h"
#include "StrikersBindings.h"
#include "StrikersCommands.h"
#include "StrikersSession.h"
#include "Tests/Framework/Test.h"

#include <string>
#include <vector>

// What Super Strikers keeps between runs, and the matches it makes of it.
namespace
{

	using namespace SuperStrikers;

	// The session is the program's own: each test starts from a fresh one and leaves a fresh one.
	struct Fresh
	{
		Fresh() { Clear(); }
		~Fresh() { Clear(); }

		static void Clear()
		{
			CurrentSession() = {};
			GetCareer() = {};
			CurrentBindings().Reset();
		}
	};

	const char* const Garbage[] = { "", " ", "nonsense", "-", "99999999999999999999999 -99999999999999999999", "1 2 x 3", "nan inf nan inf nan inf nan inf", "=;=;=/=/=", "\xff\xfe\x01 5", "-1 -1 -1 -1 -1 -1 -1 -1 -1 -1 -1 -1 -1 -1 -1 -1 -1 -1 -1 -1",
		"9999 9999 9999 9999 9999 9999 9999 9999 9999 9999 9999 9999 9999 9999 9999 9999 9999 9999 9999" };

	void Set(Swim::Commands::CommandRegistry& commands, const char* name, const std::string& text)
	{
		auto* variable = commands.FindVariable(name);
		SWIM_REQUIRE(variable != nullptr);
		variable->SetString(text);
	}

	std::string Get(Swim::Commands::CommandRegistry& commands, const char* name)
	{
		auto* variable = commands.FindVariable(name);
		return variable ? variable->GetString() : std::string("missing");
	}

	bool Sane(const Session& s)
	{
		return s.Home >= 0 && s.Home < TeamCount && s.Away >= 0 && s.Away < TeamCount && s.Stadium >= -1 && s.Stadium < StadiumCount && s.Rules.Minutes >= 1 && s.Rules.Minutes <= 60
			&& s.PresetIndex >= -1 && s.PresetIndex < static_cast<int>(Presets().size()) && s.CupMinutes >= 0 && s.CupMinutes <= 20 && s.Sky.Rain >= 0.0f && s.Sky.Rain <= 1.0f && s.Sky.Hour >= 0.0f && s.Sky.Hour <= 24.0f;
	}

} // namespace

SWIM_TEST("Strikers", "AMirrorMatchIsAgainstTheEvilTwin")
{
	const Fresh fresh;
	Swim::Commands::CommandRegistry commands;
	RegisterSession(commands);
	Session& s = CurrentSession();

	for (const PlayMode mode : { PlayMode::Exhibition, PlayMode::Watch, PlayMode::Arena })
	{
		for (int club = 0; club < TeamCount; ++club)
		{
			s.Mode = mode;
			s.Home = s.Away = club;
			const MatchSetup setup = MakeSetup(s);
			SWIM_CHECK_EQUAL(setup.Teams[0], club);
			SWIM_CHECK_EQUAL(setup.Teams[1], EvilOf(club));
			s.Away = (club + 1) % TeamCount;
			SWIM_CHECK_EQUAL(MakeSetup(s).Teams[1], s.Away);
		}
	}

	// What is picked is kept as picked.
	s.Home = s.Away = 7;
	SaveSession();
	const std::string kept = Get(commands, "strikers_options");
	s.Home = 1;
	s.Away = 2;
	SaveSession();
	Set(commands, "strikers_options", kept);
	SWIM_CHECK_EQUAL(s.Home, 7);
	SWIM_CHECK_EQUAL(s.Away, 7);
}

SWIM_TEST("Strikers", "SessionSurvivesARestart")
{
	const Fresh fresh;
	std::vector<std::pair<const char*, std::string>> kept;

	{
		Swim::Commands::CommandRegistry commands;
		RegisterSession(commands);
		Session& s = CurrentSession();
		s.Home = 5;
		s.Away = 9;
		s.PlayerAway = s.Manager = true;
		s.Stadium = -1;
		s.PresetIndex = -1;
		s.Drill = ArenaDrill::Crosses;
		s.Music = MusicWhen::Always;
		s.Replays = s.Prompts = s.Commentary = false;
		s.CupMinutes = 7;
		s.Rules.Minutes = 9;
		s.Rules.BlueCards = true;
		s.Rules.Lawless = false;
		s.Rules.Walls = false;
		s.Rules.Goals = GoalSize::Full;
		s.Sky.Rain = 0.75f;
		s.Sky.Hour = 3.5f;
		s.Tune.Set(Slider::ShotPower, 125.0f, 0);
		s.Tune.Set(Slider::ShotPower, 75.0f, 1);
		s.Cup.Start(CupFormat::GroupsThenKnockout, 5, 42u);
		s.Cup.Report(s.Cup.Current().front(), 2, 1, s.Cup.Fixtures().front().Home, false);
		GetCareer() = { 12, 7, 31, 4, 2, 19, 0x25u };
		CurrentBindings().Assign(Act::Shoot, 1, Swim::Platform::KeyCode::K);
		SaveSession();

		for (const char* name : { "strikers_rules", "strikers_tuning", "strikers_weather", "strikers_options", "strikers_cup_save", "strikers_career", "strikers_controls" })
		{
			kept.emplace_back(name, Get(commands, name));
			SWIM_CHECK(!kept.back().second.empty());
		}
	}

	const Session before = CurrentSession();
	Fresh::Clear();
	Swim::Commands::CommandRegistry commands;
	RegisterSession(commands);

	for (const auto& [name, text] : kept)
	{
		Set(commands, name, text);
	}

	const Session& s = CurrentSession();
	SWIM_CHECK_EQUAL(s.Home, 5);
	SWIM_CHECK_EQUAL(s.Away, 9);
	SWIM_CHECK(s.PlayerAway && s.Manager);
	SWIM_CHECK_EQUAL(s.Stadium, -1);
	SWIM_CHECK_EQUAL(s.PresetIndex, -1);
	SWIM_CHECK(s.Drill == ArenaDrill::Crosses);
	SWIM_CHECK(s.Music == MusicWhen::Always);
	SWIM_CHECK(!s.Replays && !s.Prompts && !s.Commentary && s.PowerBar && s.MusicFromStadium);
	SWIM_CHECK_EQUAL(s.CupMinutes, 7);
	SWIM_CHECK(s.Rules == before.Rules);
	SWIM_CHECK_NEAR(s.Sky.Rain, 0.75f, 0.01f);
	SWIM_CHECK_NEAR(s.Sky.Hour, 3.5f, 0.05f);
	SWIM_CHECK_NEAR(s.Tune.Get(Slider::ShotPower, 0), before.Tune.Get(Slider::ShotPower, 0), 0.01f);
	SWIM_CHECK_NEAR(s.Tune.Get(Slider::ShotPower, 1), before.Tune.Get(Slider::ShotPower, 1), 0.01f);
	SWIM_CHECK(s.Cup.Running());
	SWIM_CHECK_EQUAL(s.Cup.Player(), 5);
	SWIM_CHECK_EQUAL(s.Cup.Save(), before.Cup.Save());
	SWIM_CHECK_EQUAL(GetCareer().Matches, 12);
	SWIM_CHECK_EQUAL(GetCareer().Goals, 31);
	SWIM_CHECK_EQUAL(GetCareer().ArenaBest, 19);
	SWIM_CHECK_EQUAL(GetCareer().CupsWith, 0x25u);
	SWIM_CHECK(CurrentBindings().Get(Act::Shoot, 1) == Press(Swim::Platform::KeyCode::K));
	SWIM_CHECK(CurrentBindings().IsUsual(Act::Pass));
}

SWIM_TEST("Strikers", "GarbageInTheConfigIsHarmless")
{
	const Fresh fresh;
	Swim::Commands::CommandRegistry commands;
	RegisterSession(commands);

	for (const char* text : Garbage)
	{
		for (const char* name : { "strikers_rules", "strikers_tuning", "strikers_weather", "strikers_options", "strikers_cup_save", "strikers_career", "strikers_controls" })
		{
			Set(commands, name, text);
			SWIM_CHECK(Sane(CurrentSession()));
			SWIM_CHECK(GetCareer().Wins <= GetCareer().Matches && GetCareer().Matches >= 0);
			SWIM_CHECK(!CurrentBindings().HasClash());

			for (const SliderInfo& info : AllSliders())
			{
				const float value = CurrentSession().Tune.Get(info.Which, 0);
				SWIM_CHECK(value >= info.Low - 0.001f && value <= info.High + 0.001f);
			}
		}
	}

	SWIM_CHECK(!CurrentSession().Cup.Running());
}

SWIM_TEST("Strikers", "EveryModeMakesItsMatch")
{
	const Fresh fresh;
	Session& s = CurrentSession();
	s.Home = 3;
	s.Away = 8;
	s.Stadium = -1;

	MatchSetup setup = MakeSetup(s);
	SWIM_CHECK_EQUAL(setup.Teams[0], 3);
	SWIM_CHECK_EQUAL(setup.Teams[1], 8);
	SWIM_CHECK_EQUAL(setup.Stadium, static_cast<int>(GetTeam(3).Home));
	SWIM_CHECK(setup.Controls[0] == Control::Person && setup.Controls[1] == Control::Computer);

	s.PlayerAway = true;
	setup = MakeSetup(s);
	SWIM_CHECK(setup.Controls[0] == Control::Computer && setup.Controls[1] == Control::Person);

	// On the touchline the computer moves everybody.
	s.Manager = true;
	setup = MakeSetup(s);
	SWIM_CHECK(setup.Controls[0] == Control::Computer && setup.Controls[1] == Control::Computer);
	s.Manager = false;
	s.Autopilot = true;
	setup = MakeSetup(s);
	SWIM_CHECK(setup.Controls[1] == Control::Computer);
	s.Autopilot = false;

	s.Mode = PlayMode::Watch;
	setup = MakeSetup(s);
	SWIM_CHECK(setup.Controls[0] == Control::Computer && setup.Controls[1] == Control::Computer);

	s.Mode = PlayMode::Arena;
	setup = MakeSetup(s);
	SWIM_CHECK(setup.Controls[0] == Control::Person);

	// A cup's match brings its own sides, ground and seed, whatever the menu says.
	s.Mode = PlayMode::Cup;
	s.Cup.Start(CupFormat::Knockout8, 6, 77u);
	s.CupMinutes = 5;

	for (const int index : s.Cup.Current())
	{
		s.CupFixture = index;
		setup = MakeSetup(s);
		const Fixture& fixture = s.Cup.Fixtures()[static_cast<std::size_t>(index)];
		SWIM_CHECK_EQUAL(setup.Teams[0], fixture.Home);
		SWIM_CHECK_EQUAL(setup.Teams[1], fixture.Away);
		SWIM_CHECK_EQUAL(setup.Seed, fixture.Seed);
		SWIM_CHECK_EQUAL(setup.Rules.Minutes, 5);
		SWIM_CHECK(setup.Knockout);
		SWIM_CHECK_EQUAL(setup.Controls[0] == Control::Person, fixture.Home == 6);
		SWIM_CHECK_EQUAL(setup.Controls[1] == Control::Person, fixture.Away == 6);
	}

	s.CupFixture = 999; // Nothing like it: still a match.
	setup = MakeSetup(s);
	SWIM_CHECK(setup.Teams[0] != setup.Teams[1]);
}

SWIM_TEST("Strikers", "CommandsAreThere")
{
	const Fresh fresh;
	Swim::Commands::CommandRegistry commands;
	RegisterCommands(commands);
	SWIM_CHECK_EQUAL(LogLevel(), 0);
	Set(commands, "strikers_log", "2");

	for (const char* name : { "strikers_rules", "strikers_tuning", "strikers_weather", "strikers_options", "strikers_cup_save", "strikers_career", "strikers_controls", "strikers_music_folder", "strikers_log" })
	{
		SWIM_CHECK(commands.FindVariable(name) != nullptr);
	}

	SetMenuPage("board");
	SWIM_CHECK_EQUAL(TakeMenuPage(), std::string("board"));
	SWIM_CHECK(TakeMenuPage().empty());
}

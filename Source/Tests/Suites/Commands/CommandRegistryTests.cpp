#include "Engine/Commands/CommandRegistry.h"
#include "Engine/Commands/OlderSettings.h"
#include "Tests/Framework/Test.h"

#include <filesystem>
#include <fstream>
#include <iterator>
#include <stdexcept>

SWIM_TEST("Commands.Registry", "PlainAndWrappedCommandsPreserveQuotedArguments")
{
	Swim::Commands::CommandRegistry registry;
	std::vector<std::string> received;
	registry.Register("run", [&](const std::vector<std::string>& args) { received = args; });
	SWIM_CHECK(registry.ParseAndDispatch("run one two"));
	SWIM_CHECK((received == std::vector<std::string>{ "one", "two" }));

	// Bind the raw string to a name before handing it to ParseAndDispatch. A
	// raw string containing literal '(' / ')' characters, passed directly as
	// a macro argument, can make MSVC's legacy (non-conforming) preprocessor
	// mis-scan the SWIM_CHECK(...) argument boundary and split the token
	// stream mid-literal -- it never reaches the compiler proper as one
	// string. Passing a plain identifier sidesteps that entirely.
	const std::string_view quotedArgsCommand =
		R"cmd( (run "" "Enemy (Grunt)" "a\"b" "C:\models\mesh") )cmd";
	SWIM_CHECK(registry.ParseAndDispatch(quotedArgsCommand));
	SWIM_CHECK((received == std::vector<std::string>{ "", "Enemy (Grunt)", "a\"b", "C:\\models\\mesh" }));
	SWIM_CHECK(registry.ParseAndDispatch("(run)"));
	SWIM_CHECK(received.empty());
}

SWIM_TEST("Commands.Registry", "MalformedCommandsNeverInvokeHandlers")
{
	Swim::Commands::CommandRegistry registry;
	int calls = 0;
	registry.Register("run", [&](const auto&) { ++calls; });

	for (const auto* invalid : { "", "  ", "()", "(run", "run)", "(run))", "run (arg)", "run \"unterminated", "unknown" })
	{
		SWIM_CHECK(!registry.ParseAndDispatch(invalid));
	}

	SWIM_CHECK(!registry.ParseAndDispatch(std::string_view("run\0x", 5)));
	SWIM_CHECK_EQUAL(calls, 0);
}

SWIM_TEST("Commands.Registry", "ReplacementAndSelfRemovalKeepExecutingCallbackAlive")
{
	Swim::Commands::CommandRegistry registry;
	int result = 0;
	registry.Register("run", [&](const auto&) { result = 1; });
	registry.Register("run", [&](const auto&)
	{
		registry.Clear();
		result = 2;
	});
	SWIM_CHECK(registry.Dispatch("run", {}));
	SWIM_CHECK_EQUAL(result, 2);
	SWIM_CHECK(!registry.Dispatch("run", {}));
	registry.Register("run", [&](const auto&) { result = 3; });
	SWIM_CHECK(registry.Unregister("run"));
	SWIM_CHECK(!registry.Unregister("run"));
	SWIM_CHECK(!registry.Dispatch("run", {}));
}

SWIM_TEST("Commands.Registry", "InvalidRegistrationAndHandlerFailuresRemainExplicit")
{
	Swim::Commands::CommandRegistry registry;
	SWIM_CHECK_THROWS(registry.Register("", [](const auto&) {}), std::invalid_argument);
	SWIM_CHECK_THROWS(registry.Register("two words", [](const auto&) {}), std::invalid_argument);
	SWIM_CHECK_THROWS(registry.Register("run", {}), std::invalid_argument);
	registry.Register("run", [](const auto&) { throw std::runtime_error("handler failed"); });
	SWIM_CHECK_THROWS(registry.Dispatch("run", {}), std::runtime_error);
}

SWIM_TEST("Commands.Registry", "SessionOverridesBeatConfigLinesAndAreNotSaved")
{
	using Swim::Commands::VariableFlags;
	Swim::Commands::CommandRegistry registry;
	auto& mode = registry.AddEnum("test_mode", { "windowed", "borderless" }, 0, "Mode", "Test", VariableFlags::Saved);
	auto& size = registry.AddInt("test_size", 1, 0, 9, "Size", "Test", VariableFlags::Saved);
	SWIM_CHECK(registry.OverrideForSession("test_mode", "windowed"));
	SWIM_CHECK(!registry.OverrideForSession("missing", "1"));

	registry.ExecuteConfigLine("test_mode borderless");
	registry.ExecuteConfigLine("test_size 4");
	SWIM_CHECK(mode.GetEnum() == 0 && size.GetInt() == 4);
	SWIM_CHECK(registry.IsSessionOverride("test_mode"));

	// The config keeps its own value for the overridden variable.
	const auto path = std::filesystem::temp_directory_path() / "swim-session-override-test.cfg";
	SWIM_REQUIRE(registry.SaveConfig(path));
	std::ifstream file(path);
	const std::string text((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
	file.close();
	std::filesystem::remove(path);
	SWIM_CHECK(text.find("test_mode borderless") != std::string::npos && text.find("test_size 4") != std::string::npos);

	// A deliberate change ends the override, and that value is what gets saved.
	mode.SetEnum(1u);
	SWIM_CHECK(!registry.IsSessionOverride("test_mode"));
	registry.ExecuteConfigLine("test_mode windowed");
	SWIM_CHECK(mode.GetEnum() == 0);
}

SWIM_TEST("Commands.OlderSettings", "TakesOnlyVariablesWithThePrefixes")
{
	using Swim::Commands::VariableFlags;
	const auto top = std::filesystem::temp_directory_path() / "swim-older-settings-test";
	std::filesystem::remove_all(top);
	const auto root = top / "Racer" / "Racer" / "";
	const auto older = Swim::Commands::FindOlderSettings(root, "Studio/Arcade");
	SWIM_CHECK(older == top / "Studio" / "Arcade" / "config.cfg");
	SWIM_CHECK(Swim::Commands::FindOlderSettings(top / "Racer" / "Racer", "Studio/Arcade") == older);

	for (const char* bad : { "", ".", "..", "../Studio", "Studio/../../Other", "/Studio", "C:/Studio", "C:Studio" })
	{
		SWIM_CHECK(Swim::Commands::FindOlderSettings(root, bad).empty());
	}

	const std::string text = "racing_wins 7\r\nracing_name \"Two Words\"\nracing_later 3\nracing_go now\nracing_empty\n"
							 "client.device_id secret\ndemo_volume 0.25\nother_racing_wins 9\nbind F1 racing_go\n";
	std::filesystem::create_directories(older.parent_path());
	std::ofstream(older, std::ios::binary) << text;

	Swim::Commands::CommandRegistry registry;
	int calls = 0;
	registry.Register("racing_go", [&](const auto&) { ++calls; });
	auto& wins = registry.AddInt("racing_wins", 0, 0, 100, "Wins", "Test", VariableFlags::Saved);
	auto& name = registry.AddString("racing_name", "", "Name", "Test", VariableFlags::Saved);
	auto& volume = registry.AddFloat("demo_volume", 0.5, 0.0, 1.0, "Volume", "Test", VariableFlags::Saved);
	const std::vector<std::string> none{ "", "r", "ra" };
	SWIM_CHECK_EQUAL(Swim::Commands::ImportOlderSettings(registry, older, none), std::size_t{ 0 });
	const std::vector<std::string> prefixes{ "racing_", "demo_volume" };
	SWIM_CHECK_EQUAL(Swim::Commands::ImportOlderSettings(registry, older, prefixes), std::size_t{ 4 });
	SWIM_CHECK(wins.GetInt() == 7 && name.ToString() == "Two Words" && volume.GetFloat() == 0.25f && calls == 0);

	// Also what registers later, and nothing else, is written to the new file.
	const auto path = top / "new.cfg";
	SWIM_REQUIRE(registry.SaveConfig(path));
	std::ifstream saved(path);
	const std::string copy((std::istreambuf_iterator<char>(saved)), std::istreambuf_iterator<char>());
	SWIM_CHECK(copy.find("racing_later 3") != std::string::npos);
	SWIM_CHECK(copy.find("device_id") == std::string::npos && copy.find("other_") == std::string::npos && copy.find("bind") == std::string::npos);
	std::ifstream again(older, std::ios::binary);
	SWIM_CHECK(std::string((std::istreambuf_iterator<char>(again)), std::istreambuf_iterator<char>()) == text);
	SWIM_CHECK_EQUAL(Swim::Commands::ImportOlderSettings(registry, top / "nowhere.cfg", prefixes), std::size_t{ 0 });
	saved.close();
	again.close();
	std::filesystem::remove_all(top);
}

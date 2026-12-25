#include "Tests/Fixtures/TemporaryFolder.h"
#include "Tests/Framework/Test.h"

#include "Editor/Core/EditOperations.h"
#include "Editor/Core/EditSession.h"
#include "Editor/Core/GameBuild.h"
#include "Engine/Platform/AtomicFile.h"
#include "Engine/Platform/Process.h"
#include "Engine/Systems/Project/Project.h"
#include "Host/ModuleHost.h"

#include <chrono>
#include <string>
#include <thread>
#include <vector>

using namespace SwimEditor;

SWIM_TEST("GameCode", "PlacesInCompilerOutput")
{
	const auto error = FindSourcePlace("C:\\a (b)\\Game.cpp(12): error C2065: 'x': undeclared identifier");
	SWIM_REQUIRE(error.has_value());
	SWIM_CHECK(error->File == "C:\\a (b)\\Game.cpp" && error->Line == 12 && error->Column == 0);

	const auto column = FindSourcePlace("        D:/Game.h(7,31): note: see declaration");
	SWIM_REQUIRE(column.has_value());
	SWIM_CHECK(column->File == "D:/Game.h" && column->Line == 7 && column->Column == 31);

	const auto cmake = FindSourcePlace("CMake Error at C:/x/CMakeLists.txt:4 (find_package):");
	SWIM_REQUIRE(cmake.has_value());
	SWIM_CHECK(cmake->File == "C:/x/CMakeLists.txt" && cmake->Line == 4);

	SWIM_CHECK(!FindSourcePlace("Game.cpp.obj : error LNK2019: unresolved external symbol f(12)"));
	SWIM_CHECK(!FindSourcePlace("[Editor] Opened Scenes/Main.swimscene (4 entities)"));
	SWIM_CHECK(!FindSourcePlace("("));
	SWIM_CHECK(!FindSourcePlace(""));

	SWIM_CHECK(ClassifyBuildLine("a.cpp(1): fatal error C1083: no such file") == OutputKind::Error);
	SWIM_CHECK(ClassifyBuildLine("a.obj : error LNK2019: unresolved") == OutputKind::Error);
	SWIM_CHECK(ClassifyBuildLine("a.cpp(1): warning C4100: unused") == OutputKind::Warning);
	SWIM_CHECK(ClassifyBuildLine("Errors.cpp") == OutputKind::Info);
}

SWIM_TEST("GameCode", "CodeNames")
{
	SWIM_CHECK(Engine::MakeCodeName("My Game") == "MyGame");
	SWIM_CHECK(Engine::MakeCodeName("2nd Game") == "Game2ndGame");
	SWIM_CHECK(Engine::MakeCodeName("-") == "Game");
	SWIM_CHECK(!Engine::IsCodeName("2a") && !Engine::IsCodeName("a b") && !Engine::IsCodeName("") && Engine::IsCodeName("a_2"));
}

SWIM_TEST("GameCode", "StarterCodeKeepsWhatIsThere")
{
	Swim::Tests::TemporaryFolder folder;
	std::string error;
	SWIM_REQUIRE(Swim::Platform::WriteFileAtomic(folder.Get() / "CMakeLists.txt", "# mine\n"));
	SWIM_REQUIRE(WriteStarterCode(folder.Get(), "Pong", &error));
	SWIM_CHECK(Swim::Platform::ReadWholeTextFile(folder.Get() / "CMakeLists.txt") == "# mine\n");
	const auto code = Swim::Platform::ReadWholeTextFile(folder.Get() / "Source/Pong.cpp");
	SWIM_REQUIRE(code.has_value());
	SWIM_CHECK(code->find("SWIM_GAME(Pong)") != std::string::npos && code->find('@') == std::string::npos);
}

SWIM_TEST("GameCode", "ModulesThatDoNotFitAreRefusedInWords")
{
	Engine::SwimModuleInfo info{};
	info.Magic = Engine::GameModuleMagic;
	info.Version = Engine::GameModuleVersion;
	info.EngineId = "aaaa";
	info.Game = "Pong";
	SWIM_CHECK(SwimHost::CheckModule(&info, "Pong", "aaaa").empty());
	SWIM_CHECK(SwimHost::CheckModule(&info, "Pong", "bbbb").find("another version of the engine") != std::string::npos);
	SWIM_CHECK(SwimHost::CheckModule(&info, "Tennis", "aaaa").find("'Pong'") != std::string::npos);
	SWIM_CHECK(!SwimHost::CheckModule(nullptr, "Pong", "aaaa").empty());
	info.Version = Engine::GameModuleVersion + 1;
	SWIM_CHECK(SwimHost::CheckModule(&info, "Pong", "aaaa").find("generation") != std::string::npos);
}

SWIM_TEST("GameCode", "ABuildThatCannotStartSaysWhy")
{
	Swim::Tests::TemporaryFolder folder;
	const auto run = [&]
	{
		GameBuild build;
		SWIM_REQUIRE(build.Start(folder.Get(), "Pong", folder.Get() / "NoSdk"));
		SWIM_CHECK(!build.Start(folder.Get(), "Pong", {})); // One at a time.

		for (int i = 0; i < 1000; ++i)
		{
			if (auto result = build.TakeResult())
			{
				return *result;
			}

			std::this_thread::sleep_for(std::chrono::milliseconds(5));
		}

		throw std::runtime_error("the build never ended");
	};
	SWIM_CHECK(run().Problem.find("CMakeLists.txt") != std::string::npos);
	SWIM_REQUIRE(WriteStarterCode(folder.Get(), "Pong", nullptr));
	const auto result = run();
	SWIM_CHECK(!result.Ok && result.Problem.find("Sdk") != std::string::npos);
}

SWIM_TEST("GameCode", "NewTypesChangeTheSceneWithoutAStep")
{
	EditSession session;
	Engine::SceneDocument document;
	Engine::EntityRecord record;
	record.Id = document.NewId();
	record.Components.push_back({ "Hover", 1, {} });
	document.Insert(record);
	session.Open(std::move(document));
	{
		EditScope scope(session, "Rename");
		record.Name = "Later";
		session.Put(record);
	}
	session.Undo();
	session.MarkSaved();
	session.Migrate(
		[](Engine::ComponentRecord& component)
		{
			component.Version = 2;
			return true;
		});
	SWIM_CHECK(!session.IsDirty() && session.GetPosition() == 0);
	SWIM_CHECK(session.GetDocument().Find(record.Id)->Components[0].Version == 2);
	session.Redo();
	SWIM_CHECK(session.GetDocument().Find(record.Id)->Name == "Later");
	SWIM_CHECK(session.GetDocument().Find(record.Id)->Components[0].Version == 2); // Those in the history too.
}

#ifdef _WIN32

SWIM_TEST("Process", "ExitCodesLinesAndCancel")
{
	const std::string fails[] = { "cmd.exe", "/d", "/c", "echo one& echo two& exit 3" };
	const auto plain = Swim::Platform::RunProcess(fails);
	SWIM_REQUIRE(plain.Started);
	SWIM_CHECK(plain.ExitCode == 3);
	SWIM_CHECK(plain.Output.find("two") != std::string::npos);

	std::vector<std::string> lines;
	Swim::Platform::ProcessOptions options;
	options.OnLine = [&](std::string_view line)
	{
		lines.emplace_back(line);
	};
	SWIM_CHECK(Swim::Platform::RunProcess(fails, options).ExitCode == 3);
	SWIM_REQUIRE(lines.size() == 2);
	SWIM_CHECK(lines[1] == "two");

	lines.clear();
	options.Environment = { { "SWIM_TEST_VALUE", "a b" } };
	const std::string shows[] = { "cmd.exe", "/d", "/c", "echo %SWIM_TEST_VALUE%" };
	SWIM_CHECK(Swim::Platform::RunProcess(shows, options).ExitCode == 0);
	SWIM_REQUIRE(lines.size() == 1);
	SWIM_CHECK(lines[0] == "a b");

	// The program that is ended has started another one, which holds the pipe as well.
	const std::string waits[] = { "cmd.exe", "/d", "/c", "ping -n 30 127.0.0.1" };
	std::atomic<bool> cancel = false;
	options.Cancel = &cancel;
	const auto start = std::chrono::steady_clock::now();
	std::thread stopper(
		[&]
		{
			std::this_thread::sleep_for(std::chrono::milliseconds(200));
			cancel = true;
		});
	const auto cancelled = Swim::Platform::RunProcess(waits, options);
	stopper.join();
	SWIM_CHECK(cancelled.Cancelled && cancelled.ExitCode != 0);
	SWIM_CHECK(std::chrono::steady_clock::now() - start < std::chrono::seconds(10));

	const std::string missing[] = { "no-such-program-at-all.exe" };
	SWIM_CHECK(!Swim::Platform::RunProcess(missing).Started);
}

#endif

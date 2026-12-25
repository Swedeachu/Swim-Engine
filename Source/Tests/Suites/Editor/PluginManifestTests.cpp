#include "Tests/Fixtures/TemporaryFolder.h"
#include "Tests/Framework/Test.h"

#include "Editor/Core/PluginManifest.h"
#include "Engine/Platform/AtomicFile.h"

using namespace SwimEditor;

namespace
{

	SWIM_TEST("Editor.Plugins", "AStarterPluginIsWrittenAndReadBack")
	{
		const Swim::Tests::TemporaryFolder folder;
		std::string error;
		SWIM_CHECK(WriteStarterPlugin(folder.Get() / "Ruler", "Ruler", &error));
		const auto manifest = ReadPluginManifest(folder.Get() / "Ruler", &error);
		SWIM_REQUIRE(manifest.has_value());
		SWIM_CHECK_EQUAL(manifest->Name, std::string("Ruler"));
		SWIM_CHECK(manifest->NeedsGame.empty());
		SWIM_CHECK(std::filesystem::exists(manifest->Folder / "CMakeLists.txt"));

		// Somebody's work is never written over.
		SWIM_CHECK(!WriteStarterPlugin(folder.Get() / "Ruler", "Ruler", &error));
		SWIM_CHECK(!error.empty());
	}

	SWIM_TEST("Editor.Plugins", "AManifestThatIsNotRightSaysSo")
	{
		const Swim::Tests::TemporaryFolder folder;
		std::string error;
		const auto bad = folder.Get() / "Bad";
		std::filesystem::create_directories(bad);
		SWIM_CHECK(!ReadPluginManifest(bad, &error));
		SWIM_CHECK(!error.empty());

		// No format, a newer one, not the folder's name, a game's name that is not one in C++.
		for (const char* text : { "not json", "{}", R"({ "Format": "swim.plugin", "FormatVersion": 2, "Name": "Bad" })", R"({ "Format": "swim.plugin", "Name": "Other" })",
				 R"({ "Format": "swim.plugin", "Name": "Bad", "NeedsGame": "a;b" })" })
		{
			error.clear();
			Swim::Platform::WriteFileAtomic(bad / "Bad.swimplugin", std::string(text));
			SWIM_CHECK(!ReadPluginManifest(bad, &error));
			SWIM_CHECK(!error.empty());
		}
	}

} // namespace

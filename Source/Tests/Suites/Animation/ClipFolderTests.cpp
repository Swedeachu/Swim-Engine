#include "Engine/Systems/Project/ClipFolder.h"
#include "Tests/Framework/Test.h"

#include <chrono>
#include <filesystem>
#include <fstream>
#include <thread>

using namespace Swim::Animation;

namespace
{

	void Save(const std::filesystem::path& path, const std::string& text)
	{
		std::filesystem::create_directories(path.parent_path());
		std::ofstream(path, std::ios::binary) << text;
	}

	std::string Text(float value)
	{
		ChannelClip clip;
		clip.Channels = { { "Knee", { { 0.0f, value } } } };
		return WriteChannelClip(clip);
	}

	bool WaitForNews(Engine::ClipFolder& folder)
	{
		for (int i = 0; i < 400; ++i)
		{
			if (folder.Update())
			{
				return true;
			}

			std::this_thread::sleep_for(std::chrono::milliseconds(10));
		}

		return false;
	}

} // namespace

SWIM_TEST("Animation.Folder", "ChangedFilesArriveAndBrokenOnesKeepTheOldClip")
{
	const auto root = std::filesystem::temp_directory_path() / "swim-clip-folder-test";
	std::filesystem::remove_all(root);
	Save(root / "Assets/Moves/Kicks/Shot.swimanim", Text(1.0f));
	Engine::ClipFolder folder(Engine::ProjectFiles::FromFolder(root), "Assets/Moves");
	const auto first = folder.Get();
	SWIM_REQUIRE(first->contains("Kicks/Shot"));
	SWIM_CHECK_NEAR(first->at("Kicks/Shot")->Channels[0].Keys[0].Value, 1.0f, 0.0f);

	Save(root / "Assets/Moves/Kicks/Shot.swimanim", Text(22.0f));
	Save(root / "Assets/Moves/Wave.swimanim", Text(3.0f));
	SWIM_REQUIRE(WaitForNews(folder));
	SWIM_CHECK_NEAR(folder.Get()->at("Kicks/Shot")->Channels[0].Keys[0].Value, 22.0f, 0.0f);
	SWIM_CHECK(folder.Get()->contains("Wave"));
	SWIM_CHECK_NEAR(first->at("Kicks/Shot")->Channels[0].Keys[0].Value, 1.0f, 0.0f);

	// Half written: what was there stays, and it is said.
	Save(root / "Assets/Moves/Kicks/Shot.swimanim", "{ \"Format\"");
	SWIM_REQUIRE(WaitForNews(folder));
	SWIM_CHECK_EQUAL(folder.GetProblems().size(), std::size_t{ 1 });
	SWIM_CHECK_NEAR(folder.Get()->at("Kicks/Shot")->Channels[0].Keys[0].Value, 22.0f, 0.0f);

	// What somebody is working on goes before the file, until it is given back.
	folder.Put("Wave", std::make_shared<const ChannelClip>());
	SWIM_CHECK(folder.Get()->at("Wave")->Channels.empty());
	folder.Put("Wave", nullptr);
	SWIM_CHECK(!folder.Get()->at("Wave")->Channels.empty());
	folder.Stop();
	std::filesystem::remove_all(root);
}

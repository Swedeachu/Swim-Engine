#include "Engine/Systems/Audio/AudioSystem.h"
#include "Engine/Systems/Project/ProjectFiles.h"
#include "Tests/Fixtures/TemporaryFolder.h"
#include "Tests/Framework/Test.h"

#include <filesystem>
#include <fstream>

// Where the path of a sound leads while a game project is open. That they play is tested by
// Projects/SuperStrikers (these tests are built without playback).
namespace
{

	void Touch(const std::filesystem::path& path)
	{
		std::filesystem::create_directories(path.parent_path());
		std::ofstream(path) << "sound";
	}

	SWIM_TEST("Engine.ProjectSounds", "ComeFromTheProjectFirst")
	{
		const Swim::Tests::TemporaryFolder folder;
		Touch(folder.Get() / "Engine" / "Audio" / "both.wav");
		Touch(folder.Get() / "Engine" / "Audio" / "engine.wav");
		Touch(folder.Get() / "Game" / "Assets" / "Audio" / "both.wav");
		Engine::AudioSystemDesc desc;
		desc.Output = Engine::AudioOutput::Off;
		desc.AssetRoot = folder.Get() / "Engine";
		Engine::AudioSystem audio(desc, nullptr);
		SWIM_CHECK(audio.ResolvePath("Audio/both.wav") == folder.Get() / "Engine" / "Audio" / "both.wav");
		audio.SetProjectFiles(Engine::ProjectFiles::FromFolder(folder.Get() / "Game"));
		SWIM_CHECK(audio.ResolvePath("Audio/both.wav") == folder.Get() / "Game" / "Assets" / "Audio" / "both.wav");
		SWIM_CHECK(audio.ResolvePath("Audio/engine.wav") == folder.Get() / "Engine" / "Audio" / "engine.wav");
		audio.SetProjectFiles(nullptr);
		SWIM_CHECK(audio.ResolvePath("Audio/both.wav") == folder.Get() / "Engine" / "Audio" / "both.wav");
	}

} // namespace

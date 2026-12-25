#include "Engine/IO/Pack.h"
#include "Engine/Systems/Audio/AudioSystem.h"
#include "Engine/Systems/Project/ProjectFiles.h"
#include "Tests/Framework/Test.h"

#include <chrono>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <span>
#include <string>
#include <thread>
#include <vector>

// Sounds of a game project really play, from its folder and out of the pack of an exported game.
// Here and not among the engine's own tests: those are built without playback.
namespace
{

	std::vector<std::byte> MakeWav(std::uint32_t frames)
	{
		const std::uint32_t rate = 48000;
		const std::uint32_t bytes = frames * 2;
		std::string out;
		const auto put = [&](auto value) { out.append(reinterpret_cast<const char*>(&value), sizeof(value)); };
		out += "RIFF";
		put(36u + bytes);
		out += "WAVEfmt ";
		put(16u);
		put(std::uint16_t{ 1 });
		put(std::uint16_t{ 1 });
		put(rate);
		put(rate * 2u);
		put(std::uint16_t{ 2 });
		put(std::uint16_t{ 16 });
		out += "data";
		put(bytes);

		for (std::uint32_t i = 0; i < frames; ++i)
		{
			put(static_cast<std::int16_t>((i / 50 % 2 ? 1 : -1) * 4000));
		}

		std::vector<std::byte> result(out.size());
		std::memcpy(result.data(), out.data(), out.size());
		return result;
	}

	struct Folder
	{
		std::filesystem::path Path = std::filesystem::temp_directory_path() / ("SuperStrikersSounds-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));

		~Folder()
		{
			std::error_code ignored;
			std::filesystem::remove_all(Path, ignored);
		}

		const std::filesystem::path& Get() const { return Path; }
	};

	void Write(const std::filesystem::path& path, std::span<const std::byte> bytes)
	{
		std::filesystem::create_directories(path.parent_path());
		std::ofstream(path, std::ios::binary).write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
	}

	// Whether it is really heard: a voice that could not be opened ends at once, at 0 seconds.
	bool Plays(Engine::AudioSystem& audio, std::string_view path, Engine::SoundLoad load)
	{
		Engine::PlayParams params;
		params.Load = load;
		params.Loop = true;
		const auto voice = audio.Play(path, params);
		const auto end = std::chrono::steady_clock::now() + std::chrono::seconds(5);

		while (audio.IsPlaying(voice) && std::chrono::steady_clock::now() < end)
		{
			audio.Update(0.01);

			if (audio.GetPlaybackSeconds(voice).value_or(0.0) > 0.02)
			{
				audio.Stop(voice, 0.0f);
				return true;
			}

			std::this_thread::sleep_for(std::chrono::milliseconds(5));
		}

		return false;
	}

	SWIM_TEST("Strikers.EngineSounds", "ComeFromTheProjectFirst")
	{
		const Folder folder;
		const auto shortSound = MakeWav(24000);
		Write(folder.Get() / "Engine" / "Audio" / "both.wav", shortSound);
		Write(folder.Get() / "Engine" / "Audio" / "engine.wav", shortSound);
		Write(folder.Get() / "Game" / "Assets" / "Audio" / "both.wav", shortSound);
		Engine::AudioSystemDesc desc;
		desc.Output = Engine::AudioOutput::Null;
		desc.AssetRoot = folder.Get() / "Engine";
		Engine::AudioSystem audio(desc, nullptr);
		SWIM_CHECK(audio.ResolvePath("Audio/both.wav") == folder.Get() / "Engine" / "Audio" / "both.wav");
		audio.SetProjectFiles(Engine::ProjectFiles::FromFolder(folder.Get() / "Game"));
		SWIM_CHECK(audio.ResolvePath("Audio/both.wav") == folder.Get() / "Game" / "Assets" / "Audio" / "both.wav");
		SWIM_CHECK(audio.ResolvePath("Audio/engine.wav") == folder.Get() / "Engine" / "Audio" / "engine.wav");
		SWIM_CHECK(Plays(audio, "Audio/both.wav", Engine::SoundLoad::Decoded));
		SWIM_CHECK(Plays(audio, "Audio/engine.wav", Engine::SoundLoad::Stream));
		SWIM_CHECK(!Plays(audio, "Audio/nowhere.wav", Engine::SoundLoad::Auto));
		audio.SetProjectFiles(nullptr);
		SWIM_CHECK(audio.ResolvePath("Audio/both.wav") == folder.Get() / "Engine" / "Audio" / "both.wav");
	}

	SWIM_TEST("Strikers.EngineSounds", "PlayOutOfAPack")
	{
		const Folder folder;
		Swim::IO::PackWriter writer;
		writer.Add("Assets/Audio/short.wav", MakeWav(24000));
		writer.Add("Assets/Audio/long.wav", MakeWav(48000 * 14)); // Over the size that is streamed.
		writer.Add("Assets/Audio/step_1.wav", MakeWav(24000));
		writer.Add("Assets/Audio/step_2.wav", MakeWav(24000));
		writer.Add("Assets/Audio/Other/step_3.wav", MakeWav(24000));
		Write(folder.Get() / "Game.swpk", writer.Build());
		std::string error;
		const auto pack = Swim::IO::PackReader::FromFile(folder.Get() / "Game.swpk", &error);
		SWIM_REQUIRE(pack != nullptr);
		Engine::AudioSystemDesc desc;
		desc.Output = Engine::AudioOutput::Null;
		desc.AssetRoot = folder.Get();
		Engine::AudioSystem audio(desc, nullptr);
		audio.SetProjectFiles(Engine::ProjectFiles::FromPack(pack));
		SWIM_CHECK(Plays(audio, "Audio/short.wav", Engine::SoundLoad::Auto));
		SWIM_CHECK(Plays(audio, "Audio/long.wav", Engine::SoundLoad::Auto));
		SWIM_CHECK(Plays(audio, "Audio/long.wav", Engine::SoundLoad::Stream));
		SWIM_CHECK(!Plays(audio, "Audio/nowhere.wav", Engine::SoundLoad::Auto));
		Engine::SoundGroupDesc steps;
		steps.Sounds = { "Audio/step_?.wav" };
		audio.RegisterGroup("steps", steps);
		SWIM_CHECK(static_cast<bool>(audio.PlayGroup("steps")));
	}

} // namespace

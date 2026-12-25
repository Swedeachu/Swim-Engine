#include "Engine/Runtime/MusicPlayer.h"

#include "Engine/Commands/CommandRegistry.h"
#include "Engine/Systems/Audio/AudioEffects.h"
#include "Engine/Systems/Scene/Scene.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <system_error>
#include <utility>

namespace Engine
{

	namespace
	{

		double Now()
		{
			using namespace std::chrono;
			return duration<double>(steady_clock::now().time_since_epoch()).count();
		}

		std::string TitleOf(const std::filesystem::path& path)
		{
			const std::u8string stem = path.stem().u8string();
			std::string title(stem.begin(), stem.end());
			std::replace(title.begin(), title.end(), '_', ' ');
			return title;
		}

		std::filesystem::path PathOf(const std::string& text)
		{
			return std::filesystem::path(std::u8string(reinterpret_cast<const char8_t*>(text.data()), text.size()));
		}

	} // namespace

	MusicPlayer& SharedMusic()
	{
		static MusicPlayer player;
		return player;
	}

	std::filesystem::path UserMusicFolder()
	{
		// Beside the desktop first, where somebody who sorts their own keeps it; else the usual place.
		const char* const home = std::getenv("USERPROFILE");
		const std::filesystem::path folder(home ? home : "");
		std::error_code error;
		const auto own = folder / "OneDrive" / "Desktop" / "music";
		return std::filesystem::is_directory(own, error) ? own : folder / "Music";
	}

	void MusicPlayer::SetDefaultFolder(std::string variable, std::filesystem::path otherwise)
	{
		defaultVariable = std::move(variable);
		defaultFolder = std::move(otherwise);
	}

	std::filesystem::path MusicPlayer::GetDefaultFolder(Engine::Scene& scene) const
	{
		if (auto* commands = scene.GetServices().Commands; commands && !defaultVariable.empty())
		{
			if (const auto* variable = commands->FindVariable(defaultVariable); variable && !variable->GetString().empty())
			{
				return PathOf(variable->GetString());
			}
		}

		return defaultFolder.empty() ? UserMusicFolder() : defaultFolder;
	}

	void MusicPlayer::Attach(Engine::Scene& scene, const char* variable, const char* category, const char* help)
	{
		std::filesystem::path wanted;

		if (auto* commands = scene.GetServices().Commands)
		{
			auto* found = commands->FindVariable(variable);

			if (!found)
			{
				found = &commands->AddString(variable, "", help, category, Swim::Commands::VariableFlags::Saved);
			}

			wanted = PathOf(found->GetString());
		}

		AttachTo(scene, wanted.empty() ? GetDefaultFolder(scene) : wanted);
	}

	void MusicPlayer::AttachTo(Engine::Scene& scene, const std::filesystem::path& wanted)
	{
		if (audio && voice && audio != scene.GetAudio())
		{
			Hold(false); // A held voice would never finish its fade.
			audio->Stop(voice, 0.2f);
			voice = {};
		}

		audio = scene.GetAudio();
		stopped = false;

		if (wanted != folder || tracks.empty())
		{
			folder = wanted;
			Scan();
		}
	}

	void MusicPlayer::Hold(bool value)
	{
		if (audio && voice && held != value)
		{
			audio->SetPaused(voice, value);
		}

		held = value;
	}

	void MusicPlayer::SetLevel(float value)
	{
		const float wanted = std::clamp(value, 0.0f, 1.0f);

		if (std::abs(wanted - level) < 0.002f && (wanted > 0.0f) == (level > 0.0f))
		{
			return;
		}

		level = wanted;
		Hold(level <= 0.0f);

		if (audio && voice)
		{
			audio->SetVolume(voice, volume * level, 0.04f);
		}
	}

	void MusicPlayer::SetEffects(std::shared_ptr<Engine::AudioEffectChain> chain)
	{
		if (chain == effects)
		{
			return;
		}

		effects = std::move(chain);

		if (audio && voice)
		{
			audio->SetEffects(voice, effects);
		}
	}

	void MusicPlayer::SetFolder(const std::filesystem::path& value)
	{
		folder = value;
		Scan();

		if (audio && voice)
		{
			Hold(false);
			audio->Stop(voice, 0.5f);
			voice = {};
		}
	}

	void MusicPlayer::Scan()
	{
		tracks.clear();
		next = 0;
		history.clear();
		cursor = 0;
		std::error_code error;

		if (folder.empty() || !std::filesystem::is_directory(folder, error))
		{
			return;
		}

		for (const auto& entry : std::filesystem::recursive_directory_iterator(folder, std::filesystem::directory_options::skip_permission_denied, error))
		{
			if (!entry.is_regular_file(error))
			{
				continue;
			}

			std::string extension = entry.path().extension().string();
			std::transform(extension.begin(), extension.end(), extension.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });

			if (extension == ".mp3" || extension == ".ogg" || extension == ".wav" || extension == ".flac")
			{
				tracks.push_back(entry.path());
			}
		}

		// Shuffle.
		rng = static_cast<std::uint32_t>(Now() * 1000.0) | 1u;

		for (std::size_t i = tracks.size(); i > 1; --i)
		{
			rng ^= rng << 13;
			rng ^= rng >> 17;
			rng ^= rng << 5;
			std::swap(tracks[i - 1], tracks[rng % i]);
		}
	}

	void MusicPlayer::PlayNext()
	{
		if (!audio || tracks.empty())
		{
			nowPlaying.clear();
			return;
		}

		if (voice)
		{
			Hold(false);
			audio->Stop(voice, 0.25f);
			voice = {};
		}

		// Forward through what was already played (after going back), else a new song.
		if (!history.empty() && cursor + 1 < history.size())
		{
			++cursor;

			if (PlayTrack(history[cursor]))
			{
				return;
			}
		}

		for (std::size_t attempt = 0; attempt < tracks.size(); ++attempt)
		{
			const std::size_t index = next % tracks.size();
			next = (next + 1) % tracks.size();

			if (PlayTrack(index))
			{
				history.push_back(index);

				if (history.size() > 64)
				{
					history.erase(history.begin());
				}

				cursor = history.size() - 1;
				return;
			}
		}

		nowPlaying.clear();
	}

	bool MusicPlayer::PlayTrack(std::size_t index)
	{
		if (!audio || index >= tracks.size())
		{
			return false;
		}

		if (voice)
		{
			Hold(false);
			audio->Stop(voice, 0.25f);
			voice = {};
		}

		const auto& path = tracks[index];
		Engine::PlayParams params;
		params.Bus = Engine::AudioBus::Music;
		params.Volume = volume * level;
		params.Effects = effects;
		params.Load = Engine::SoundLoad::Stream;
		params.FadeInSeconds = 0.3f;
		params.Priority = 100;
		const std::u8string text = path.u8string();
		voice = audio->Play(std::string_view(reinterpret_cast<const char*>(text.data()), text.size()), params);

		if (!voice)
		{
			return false;
		}

		held = false;
		Hold(level <= 0.0f);
		nowPlaying = TitleOf(path);
		changedAt = Now();
		return true;
	}

	void MusicPlayer::Previous()
	{
		if (!audio || history.empty())
		{
			return;
		}

		stopped = false;

		// Already at the first song: start it again.
		if (cursor > 0)
		{
			--cursor;
		}

		if (!PlayTrack(history[cursor]))
		{
			PlayNext();
		}
	}

	void MusicPlayer::Update()
	{
		if (!audio || stopped || held)
		{
			return;
		}

		// A streamed song reports not-playing until it has loaded: give it a moment before
		// deciding it ended, or every frame would start another song on top.
		if (!voice || (SinceChange() > 2.0f && !audio->IsPlaying(voice)))
		{
			PlayNext();
		}
	}

	void MusicPlayer::Skip()
	{
		if (!audio)
		{
			return;
		}

		if (voice)
		{
			Hold(false);
			audio->Stop(voice, 0.25f);
		}

		stopped = false;
		PlayNext();
	}

	void MusicPlayer::Stop(float fade)
	{
		if (audio && voice)
		{
			Hold(false);
			audio->Stop(voice, fade);
		}

		voice = {};
		stopped = true;
		nowPlaying.clear();
	}

	void MusicPlayer::SetVolume(float value)
	{
		volume = value;

		if (audio && voice)
		{
			audio->SetVolume(voice, volume * level, 0.2f);
		}
	}

	float MusicPlayer::SinceChange() const
	{
		return static_cast<float>(Now() - changedAt);
	}

} // namespace Engine

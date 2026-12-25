#pragma once

#include "Engine/Systems/Audio/AudioSystem.h"

#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

namespace Engine
{
	class Scene;
	class AudioEffectChain;
} // namespace Engine

// Music of the player's own: shuffled tracks streamed from a folder on their disk,
// kept playing across scenes.
namespace Engine
{

	class MusicPlayer
	{

	  public:

		// Plays from the folder that a saved text variable names (made, empty, when there is none yet);
		// empty: the default folder. Keeps the level and the effects.
		void Attach(Engine::Scene& scene, const char* variable, const char* category, const char* help);

		// What an empty variable stands for: the folder another variable names, or this one.
		void SetDefaultFolder(std::string variable, std::filesystem::path otherwise);

		// Keeps it going (next track when one ends).
		void Update();

		// Forward through the songs already played (after Previous), then on to a new one.
		void Skip();

		// Back to the song before (an accidental skip), as far back as this session goes.
		void Previous();

		void Stop(float fade = 0.8f);

		void SetVolume(float volume);

		// Fades on top of the volume, 0..1, to be moved there a little every frame. At nothing the song
		// is held where it is and goes on from there, rather than playing to nobody.
		void SetLevel(float level);

		float Level() const { return level; }

		bool Held() const { return held; }

		// What this song and the next ones are heard through (null: nothing).
		void SetEffects(std::shared_ptr<Engine::AudioEffectChain> chain);

		// "Artist - Title" from the file name, or "" when nothing plays.
		const std::string& NowPlaying() const { return nowPlaying; }

		// Seconds since the current track started (the HUD shows the name for a while).
		float SinceChange() const;

		std::filesystem::path Folder() const { return folder; }

		void SetFolder(const std::filesystem::path& value);

		bool HasTracks() const { return !tracks.empty(); }

	  private:

		void AttachTo(Engine::Scene& scene, const std::filesystem::path& wanted);

		std::filesystem::path GetDefaultFolder(Engine::Scene& scene) const;

		void Hold(bool value);

		void Scan();

		void PlayNext();

		// Starts tracks[index]; false if it would not play.
		bool PlayTrack(std::size_t index);

		Engine::AudioSystem* audio = nullptr;
		std::filesystem::path folder;
		std::string defaultVariable;
		std::filesystem::path defaultFolder;
		std::vector<std::filesystem::path> tracks;
		std::size_t next = 0;
		std::vector<std::size_t> history; // Indices into tracks, in the order played.
		std::size_t cursor = 0;			  // The playing entry of history.
		Engine::VoiceHandle voice{};
		std::string nowPlaying;
		double changedAt = 0.0;
		float volume = 0.8f;
		std::uint32_t rng = 12345u;
		bool stopped = false;
		float level = 1.0f;
		bool held = false;
		std::shared_ptr<Engine::AudioEffectChain> effects;
	};

	// Where the user's own music lies, as far as can be told.
	std::filesystem::path UserMusicFolder();

	// One music player for the whole program.
	MusicPlayer& SharedMusic();

} // namespace Engine

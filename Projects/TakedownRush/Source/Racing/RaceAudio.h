#pragma once

#include "Engine/Systems/Audio/AudioSystem.h"
#include "Engine/Runtime/MusicPlayer.h"
#include "Racing/Byways.h"
#include "Racing/RaceDirector.h"

#include <glm/glm.hpp>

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

// The game's sound: the music player (shuffled tracks streamed from a folder, kept playing
// across the menu, the race and the podium), the player's engine and tyres, the rivals'
// engines in the world, every crash and stinger, and the space around it all: echo in
// tunnels and a pressure-drop low pass while airborne, on everything including the music.
namespace TakedownRush
{

	// One music player for the whole game.
	Engine::MusicPlayer& Music();

	// From the folder of racing_music_folder, played plainly: whatever another game had set is undone.
	void AttachMusic(Engine::Scene& scene);

	// Default music folder.
	std::filesystem::path DefaultMusicFolder();

	// The sounds of a race that go on until it ends. All of them start here, so that a pause can hush
	// every one, whatever volume it is asked for meanwhile.
	class RaceLoops
	{

	  public:

		void Start(Engine::AudioSystem* system);

		Engine::VoiceHandle Play(const char* name, Engine::PlayParams params);

		void SetVolume(Engine::VoiceHandle voice, float volume, float fadeSeconds);

		// Fades all of them out, or back to where they should be.
		void SetPaused(bool value);

		// What is heard of it now, its fade aside.
		float GetHeard(Engine::VoiceHandle voice) const;

		std::size_t Count() const { return loops.size(); }

		void Stop(float fadeSeconds);

	  private:

		struct Loop
		{
			Engine::VoiceHandle Voice;
			float Volume = 0.0f;
		};

		Engine::AudioSystem* audio = nullptr;
		std::vector<Loop> loops;
		bool paused = false;
	};

	class RaceAudio
	{

	  public:

		void Start(Engine::Scene& scene, const RaceDirector& race);

		void Stop();

		// The race stands still, or is being left. Music and menu sounds go on.
		void SetPaused(bool value) { loops.SetPaused(value); }

		// `tunnel` 0..1 how enclosed the camera is; `air` 0..1 how long the player has been airborne
		// past half a second; `slow` 0..1 how deep the slow motion is.
		void Update(float dt, const RaceDirector& race, const glm::vec3& listener, float tunnel, float air, float slow);

		void OnEvent(const RaceEvent& event, const RaceDirector& race);

		// What a stunt's show sounds like.
		void Show(const struct SceneryBurst& burst);

		// Through a stall, a stack of crates or a billboard.
		void Smashed(const glm::vec3& position, LooseKind kind, bool mine);

		// Menu blips and such on the UI bus (no effects).
		static void PlayUi(Engine::AudioSystem* audio, const char* name, float volume = 0.7f);

		// The engines' own bus under Players (created on first use; volume saved).
		static Engine::BusHandle EngineBus(Engine::AudioSystem* audio);

	  private:

		Engine::VoiceHandle Loop(const char* name, Engine::BusHandle bus, float volume);

		void Shot(const char* name, float volume, float pitch = 1.0f);

		// Out in the world: from there, fainter and duller with distance, and later too. `reach` is how
		// far off it is still at full volume. Moving things pass their speed.
		void ShotAt(const char* name, const glm::vec3& position, float volume, float pitch = 1.0f, float reach = 6.0f, const glm::vec3& velocity = glm::vec3(0.0f));

		struct Moving
		{
			Engine::VoiceHandle Voice{};
			glm::vec3 At{ 0.0f };
			glm::vec3 Velocity{ 0.0f };
			float Left = 0.0f;
		};

		// Sounds on their way here, and those whose source moves on.
		struct Later
		{
			const char* Name = nullptr;
			glm::vec3 At{ 0.0f };
			glm::vec3 Velocity{ 0.0f };
			float Volume = 0.0f;
			float Pitch = 1.0f;
			float Reach = 6.0f;
			float In = 0.0f;
		};

		void PlayAt(const Later& sound);

		std::vector<Moving> moving;
		std::vector<Later> later;
		glm::vec3 ear{ 0.0f };

		// The same for the big bangs. A crash breaker can set off half a dozen in one frame, and added
		// up they were many times louder than any one of them (and all of it bass): each one within a
		// moment of the last gets less of what is left.
		float Bang(float volume);

		float bangs = 0.0f; // How much has gone off just now.
		int breakTake = 0;
		Engine::AudioSystem* audio = nullptr;
		std::shared_ptr<Engine::AudioEffectChain> space;
		RaceLoops loops;
		Engine::VoiceHandle engineLow{};
		Engine::VoiceHandle engineHigh{};
		Engine::VoiceHandle boost{};
		Engine::VoiceHandle skid{};
		Engine::VoiceHandle scrape{};
		Engine::VoiceHandle wind{};
		Engine::VoiceHandle road{};
		std::vector<float> passCooldown; // Per rival, then per traffic car.
		std::vector<Engine::VoiceHandle> rivals;
		bool wasBoosting = false;
		float boostOff = 10.0f;	 // Seconds since the boost last burned.
		float rpmSmooth = 0.0f;	 // The engine note's revs and load, eased (no warble on knocks).
		float loadSmooth = 0.0f;
		float scrapeSmooth = 0.0f;
		bool airborne = false;

		float airShot = 10.0f; // Seconds since the last take-off whoosh.
		float tunnelSmooth = 0.0f;
		float airSmooth = 0.0f;
		float slowSmooth = 0.0f;
		std::uint32_t rng = 777u;
	};

} // namespace TakedownRush

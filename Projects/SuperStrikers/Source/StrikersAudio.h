#pragma once

#include "Engine/Systems/Audio/AudioSystem.h"
#include "Engine/Runtime/MusicPlayer.h"
#include "StrikersSession.h"

#include <glm/glm.hpp>

#include <array>
#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace Engine
{
	class Scene;
	class AudioEffectChain;
} // namespace Engine

// Super Strikers' sound: everything that happens on the pitch, the ground round it, the weather
// and, above all, the crowd, which follows the match by itself. The files are synthesised by
// scripts/audio/strikers_audio.py.
namespace SuperStrikers
{

	// One kind of sound: Assets/Audio/Strikers/<Name>.wav, or <Name>_1.wav to _<Takes>.wav.
	struct SoundInfo
	{
		const char* Name;
		int Takes = 1;
		float Volume = 1.0f;
		float Spread = 0.0f;   // Of the pitch, either way.
		float Cooldown = 0.0f; // Seconds before it may be heard again.
	};

	std::span<const SoundInfo> AllSounds();

	// "Audio/kick_soft_2.wav". take counts from 0.
	std::string SoundPath(const SoundInfo& sound, int take);

	// What the crowd feels. No sound in here: numbers in, numbers out.
	class CrowdMood
	{

	  public:

		// favour: how much of the ground is for each side, 0..1.
		void Reset(float halfLength, const std::array<float, 2>& favour);

		void Update(const MatchSnapshot& view, float dt);

		void OnEvent(const MatchEvent& event);

		// Before a goal is told: 0..1 what it was worth. They go on for longer.
		void Stir(float stakes) { wild = stakes; }

		// 0 a quiet murmur .. 1 a roar. Up within half a second, down over two or three.
		float Excitement() const { return excitement; }

		// 0..1: holding their breath, before a penalty or a super strike.
		float Hush() const { return hush; }

		// Who the noise is for, or -1.
		int CheeringTeam() const;

		// Seconds since anything much happened.
		float Calm() const { return calm; }

		float Favour(int team) const { return favour[static_cast<std::size_t>(team & 1)]; }

	  private:

		// What the picture alone is worth: where the ball is, whose, how late.
		float Danger(const MatchSnapshot& view);

		float halfLength = 22.0f;
		std::array<float, 2> favour{ 0.8f, 0.8f };
		float excitement = 0.15f;
		float wild = 0.0f;
		float heat = 0.0f; // From what just happened; cools.
		float hush = 0.0f;
		float calm = 0.0f;
		int cheering = -1;
		float cheerLeft = 0.0f;
		int leaning = -1; // The side whose attack it is.
	};

	class StrikersAudio
	{

	  public:

		void Start(Engine::Scene& scene, const MatchSetup& setup);

		// Without a scene (tests).
		void Start(Engine::AudioSystem* system, const MatchSetup& setup);

		// Once a frame with what is on screen, live or replayed. The sounds of the ball are remembered
		// as they happen and heard again as a replay's ticks pass them. slow: 0..1, how deep the slow
		// motion is.
		void Update(Engine::Scene& scene, const MatchSnapshot& view, float realDt, const glm::vec3& listener, bool replay, bool paused, float slow);

		void Update(const MatchSnapshot& view, float realDt, const glm::vec3& listener, bool replay, bool paused, float slow);

		void OnEvent(const MatchEvent& event, const Match& match);

		void OnEvent(const MatchEvent& event);

		void SetWeather(const Weather& weather);

		// With a flash of lightning that is drawn. Until the first call a storm thunders by itself.
		void Thunder(float volume = 1.0f);

		void Stop();

		// Menus and overlays, on the interface's bus. "move" and "ui_move" are the same; any sound's name works.
		static void PlayUi(Engine::AudioSystem* audio, const char* name, float volume = 0.7f);

		// 0..1, drives the crowd's look too.
		void Stir(float stakes) { mood.Stir(stakes); }

		float Excitement() const { return mood.Excitement(); }

		int CheeringTeam() const { return mood.CheeringTeam(); }

		const CrowdMood& Mood() const { return mood; }

	  private:

		// A sound to be made: now, or a moment from now.
		struct Cue
		{
			int Sound = -1;
			float Volume = 1.0f;
			float Pitch = 1.0f;
			float In = 0.0f;
			bool Placed = false;
			bool Crowd = false;
			glm::vec3 At{ 0.0f };
		};

		// One of those again, for replays.
		struct Heard
		{
			std::uint32_t Tick = 0;
			Cue What;
		};

		Engine::VoiceHandle Loop(const char* name, Engine::BusHandle bus, float volume, float startAt = 0.0f);

		void SetLoop(Engine::VoiceHandle voice, float& now, float wanted, float fade = 0.08f);

		// Something on the pitch.
		void At(const char* name, const glm::vec3& position, float volume = 1.0f, float pitch = 1.0f, float in = 0.0f);

		// Heard the same everywhere.
		void Flat(const char* name, float volume = 1.0f, float pitch = 1.0f, float in = 0.0f);

		// The stands.
		void Crowd(const char* name, float volume = 1.0f, float in = 0.0f, float pitch = 1.0f);

		// Loud things in one moment share what there is: each one gets less of it.
		float Bang(float volume);

		void Play(const Cue& cue);

		float Random(float low, float high);

		void UpdateCrowd(const MatchSnapshot& view, float dt, bool replay, bool paused);
		void UpdateChant(const MatchSnapshot& view, float dt, bool replay, bool paused);
		void UpdateFeet(const MatchSnapshot& view, float dt);
		void UpdateSuper(const MatchSnapshot& view, bool replay);
		void UpdateReplay(const MatchSnapshot& view);
		void UpdateGround(float dt, bool paused);
		void UpdateSpace(float dt, bool replay, bool paused);
		void StopChant(float fade);

		// The kicks, knocks and nets: what a replay repeats.
		void BallSound(const MatchEvent& event);

		void Reaction(const MatchEvent& event);

		void ShowSound(const MatchEvent& event);

		Engine::AudioSystem* audio = nullptr;
		Engine::BusHandle crowdBus = Engine::AudioBus::Ambient;
		std::shared_ptr<Engine::AudioEffectChain> space; // Round the pitch.
		std::shared_ptr<Engine::AudioEffectChain> stand; // Round the crowd.
		std::shared_ptr<Engine::AudioEffectChain> last;	 // The limiter over it all.
		CrowdMood mood;
		int stadium = 0;
		float goalHeight = 2.2f;
		std::array<int, 2> teams{ 0, 1 };
		Weather sky;

		std::array<Engine::VoiceHandle, 4> stands{}; // Calm, engaged, tense, roaring.
		std::array<float, 4> standsNow{};
		Engine::VoiceHandle bed{};
		Engine::VoiceHandle rain{};
		Engine::VoiceHandle wind{};
		Engine::VoiceHandle flight{};
		Engine::VoiceHandle charge{};
		Engine::VoiceHandle chant{};
		float bedNow = 0.0f;
		float rainNow = 0.0f;
		float windNow = 0.0f;
		float flightNow = 0.0f;
		float chantLeft = 0.0f;
		float chantWait = 14.0f; // Before the next may start.
		float chantLevel = 0.0f;

		std::vector<Cue> later;
		std::vector<Heard> heard;
		std::vector<float> ready;	 // Per sound: the clock when it may be heard again.
		std::vector<int> lastTake;
		std::array<float, MaxPlayers> stride{};
		std::array<glm::vec2, MaxPlayers> velocity{};
		std::array<std::uint16_t, MaxPlayers> effects{}; // As last seen: iron rings, a magnet clacks.
		std::uint32_t tickNow = 0;	 // Of the event being told.
		bool recording = false;
		bool echoing = false;		 // Playing from memory: do not remember it again.
		std::uint32_t replayTick = 0;
		bool wasReplay = false;
		glm::vec3 ear{ 0.0f, 12.0f, 30.0f };
		float reach = 25.0f;
		double clock = 0.0;
		float bangs = 0.0f;
		float slowNow = 0.0f;
		float duck = 0.0f;
		float muffle = 0.0f;
		float spotWait = 9.0f;
		float thunderWait = 12.0f;
		bool ownThunder = true;
		float footWait = 0.0f;
		int needle = -1;
		int meterStage = -1;
		int skillRun = 0;
		int skillPlayer = -1;
		double skillAt = -10.0;
		std::array<float, 3> spaceSet{ -1.0f, -1.0f, -1.0f };
		std::uint32_t rng = 777u;
	};

	enum class Place : std::uint8_t
	{
		Menu,
		Play,
		Replay,
		Results,
	};

	// What the options ask for in a place. Level 0..1; Horns 1 as from the ground's own speakers, 0
	// clean. The menus are always clean.
	struct MusicMix
	{
		float Level = 0.0f;
		float Horns = 0.0f;
	};

	MusicMix WantedMusic(MusicWhen when, bool fromStadium, Place place);

	// One step of the way there. In at once for a replay, which is over in a few seconds; slower
	// elsewhere. A song that goes keeps its sound, and one nobody hears takes the new one at once.
	MusicMix FadeMusic(MusicMix from, const MusicMix& wanted, Place place, float dt);

	// The songs. The player is the engine's (Engine::SharedMusic()), with the folder of strikers_music_folder;
	// one of these in every scene picks up where the last one was.
	class StrikersMusic
	{

	  public:

		void Enter(Engine::Scene& scene, Place place);

		// camera: metres from the pitch's middle; excitement: the crowd's, which the horns give way to.
		void Update(Place place, float realDt, float camera = 40.0f, float excitement = 0.0f);

		// Another ground than the session's (a cup fixture's).
		void SetGround(int stadium);

		// Loud enough to be noticed. While it is not, the next one may be getting ready.
		bool Audible() const;

	  private:

		int ground = 0;
	};

} // namespace SuperStrikers

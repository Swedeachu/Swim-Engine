#pragma once

#include "Engine/Systems/Audio/AudioEffects.h"
#include "Engine/Systems/Audio/AudioSystem.h"
#include "Engine/Systems/Replay/ReplaySequence.h"

#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace Engine
{

	struct TimelineAudioDesc
	{
		AudioSystem* Audio = nullptr;
		BusHandle Bus = AudioBus::Music;
		// Maps a clip path to a file (relative to the sequence, a content root...). Unset: as given.
		std::function<std::filesystem::path(const std::string&)> ResolvePath;
		// A playing clip further than this from where the timeline says it should be is
		// restarted at the right sample (a stalled stream, a dropped frame burst).
		double ResyncSeconds = 0.08;
	};

	// Plays audio clips on a timeline (Swim::Replay::AudioClip, sequence seconds) and keeps
	// them on it: each clip starts at the exact file position for the timeline time, follows
	// play, pause, seeks and scrubbing (silent while paused; a seek restarts it at the new
	// position), applies its gain and fades every frame, and stops when the timeline stops.
	// GetClockTime reports the timeline time actually being heard, so the transport can
	// follow the music (SequencePlayer::SetClock) and picture and sound stay together for
	// screen capture.
	class TimelineAudio
	{
	  public:
		explicit TimelineAudio(TimelineAudioDesc desc);

		~TimelineAudio();

		TimelineAudio(const TimelineAudio&) = delete;
		TimelineAudio& operator=(const TimelineAudio&) = delete;

		// Call once per frame after the transport's Update.
		void Sync(std::span<const Swim::Replay::AudioClip> clips, const Swim::Replay::TimelineClock& clock);

		// The sequence's audio clips on its own transport.
		void Sync(const Swim::Replay::SequencePlayer& sequence);

		void Stop();

		// Bus effect chains by bus name (AudioClip::Bus), keyed in sequence seconds. Clips on a
		// bus mix into one engine bus per name under desc.Bus.
		void SetBusEffects(std::map<std::string, std::vector<Swim::Replay::AudioEffectKeys>> buses);

		// Extra gain on top of every clip (a mute toggle, a mixer slider).
		void SetGain(float gain);

		// Timeline seconds being heard: from the first playing clip's voice position. Empty
		// when nothing plays (or the voice has not started yet).
		std::optional<double> GetClockTime() const;

		struct ClipStatus
		{
			std::string Name;
			bool Playing = false;
			double FileTime = 0.0; // Where the voice is in its file.
			double Drift = 0.0;	   // Voice position minus the timeline's (seconds).
			double Duration = 0.0; // The file's length (0 unknown).
			std::uint32_t Restarts = 0;
		};

		std::vector<ClipStatus> GetStatus() const;

		// A file's length in seconds, probed once per path (0 when it cannot be read).
		double FileDuration(const std::string& path);

	  private:
		struct Voice
		{
			std::string Key; // Path + start, so an edited clip gets a new voice.
			VoiceHandle Handle{};
			double Start = 0.0;
			double FileOffset = 0.0;
			float Volume = -1.0f;
			bool Started = false;
			std::uint32_t Restarts = 0;
			double FileTime = 0.0;
			double Drift = 0.0;
			std::string Name;
			double Duration = 0.0;
			std::shared_ptr<AudioEffectChain> Effects;
		};

		struct Bus
		{
			BusHandle Handle{};
			std::shared_ptr<AudioEffectChain> Effects;
			std::vector<Swim::Replay::AudioEffectKeys> Keys;
		};

		BusHandle BusFor(const std::string& name);

		std::filesystem::path Resolve(const std::string& path) const;

		void StopVoice(Voice& voice, float fadeSeconds);

		TimelineAudioDesc desc;
		std::vector<Voice> voices; // One per clip index.
		std::uint64_t discontinuities = 0;
		bool wasPlaying = false;
		double speed = 1.0;
		float gain = 1.0f;
		std::map<std::string, double> durations;
		std::map<std::string, Bus> buses;
		std::vector<BusHandle> spareBuses; // Engine buses are never removed: reused by later names.
	};

	// A sound file's length in seconds without decoding it all (0 when unknown).
	double ProbeAudioDuration(const std::filesystem::path& path);

	// A chain's settings at a time.
	std::vector<AudioEffectSettings> EvaluateAudioEffects(std::span<const Swim::Replay::AudioEffectKeys> effects, double time);

	// Decodes a whole sound file to interleaved stereo at a sample rate (nothing when the engine
	// is built without audio decoding).
	std::optional<std::vector<float>> DecodeAudioStereo(
		const std::filesystem::path& path, std::uint32_t sampleRate, std::string* error = nullptr);

	struct TimelineMixDesc
	{
		double Start = 0.0; // Sequence seconds.
		double End = 0.0;
		std::uint32_t SampleRate = 48000;
		float Gain = 1.0f;
		std::function<std::filesystem::path(const std::string&)> ResolvePath;
		std::map<std::string, std::vector<Swim::Replay::AudioEffectKeys>> Buses; // As SetBusEffects.
		// Effects over the whole mix, keyed in sequence seconds.
		std::vector<Swim::Replay::AudioEffectKeys> Master;
	};

	struct TimelineMix
	{
		std::vector<float> Samples; // Interleaved stereo.
		std::uint32_t SampleRate = 48000;
		std::vector<std::string> Warnings; // Files that could not be read.
	};

	// Renders the clips offline for export: the same gains, fades, pan and effect chains as
	// TimelineAudio plays live, with parameters evaluated every 64 samples.
	TimelineMix MixTimelineAudio(std::span<const Swim::Replay::AudioClip> clips, const TimelineMixDesc& desc);

	// Writes 16-bit PCM WAV (interleaved samples, clipped to -1..1).
	bool WriteWavFile(const std::filesystem::path& path, std::span<const float> samples, std::uint32_t sampleRate,
		std::uint32_t channels = 2, std::string* error = nullptr);

} // namespace Engine

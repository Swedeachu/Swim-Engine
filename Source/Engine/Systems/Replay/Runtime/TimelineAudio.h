#pragma once

#include "Engine/Systems/Audio/AudioSystem.h"
#include "Engine/Systems/Replay/ReplaySequence.h"

#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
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
		};

		std::filesystem::path Resolve(const std::string& path) const;

		void StopVoice(Voice& voice, float fadeSeconds);

		TimelineAudioDesc desc;
		std::vector<Voice> voices; // One per clip index.
		std::uint64_t discontinuities = 0;
		bool wasPlaying = false;
		double speed = 1.0;
		float gain = 1.0f;
		std::map<std::string, double> durations;
	};

	// A sound file's length in seconds without decoding it all (0 when unknown).
	double ProbeAudioDuration(const std::filesystem::path& path);

} // namespace Engine

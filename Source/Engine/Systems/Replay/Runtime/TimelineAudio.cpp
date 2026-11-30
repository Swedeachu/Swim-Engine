#include "Engine/Systems/Replay/Runtime/TimelineAudio.h"

#if SWIM_AUDIO_MINIAUDIO || SWIM_AUDIO_DECODE_MINIAUDIO
#include <miniaudio.h>
#endif

#include <algorithm>
#include <cmath>

namespace Engine
{

	namespace
	{

		// After a (re)start the voice position lags while the stream spins up; drift is not
		// judged until it has settled.
		constexpr double SettleSeconds = 0.3;
		constexpr double MinRestartInterval = 1.0;

		std::string VoiceKey(const Swim::Replay::AudioClip& clip)
		{
			return clip.Path + '|' + std::to_string(clip.Start) + '|' + std::to_string(clip.FileOffset);
		}

	} // namespace

	double ProbeAudioDuration(const std::filesystem::path& path)
	{
#if SWIM_AUDIO_MINIAUDIO || SWIM_AUDIO_DECODE_MINIAUDIO
		ma_decoder_config config = ma_decoder_config_init(ma_format_f32, 0, 0);
		ma_decoder decoder;
#ifdef _WIN32
		if (ma_decoder_init_file_w(path.wstring().c_str(), &config, &decoder) != MA_SUCCESS)
#else
		if (ma_decoder_init_file(path.string().c_str(), &config, &decoder) != MA_SUCCESS)
#endif
		{
			return 0.0;
		}

		ma_uint64 frames = 0;
		const bool known = ma_decoder_get_length_in_pcm_frames(&decoder, &frames) == MA_SUCCESS && frames > 0;
		const double rate = static_cast<double>(decoder.outputSampleRate);
		ma_decoder_uninit(&decoder);
		return known && rate > 0.0 ? static_cast<double>(frames) / rate : 0.0;
#else
		(void)path;
		return 0.0;
#endif
	}

	TimelineAudio::TimelineAudio(TimelineAudioDesc d) : desc(std::move(d))
	{
	}

	TimelineAudio::~TimelineAudio()
	{
		Stop();
	}

	std::filesystem::path TimelineAudio::Resolve(const std::string& path) const
	{
		return desc.ResolvePath ? desc.ResolvePath(path) : std::filesystem::path(path);
	}

	double TimelineAudio::FileDuration(const std::string& path)
	{
		if (const auto found = durations.find(path); found != durations.end())
		{
			return found->second;
		}

		const double duration = ProbeAudioDuration(Resolve(path));
		durations[path] = duration;
		return duration;
	}

	void TimelineAudio::StopVoice(Voice& voice, float fadeSeconds)
	{
		if (desc.Audio && static_cast<bool>(voice.Handle))
		{
			desc.Audio->Stop(voice.Handle, fadeSeconds);
		}

		voice.Handle = {};
		voice.Started = false;
		voice.Volume = -1.0f;
	}

	void TimelineAudio::Stop()
	{
		for (Voice& voice : voices)
		{
			StopVoice(voice, 0.0f);
		}

		voices.clear();
	}

	void TimelineAudio::SetGain(float g)
	{
		gain = std::isfinite(g) ? std::max(g, 0.0f) : 1.0f;
	}

	void TimelineAudio::Sync(const Swim::Replay::SequencePlayer& sequence)
	{
		Sync(sequence.GetSequence().Audio, sequence.GetClock());
	}

	void TimelineAudio::Sync(std::span<const Swim::Replay::AudioClip> clips, const Swim::Replay::TimelineClock& clock)
	{
		if (!desc.Audio)
		{
			return;
		}

		while (voices.size() > clips.size())
		{
			StopVoice(voices.back(), 0.005f);
			voices.pop_back();
		}

		voices.resize(clips.size());
		const bool resync = clock.Discontinuities != discontinuities;
		discontinuities = clock.Discontinuities;
		const double rate = std::isfinite(clock.Speed) ? clock.Speed : 1.0;
		const bool rolling = clock.Playing && rate > 0.0 && rate <= 4.0 && std::isfinite(clock.Time);

		for (std::size_t i = 0; i < clips.size(); ++i)
		{
			const Swim::Replay::AudioClip& clip = clips[i];
			Voice& voice = voices[i];
			const std::string key = VoiceKey(clip);
			const double duration = clip.Path.empty() ? 0.0 : FileDuration(clip.Path);
			const double fileTime = clip.FileTime(clock.Time);
			const bool inside = !clip.Muted && !clip.Path.empty() && clock.Time >= clip.Start && clock.Time < clip.End(duration) &&
				(duration <= 0.0 || fileTime < duration);
			const float volume = clip.GainAt(clock.Time, duration) * gain;
			const bool want = rolling && inside;
			voice.Name = clip.Name;
			voice.Duration = duration;

			if (voice.Started && (voice.Key != key || !want || resync))
			{
				StopVoice(voice, resync ? 0.0f : 0.005f);
			}

			if (!want)
			{
				voice.Drift = 0.0;
				continue;
			}

			if (voice.Started && !desc.Audio->IsPlaying(voice.Handle))
			{
				// Ended on its own (the file ran out): only a seek or an edit starts it again.
				continue;
			}

			if (voice.Started)
			{
				if (rate != speed)
				{
					desc.Audio->SetPitch(voice.Handle, static_cast<float>(rate));
				}

				if (std::abs(volume - voice.Volume) > 1.0e-3f)
				{
					desc.Audio->SetVolume(voice.Handle, volume, 0.02f);
					voice.Volume = volume;
				}

				if (const auto heard = desc.Audio->GetPlaybackSeconds(voice.Handle))
				{
					voice.FileTime = *heard;
					voice.Drift = *heard - fileTime;
					const double sinceStart = clock.Time - voice.Start;

					if (sinceStart > SettleSeconds && sinceStart >= MinRestartInterval && std::abs(voice.Drift) > desc.ResyncSeconds)
					{
						StopVoice(voice, 0.0f);
						++voice.Restarts;
					}
				}

				if (voice.Started)
				{
					continue;
				}
			}

			// (Re)start at the exact file position for the timeline time.
			PlayParams params;
			params.Bus = desc.Bus;
			params.Volume = volume;
			params.Pan = std::clamp(clip.Pan, -1.0f, 1.0f);
			params.Pitch = static_cast<float>(rate);
			params.StartSeconds = static_cast<float>(std::max(fileTime, 0.0));
			params.FadeInSeconds = fileTime > clip.FileOffset + 0.01 ? 0.005f : 0.0f; // No click mid-file.
			params.Priority = 100;
			params.Load = SoundLoad::Stream;
			voice.Handle = desc.Audio->Play(Resolve(clip.Path).string(), params);
			voice.Key = key;
			voice.Started = static_cast<bool>(voice.Handle);
			voice.Start = clock.Time; // Where this start happened (timeline seconds).
			voice.FileOffset = fileTime;
			voice.Volume = volume;
			voice.FileTime = fileTime;
			voice.Drift = 0.0;
		}

		speed = rate;
		wasPlaying = rolling;
	}

	std::optional<double> TimelineAudio::GetClockTime() const
	{
		if (!desc.Audio)
		{
			return std::nullopt;
		}

		for (const Voice& voice : voices)
		{
			if (!voice.Started || !desc.Audio->IsPlaying(voice.Handle))
			{
				continue;
			}

			if (const auto heard = desc.Audio->GetPlaybackSeconds(voice.Handle))
			{
				// The voice started at file FileOffset when the timeline was at Start.
				return voice.Start + (*heard - voice.FileOffset); // File and timeline seconds advance together.
			}
		}

		return std::nullopt;
	}

	std::vector<TimelineAudio::ClipStatus> TimelineAudio::GetStatus() const
	{
		std::vector<ClipStatus> status;

		for (const Voice& voice : voices)
		{
			ClipStatus s;
			s.Name = voice.Name;
			s.Playing = voice.Started && desc.Audio && desc.Audio->IsPlaying(voice.Handle);
			s.FileTime = voice.FileTime;
			s.Drift = voice.Drift;
			s.Duration = voice.Duration;
			s.Restarts = voice.Restarts;
			status.push_back(std::move(s));
		}

		return status;
	}

} // namespace Engine

#include "Engine/Systems/Replay/Runtime/TimelineAudio.h"

#if SWIM_AUDIO_MINIAUDIO || SWIM_AUDIO_DECODE_MINIAUDIO
#include <miniaudio.h>
#endif

#include <algorithm>
#include <cmath>
#include <cstring>
#include <fstream>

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
			return clip.Path + '|' + std::to_string(clip.Start) + '|' + std::to_string(clip.FileOffset) + '|' + clip.Bus;
		}

		constexpr std::uint32_t MixBlock = 64; // Export: frames between parameter evaluations.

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

				if (!clip.Effects.empty() && !voice.Effects)
				{
					voice.Effects = desc.Audio->CreateEffectChain();
					voice.Effects->Set(EvaluateAudioEffects(clip.Effects, fileTime));
					desc.Audio->SetEffects(voice.Handle, voice.Effects);
				}
				else if (voice.Effects)
				{
					voice.Effects->Set(EvaluateAudioEffects(clip.Effects, fileTime));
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
			params.Bus = !clip.Bus.empty() && buses.contains(clip.Bus) ? buses[clip.Bus].Handle : desc.Bus;
			voice.Effects.reset();

			if (!clip.Effects.empty())
			{
				voice.Effects = desc.Audio->CreateEffectChain();
				voice.Effects->Set(EvaluateAudioEffects(clip.Effects, fileTime));
				params.Effects = voice.Effects;
			}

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

		for (auto& [name, bus] : buses)
		{
			if (bus.Effects)
			{
				bus.Effects->Set(EvaluateAudioEffects(bus.Keys, clock.Time));
			}
		}

		speed = rate;
		wasPlaying = rolling;
	}

	BusHandle TimelineAudio::BusFor(const std::string& name)
	{
		static std::uint32_t counter = 0;

		if (!spareBuses.empty())
		{
			const BusHandle handle = spareBuses.back();
			spareBuses.pop_back();
			return handle;
		}

		(void)name;
		return desc.Audio->AddBus("timeline_bus_" + std::to_string(++counter), desc.Bus, false);
	}

	void TimelineAudio::SetBusEffects(std::map<std::string, std::vector<Swim::Replay::AudioEffectKeys>> wanted)
	{
		if (!desc.Audio)
		{
			return;
		}

		for (auto it = buses.begin(); it != buses.end();)
		{
			if (wanted.contains(it->first))
			{
				++it;
				continue;
			}

			desc.Audio->SetBusEffects(it->second.Handle, nullptr);
			spareBuses.push_back(it->second.Handle);
			it = buses.erase(it);
		}

		for (auto& [name, keys] : wanted)
		{
			auto [it, added] = buses.try_emplace(name);

			if (added)
			{
				it->second.Handle = BusFor(name);
				it->second.Effects = desc.Audio->CreateEffectChain();
				desc.Audio->SetBusEffects(it->second.Handle, it->second.Effects);
			}

			it->second.Keys = std::move(keys);
		}
	}

	std::vector<AudioEffectSettings> EvaluateAudioEffects(std::span<const Swim::Replay::AudioEffectKeys> effects, double time)
	{
		std::vector<AudioEffectSettings> settings;
		settings.reserve(effects.size());

		for (const auto& effect : effects)
		{
			AudioEffectSettings one;
			one.Effect = effect.Effect;
			one.Enabled = effect.Enabled;

			if (const auto* spec = FindAudioEffect(effect.Effect))
			{
				one.Values = AudioEffectDefaults(*spec);

				for (std::size_t p = 0; p < spec->Params.size(); ++p)
				{
					if (const auto found = effect.Params.find(spec->Params[p].Id); found != effect.Params.end())
					{
						one.Values[p] = found->second.Evaluate(time).value_or(one.Values[p]);
					}
				}
			}

			settings.push_back(std::move(one));
		}

		return settings;
	}

	std::optional<std::vector<float>> DecodeAudioStereo(const std::filesystem::path& path, std::uint32_t sampleRate, std::string* error)
	{
#if SWIM_AUDIO_MINIAUDIO || SWIM_AUDIO_DECODE_MINIAUDIO
		ma_decoder_config config = ma_decoder_config_init(ma_format_f32, 2, sampleRate);
		ma_decoder decoder;
#ifdef _WIN32
		if (ma_decoder_init_file_w(path.wstring().c_str(), &config, &decoder) != MA_SUCCESS)
#else
		if (ma_decoder_init_file(path.string().c_str(), &config, &decoder) != MA_SUCCESS)
#endif
		{
			if (error)
			{
				*error = "cannot decode " + path.string();
			}

			return std::nullopt;
		}

		std::vector<float> samples;
		std::vector<float> chunk(4096 * 2);

		while (true)
		{
			ma_uint64 read = 0;

			if (ma_decoder_read_pcm_frames(&decoder, chunk.data(), 4096, &read) != MA_SUCCESS || read == 0)
			{
				break;
			}

			samples.insert(samples.end(), chunk.begin(), chunk.begin() + static_cast<std::ptrdiff_t>(read * 2));
		}

		ma_decoder_uninit(&decoder);
		return samples;
#else
		(void)path;
		(void)sampleRate;

		if (error)
		{
			*error = "built without audio decoding";
		}

		return std::nullopt;
#endif
	}

	TimelineMix MixTimelineAudio(std::span<const Swim::Replay::AudioClip> clips, const TimelineMixDesc& d)
	{
		using Swim::Replay::AudioEffectKeys;
		TimelineMix mix;
		mix.SampleRate = std::max(d.SampleRate, 8000u);
		const double rate = mix.SampleRate;
		const auto frames = static_cast<std::size_t>(std::max(0.0, std::ceil((d.End - d.Start) * rate)));
		mix.Samples.assign(frames * 2, 0.0f);
		std::map<std::string, std::vector<float>> busMix;
		std::map<std::string, std::vector<float>> decoded;
		std::vector<float> block(MixBlock * 2);

		// Runs a chain over a buffer, evaluating its keys every block at the block's time.
		const auto runChain =
			[&](std::span<const AudioEffectKeys> keys, std::vector<float>& buffer, const std::function<double(double)>& keyTime)
		{
			if (keys.empty())
			{
				return;
			}

			AudioEffectChain chain(mix.SampleRate, 2);

			for (std::size_t at = 0; at < frames; at += MixBlock)
			{
				const auto count = static_cast<std::uint32_t>(std::min<std::size_t>(MixBlock, frames - at));
				chain.Set(EvaluateAudioEffects(keys, keyTime(d.Start + static_cast<double>(at) / rate)));
				chain.Process(buffer.data() + at * 2, count);
			}
		};

		for (const auto& clip : clips)
		{
			if (clip.Muted || clip.Path.empty())
			{
				continue;
			}

			auto found = decoded.find(clip.Path);

			if (found == decoded.end())
			{
				const auto path = d.ResolvePath ? d.ResolvePath(clip.Path) : std::filesystem::path(clip.Path);
				std::string error;
				auto samples = DecodeAudioStereo(path, mix.SampleRate, &error);

				if (!samples)
				{
					mix.Warnings.push_back(error);
				}

				found = decoded.emplace(clip.Path, samples ? std::move(*samples) : std::vector<float>{}).first;
			}

			const auto& source = found->second;

			if (source.empty())
			{
				continue;
			}

			const double duration = static_cast<double>(source.size() / 2) / rate;
			const double end = std::min(clip.End(duration), d.End);
			const double begin = std::max(clip.Start, d.Start);

			if (end <= begin)
			{
				continue;
			}

			// The clip alone (gain, pan, its own chain), then added to its bus or the mix.
			const auto first = static_cast<std::size_t>(std::floor((begin - d.Start) * rate));
			const auto last = std::min(frames, static_cast<std::size_t>(std::ceil((end - d.Start) * rate)));
			std::vector<float> own((last - first) * 2, 0.0f);
			const float left = clip.Pan > 0.0f ? 1.0f - clip.Pan : 1.0f;
			const float right = clip.Pan < 0.0f ? 1.0f + clip.Pan : 1.0f;
			AudioEffectChain chain(mix.SampleRate, 2);

			for (std::size_t at = first; at < last; at += MixBlock)
			{
				const auto count = std::min<std::size_t>(MixBlock, last - at);

				for (std::size_t i = 0; i < count; ++i)
				{
					const double time = d.Start + static_cast<double>(at + i) / rate;
					const double fileTime = clip.FileTime(time);
					const auto index = static_cast<std::ptrdiff_t>(std::floor(fileTime * rate));
					float* out = own.data() + (at - first + i) * 2;

					if (time < clip.Start || index < 0 || static_cast<std::size_t>(index) * 2 + 1 >= source.size())
					{
						continue;
					}

					const float gain = clip.GainAt(time, duration) * d.Gain;
					out[0] = source[std::size_t(index) * 2] * gain * left;
					out[1] = source[std::size_t(index) * 2 + 1] * gain * right;
				}

				if (!clip.Effects.empty())
				{
					chain.Set(EvaluateAudioEffects(clip.Effects, clip.FileTime(d.Start + static_cast<double>(at) / rate)));
					chain.Process(own.data() + (at - first) * 2, static_cast<std::uint32_t>(count));
				}
			}

			auto* target = &mix.Samples;

			if (!clip.Bus.empty() && d.Buses.contains(clip.Bus))
			{
				auto& bus = busMix[clip.Bus];
				bus.resize(frames * 2, 0.0f);
				target = &bus;
			}

			for (std::size_t i = 0; i < own.size(); ++i)
			{
				(*target)[first * 2 + i] += own[i];
			}
		}

		for (auto& [name, buffer] : busMix)
		{
			runChain(d.Buses.at(name), buffer,
				[](double time)
				{
					return time;
				});

			for (std::size_t i = 0; i < buffer.size(); ++i)
			{
				mix.Samples[i] += buffer[i];
			}
		}

		runChain(d.Master, mix.Samples,
			[](double time)
			{
				return time;
			});
		return mix;
	}

	bool WriteWavFile(const std::filesystem::path& path, std::span<const float> samples, std::uint32_t sampleRate, std::uint32_t channels,
		std::string* error)
	{
		std::ofstream file(path, std::ios::binary | std::ios::trunc);

		if (!file)
		{
			if (error)
			{
				*error = "cannot write " + path.string();
			}

			return false;
		}

		const auto put32 = [&](std::uint32_t v)
		{
			file.write(reinterpret_cast<const char*>(&v), 4);
		};
		const auto put16 = [&](std::uint16_t v)
		{
			file.write(reinterpret_cast<const char*>(&v), 2);
		};
		const auto bytes = static_cast<std::uint32_t>(samples.size() * 2);
		file.write("RIFF", 4);
		put32(36 + bytes);
		file.write("WAVEfmt ", 8);
		put32(16);
		put16(1);
		put16(static_cast<std::uint16_t>(channels));
		put32(sampleRate);
		put32(sampleRate * channels * 2);
		put16(static_cast<std::uint16_t>(channels * 2));
		put16(16);
		file.write("data", 4);
		put32(bytes);
		std::vector<std::int16_t> pcm(samples.size());

		for (std::size_t i = 0; i < samples.size(); ++i)
		{
			pcm[i] = static_cast<std::int16_t>(std::lround(std::clamp(samples[i], -1.0f, 1.0f) * 32767.0f));
		}

		file.write(reinterpret_cast<const char*>(pcm.data()), static_cast<std::streamsize>(pcm.size() * 2));

		if (!file && error)
		{
			*error = "cannot write " + path.string();
		}

		return static_cast<bool>(file);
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

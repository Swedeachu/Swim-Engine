#include "Engine/Systems/Audio/AudioEffects.h"
#include "Engine/Systems/Replay/EditAudioEffects.h"
#include "Engine/Systems/Replay/Runtime/TimelineAudio.h"
#include "Tests/Framework/Test.h"

#include <thread>
#include <string>
#include <atomic>
#include <array>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <numbers>
#include <vector>

namespace
{

	std::vector<float> Sine(float frequency, std::uint32_t rate, std::size_t frames, float amplitude = 0.5f)
	{
		std::vector<float> samples(frames * 2);

		for (std::size_t i = 0; i < frames; ++i)
		{
			samples[i * 2] = samples[i * 2 + 1] =
				amplitude * std::sin(2.0f * std::numbers::pi_v<float> * frequency * float(i) / float(rate));
		}

		return samples;
	}

	float Rms(const std::vector<float>& samples, std::size_t from = 0)
	{
		double sum = 0.0;

		for (std::size_t i = from; i < samples.size(); ++i)
		{
			sum += double(samples[i]) * samples[i];
		}

		return static_cast<float>(std::sqrt(sum / double(std::max<std::size_t>(samples.size() - from, 1))));
	}

} // namespace

SWIM_TEST("Replay.AudioEffects", "ChainsFilterKeyAndExportLikeTheyPlay")
{
	// Every effect runs and stays finite; a low pass removes a tone far above its cutoff.
	for (const auto& spec : Engine::AudioEffectLibrary())
	{
		Engine::AudioEffectChain chain(48000);
		const Engine::AudioEffectSettings settings{ spec.Id, true, Engine::AudioEffectDefaults(spec) };
		chain.Set({ &settings, 1 });
		auto audio = Sine(440.0f, 48000, 4800);
		chain.Process(audio.data(), 4800);
		SWIM_CHECK(std::isfinite(Rms(audio)));
	}

	Engine::AudioEffectChain lowpass(48000);
	const Engine::AudioEffectSettings cut{ "lowpass", true, { 300.0f, 0.707f } };
	lowpass.Set({ &cut, 1 });
	auto high = Sine(8000.0f, 48000, 9600);
	const float before = Rms(high);
	lowpass.Process(high.data(), 9600);
	SWIM_CHECK(Rms(high, 4800) < before * 0.02f);

	// Export: a clip with a constant -6 dB gain effect on a track whose chain keys a gain
	// from 0 dB down to -60 dB over the second half.
	const auto folder = std::filesystem::temp_directory_path() / "audio-effects-test";
	std::filesystem::create_directories(folder);
	const auto tone = folder / "tone.wav";
	SWIM_REQUIRE(Engine::WriteWavFile(tone, Sine(220.0f, 48000, 48000), 48000));

	std::vector<Swim::Replay::ClipEffect> clipStack;
	const auto clipGain = Swim::Replay::AddAudioEffect(clipStack, "gain").Id;
	Swim::Replay::KeyAudioEffect(clipStack, clipGain, "gain", 0.0, -6.0f, {}, true);
	std::vector<Swim::Replay::ClipEffect> trackStack;
	const auto trackGain = Swim::Replay::AddAudioEffect(trackStack, "gain").Id;
	Swim::Replay::KeyAudioEffect(trackStack, trackGain, "gain", 0.5, 0.0f);
	Swim::Replay::KeyAudioEffect(trackStack, trackGain, "gain", 0.6, -60.0f);
	SWIM_CHECK_THROWS(Swim::Replay::AddAudioEffect(clipStack, "no_such_effect"), std::invalid_argument);

	Swim::Replay::AudioClip clip;
	clip.Path = tone.string();
	clip.Effects = Swim::Replay::AudioEffectKeysOf(clipStack);
	clip.Bus = "A1";
	Engine::TimelineMixDesc desc;
	desc.End = 1.0;
	desc.Buses["A1"] = Swim::Replay::AudioEffectKeysOf(trackStack);
	const auto mix = Engine::MixTimelineAudio({ &clip, 1 }, desc);

	if (!mix.Warnings.empty())
	{
		return; // Built without audio decoding.
	}

	SWIM_REQUIRE_EQUAL(mix.Samples.size(), std::size_t(96000));
	const std::vector<float> first(mix.Samples.begin() + 9600, mix.Samples.begin() + 48000);
	const std::vector<float> last(mix.Samples.begin() + 67200, mix.Samples.end());
	const float expected = 0.5f / std::numbers::sqrt2_v<float> * std::pow(10.0f, -6.0f / 20.0f);
	SWIM_CHECK_NEAR(Rms(first), expected, 0.01f);
	SWIM_CHECK(Rms(last) < expected * 0.01f);
}

SWIM_TEST("Replay.AudioEffects", "SwitchingEffectsNeverClicks")
{
	// A steady tone while a game turns its muffle and its echo on and off, from another thread, as
	// a race does for tunnels and jumps: no sample may leap further than the tone itself does.
	Engine::AudioEffectChain chain(48000);
	const auto set = [&](float muffle, float tunnel)
	{
		const std::array<Engine::AudioEffectSettings, 4> effects{ {
			{ "lowpass", muffle > 0.01f, { 20000.0f * std::pow(600.0f / 20000.0f, muffle), 0.9f } },
			{ "reverb", tunnel > 0.01f, { 0.6f + 0.2f * tunnel, 0.3f, 1.0f, 0.36f * tunnel } },
			{ "delay", tunnel > 0.01f, { 115.0f, 0.32f, 0.2f * tunnel, 1.0f, 5000.0f } },
			{ "limiter", true, { 0.0f, -3.0f, 140.0f } },
		} };
		chain.Set(effects);
	};
	set(0.0f, 0.0f);
	auto audio = Sine(220.0f, 48000, 96000);
	const auto leap = [](const std::vector<float>& samples)
	{
		float worst = 0.0f;

		for (std::size_t i = 4; i < samples.size(); ++i)
		{
			worst = std::max(worst, std::abs(samples[i] - 2.0f * samples[i - 2] + samples[i - 4])); // Second difference: a corner, not a slope.
		}

		return worst;
	};
	const float smooth = leap(audio);
	std::atomic<bool> done{ false };
	std::atomic<int> mode{ 0 };
	std::jthread game([&]
	{
		while (!done)
		{
			set(mode & 1 ? 1.0f : 0.0f, mode & 2 ? 1.0f : 0.0f);
		}
	});

	for (std::size_t at = 0; at + 240 <= 96000; at += 240)
	{
		mode = static_cast<int>(at / 12000) % 4; // A change every quarter of a second.
		chain.Process(audio.data() + at * 2, 240);
		std::this_thread::sleep_for(std::chrono::microseconds(200));
	}

	done = true;
	game.join();
	SWIM_CHECK_MESSAGE(leap(audio) < 0.008f, std::to_string(leap(audio)) + " against " + std::to_string(smooth));
}

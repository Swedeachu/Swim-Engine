#pragma once

#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace Engine
{

	enum class AudioEffectType : std::uint8_t
	{
		HighPass,
		LowPass,
		BandPass,
		LowShelf,
		HighShelf,
		Peak,
		Reverb,
		Delay,
		Distortion,
		Bitcrush,
		Compressor,
		Limiter,
		Chorus,
		Flanger,
		Pitch,
		Pan,
		Gain,
	};

	struct AudioEffectParamSpec
	{
		std::string Id; // Stable: saved and keyed by it.
		std::string Name;
		float Min = 0.0f;
		float Max = 1.0f;
		float Default = 0.0f;
		std::string Unit;	  // "Hz", "dB", "ms", "%"... for display.
		bool Integer = false; // Steps (modes, bits): not smoothed.
	};

	// An audio effect as an effects browser lists it ("Audio Effects" / Category).
	struct AudioEffectSpec
	{
		std::string Id; // Stable: saved in projects.
		std::string Name;
		std::string Category; // "Filter", "EQ", "Space", "Distortion", "Dynamics", "Modulation", "Utility".
		std::string Description;
		AudioEffectType Type = AudioEffectType::Gain;
		std::vector<AudioEffectParamSpec> Params;

		// The parameter's index, or -1.
		int FindParam(std::string_view id) const;
	};

	// Every audio effect, in browser order.
	const std::vector<AudioEffectSpec>& AudioEffectLibrary();

	const AudioEffectSpec* FindAudioEffect(std::string_view id);

	// One effect of a chain with its parameter values at a time (the spec's parameters in
	// order; missing ones take their defaults, values are clamped to the ranges).
	struct AudioEffectSettings
	{
		std::string Effect;
		bool Enabled = true;
		std::vector<float> Values;
	};

	// The values of a spec's parameters, defaults first, then the named ones.
	std::vector<float> AudioEffectDefaults(const AudioEffectSpec& spec);

	// An effect chain over interleaved float audio, applied in order. Set describes the chain
	// (any thread except the one processing; a parameter change glides there over a few
	// milliseconds, so calling it once a frame or once per 64 samples both sound smooth).
	// Process runs on the audio thread: it never allocates, and when Set holds the chain at
	// that moment the block passes through unchanged. Effects keep their state (reverb tails,
	// delay lines) while the chain keeps the same effect at the same position. Live voices,
	// buses and offline export use the same code, so an export sounds like the preview.
	class AudioEffectChain
	{

	  public:
		explicit AudioEffectChain(std::uint32_t sampleRate, std::uint32_t channels = 2);

		~AudioEffectChain();

		AudioEffectChain(const AudioEffectChain&) = delete;

		AudioEffectChain& operator=(const AudioEffectChain&) = delete;

		void Set(std::span<const AudioEffectSettings> effects);

		void Process(float* frames, std::uint32_t frameCount);

		// Clears every effect's state (a seek).
		void Reset();

		std::uint32_t GetSampleRate() const;

		std::uint32_t GetChannels() const;

		// No enabled effect: Process leaves the audio as it is.
		bool IsEmpty() const;

	  private:
		struct Impl;
		std::unique_ptr<Impl> impl;
	};

} // namespace Engine

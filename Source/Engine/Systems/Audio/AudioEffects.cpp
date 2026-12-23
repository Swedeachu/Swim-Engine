#include "Engine/Systems/Audio/AudioEffects.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <mutex>
#include <numbers>

namespace Engine
{

	namespace
	{

		constexpr std::uint32_t MaxChannels = 8;
		constexpr std::size_t MaxParams = 16;
		constexpr std::uint32_t Block = 16; // Frames between parameter glides and coefficient updates.
		constexpr float Pi = std::numbers::pi_v<float>;

		AudioEffectParamSpec P(
			std::string id, std::string name, float min, float max, float value, std::string unit = {}, bool integer = false)
		{
			return { std::move(id), std::move(name), min, max, value, std::move(unit), integer };
		}

		std::vector<AudioEffectSpec> BuildLibrary()
		{
			using T = AudioEffectType;
			const auto freq = [](float value)
			{
				return P("frequency", "Frequency", 20.0f, 20000.0f, value, "Hz");
			};
			const auto q = [](float value)
			{
				return P("q", "Q", 0.1f, 18.0f, value);
			};
			const auto gain = P("gain", "Gain", -24.0f, 24.0f, 0.0f, "dB");
			const auto mix = [](float value)
			{
				return P("mix", "Mix", 0.0f, 1.0f, value, "%");
			};

			return {
				{ "lowpass", "Low Pass", "Filter", "Removes the highs above a frequency.", T::LowPass, { freq(1000.0f), q(0.707f) } },
				{ "highpass", "High Pass", "Filter", "Removes the lows below a frequency.", T::HighPass, { freq(200.0f), q(0.707f) } },
				{ "bandpass", "Band Pass", "Filter", "Keeps a band around a frequency (radio, phone).", T::BandPass,
					{ freq(1200.0f), q(1.0f) } },
				{ "low_shelf", "Low Shelf", "EQ", "Raises or lowers everything below a frequency.", T::LowShelf, { freq(150.0f), gain } },
				{ "high_shelf", "High Shelf", "EQ", "Raises or lowers everything above a frequency.", T::HighShelf,
					{ freq(6000.0f), gain } },
				{ "peak_eq", "Parametric EQ", "EQ", "Raises or lowers a band around a frequency.", T::Peak,
					{ freq(1000.0f), gain, q(1.0f) } },
				{ "reverb", "Reverb", "Space", "A room: early reflections and a decaying tail.", T::Reverb,
					{ P("size", "Room Size", 0.0f, 1.0f, 0.7f), P("damping", "Damping", 0.0f, 1.0f, 0.5f),
						P("width", "Width", 0.0f, 1.0f, 1.0f), mix(0.3f) } },
				{ "delay", "Delay", "Space", "Echoes at a time, fed back, optionally bouncing left and right.", T::Delay,
					{ P("time", "Time", 1.0f, 2000.0f, 350.0f, "ms"), P("feedback", "Feedback", 0.0f, 0.95f, 0.4f, "%"), mix(0.35f),
						P("ping_pong", "Ping Pong", 0.0f, 1.0f, 0.0f, {}, true), P("tone", "Tone", 500.0f, 20000.0f, 8000.0f, "Hz") } },
				{ "distortion", "Distortion", "Distortion", "Overdrive (soft), clipping (hard) or wave folding.", T::Distortion,
					{ P("drive", "Drive", 0.0f, 48.0f, 12.0f, "dB"), P("mode", "Mode (Soft|Hard|Fold)", 0.0f, 2.0f, 0.0f, {}, true),
						P("tone", "Tone", 500.0f, 20000.0f, 9000.0f, "Hz"), P("output", "Output", -24.0f, 12.0f, -6.0f, "dB"),
						mix(1.0f) } },
				{ "bitcrush", "Bitcrush", "Distortion", "Fewer bits and a lower sample rate.", T::Bitcrush,
					{ P("bits", "Bits", 1.0f, 16.0f, 8.0f, {}, true), P("downsample", "Downsample", 1.0f, 32.0f, 4.0f, "x", true),
						mix(1.0f) } },
				{ "compressor", "Compressor", "Dynamics", "Turns loud parts down above a threshold.", T::Compressor,
					{ P("threshold", "Threshold", -60.0f, 0.0f, -18.0f, "dB"), P("ratio", "Ratio", 1.0f, 20.0f, 4.0f, ":1"),
						P("attack", "Attack", 0.1f, 200.0f, 10.0f, "ms"), P("release", "Release", 5.0f, 2000.0f, 120.0f, "ms"),
						P("knee", "Knee", 0.0f, 24.0f, 6.0f, "dB"), P("makeup", "Makeup", 0.0f, 24.0f, 0.0f, "dB") } },
				{ "limiter", "Limiter", "Dynamics", "Keeps peaks under a ceiling.", T::Limiter,
					{ P("input", "Input Gain", 0.0f, 24.0f, 0.0f, "dB"), P("ceiling", "Ceiling", -24.0f, 0.0f, -1.0f, "dB"),
						P("release", "Release", 1.0f, 1000.0f, 60.0f, "ms") } },
				{ "chorus", "Chorus", "Modulation", "Slightly detuned copies for a wider, thicker sound.", T::Chorus,
					{ P("rate", "Rate", 0.05f, 5.0f, 0.8f, "Hz"), P("depth", "Depth", 0.0f, 10.0f, 3.0f, "ms"),
						P("delay", "Delay", 5.0f, 40.0f, 15.0f, "ms"), P("feedback", "Feedback", -0.9f, 0.9f, 0.0f), mix(0.5f) } },
				{ "flanger", "Flanger", "Modulation", "A sweeping comb filter (jet sound).", T::Flanger,
					{ P("rate", "Rate", 0.05f, 5.0f, 0.25f, "Hz"), P("depth", "Depth", 0.0f, 5.0f, 2.0f, "ms"),
						P("delay", "Delay", 0.1f, 10.0f, 1.0f, "ms"), P("feedback", "Feedback", -0.95f, 0.95f, 0.6f), mix(0.5f) } },
				{ "pitch", "Pitch Shift", "Modulation", "Shifts the pitch without changing the speed.", T::Pitch,
					{ P("semitones", "Semitones", -24.0f, 24.0f, 0.0f, "st"), P("window", "Window", 20.0f, 100.0f, 50.0f, "ms"),
						mix(1.0f) } },
				{ "pan", "Pan", "Utility", "Left-right balance and stereo width.", T::Pan,
					{ P("pan", "Pan", -1.0f, 1.0f, 0.0f), P("width", "Width", 0.0f, 2.0f, 1.0f) } },
				{ "gain", "Gain", "Utility", "Volume in decibels.", T::Gain, { P("gain", "Gain", -60.0f, 24.0f, 0.0f, "dB") } },
			};
		}

		float FromDecibels(float db)
		{
			return std::pow(10.0f, db / 20.0f);
		}

		float ToDecibels(float gain)
		{
			return 20.0f * std::log10(std::max(gain, 1e-9f));
		}

		// RBJ cookbook biquad, transposed direct form II.
		struct Biquad
		{
			float B0 = 1.0f, B1 = 0.0f, B2 = 0.0f, A1 = 0.0f, A2 = 0.0f;
			std::array<float, MaxChannels> Z1{};
			std::array<float, MaxChannels> Z2{};

			void Design(AudioEffectType type, float rate, float frequency, float q, float gainDb)
			{
				const float w = 2.0f * Pi * std::clamp(frequency, 10.0f, rate * 0.49f) / rate;
				const float cw = std::cos(w);
				const float sw = std::sin(w);
				const float alpha = sw / (2.0f * std::max(q, 0.05f));
				const float a = std::pow(10.0f, gainDb / 40.0f);
				float b0 = 1, b1 = 0, b2 = 0, a0 = 1, a1 = 0, a2 = 0;

				switch (type)
				{
				case AudioEffectType::Peak:
					b0 = 1 + alpha * a, b1 = -2 * cw, b2 = 1 - alpha * a, a0 = 1 + alpha / a, a1 = -2 * cw, a2 = 1 - alpha / a;
					break;
				case AudioEffectType::LowShelf:
				case AudioEffectType::HighShelf:
				{
					const float s = 2.0f * std::sqrt(a) * (sw / (2.0f * 0.707f));
					const float sign = type == AudioEffectType::LowShelf ? 1.0f : -1.0f;
					b0 = a * ((a + 1) - sign * (a - 1) * cw + s);
					b1 = sign * 2 * a * ((a - 1) - sign * (a + 1) * cw);
					b2 = a * ((a + 1) - sign * (a - 1) * cw - s);
					a0 = (a + 1) + sign * (a - 1) * cw + s;
					a1 = -sign * 2 * ((a - 1) + sign * (a + 1) * cw);
					a2 = (a + 1) + sign * (a - 1) * cw - s;
					break;
				}
				default:
					break;
				}

				B0 = b0 / a0, B1 = b1 / a0, B2 = b2 / a0, A1 = a1 / a0, A2 = a2 / a0;
			}

			float Run(float x, std::uint32_t c)
			{
				const float y = B0 * x + Z1[c];
				Z1[c] = B1 * x - A1 * y + Z2[c];
				Z2[c] = B2 * x - A2 * y;
				return y;
			}
		};

		// The same low, high and band pass, in the form whose state stays right while the cutoff moves: a
		// biquad's coefficients changed under it make it jump.
		struct Sweepable
		{
			float G = -1.0f;
			std::array<float, MaxChannels> A{};
			std::array<float, MaxChannels> B{};

			void Run(AudioEffectType type, float* frames, std::uint32_t count, std::uint32_t channels, float rate, float frequency, float q)
			{
				const float to = std::tan(Pi * std::clamp(frequency, 10.0f, rate * 0.49f) / rate);
				const float from = G < 0.0f ? to : G;
				const float k = 1.0f / std::max(q, 0.05f);
				G = to;

				for (std::uint32_t i = 0; i < count; ++i)
				{
					const float g = from + (to - from) * static_cast<float>(i + 1) / static_cast<float>(count);
					const float a1 = 1.0f / (1.0f + g * (g + k));

					for (std::uint32_t c = 0; c < channels; ++c)
					{
						float& x = frames[i * channels + c];
						const float v3 = x - B[c];
						const float v1 = a1 * (A[c] + g * v3);
						const float v2 = B[c] + g * v1;
						A[c] = 2.0f * v1 - A[c];
						B[c] = 2.0f * v2 - B[c];
						x = type == AudioEffectType::LowPass ? v2 : type == AudioEffectType::HighPass ? x - k * v1 - v2 : k * v1;
					}
				}
			}
		};

		// A delay line read at fractional positions.
		struct DelayLine
		{
			std::vector<float> Data;
			std::uint32_t Write = 0;

			void Resize(std::size_t size) { Data.assign(std::max<std::size_t>(size, 4), 0.0f); }

			void Push(float x)
			{
				Data[Write] = x;
				Write = Write + 1 == Data.size() ? 0 : Write + 1;
			}

			// Samples back from the newest (1: the last pushed).
			float Read(float back) const
			{
				const auto size = static_cast<float>(Data.size());
				back = std::clamp(back, 1.0f, size - 2.0f);
				float position = static_cast<float>(Write) - back;

				if (position < 0.0f)
				{
					position += size;
				}

				const auto i = static_cast<std::size_t>(position);
				const float f = position - static_cast<float>(i);
				const float a = Data[i];
				const float b = Data[i + 1 == Data.size() ? 0 : i + 1];
				return a + (b - a) * f;
			}

			void Clear() { std::fill(Data.begin(), Data.end(), 0.0f); }
		};

		// Freeverb's comb and all-pass network (one per channel, the right one spread).
		struct Comb
		{
			std::vector<float> Data;
			std::size_t At = 0;
			float Store = 0.0f;

			float Run(float x, float feedback, float damp)
			{
				const float y = Data[At];
				Store = y * (1.0f - damp) + Store * damp;
				Data[At] = x + Store * feedback;
				At = At + 1 == Data.size() ? 0 : At + 1;
				return y;
			}
		};

		struct AllPass
		{
			std::vector<float> Data;
			std::size_t At = 0;

			float Run(float x)
			{
				const float b = Data[At];
				Data[At] = x + b * 0.5f;
				At = At + 1 == Data.size() ? 0 : At + 1;
				return b - x;
			}
		};

		struct Unit
		{
			const AudioEffectSpec* Spec = nullptr;
			// Written by whoever sets the chain, read by the audio thread, with no lock between them.
			std::atomic<bool> Enabled{ true };
			std::array<std::atomic<float>, MaxParams> Target{};
			float Blend = 1.0f; // How much of it is heard: glides, so turning it on or off never clicks.
			std::vector<float> Current;

			Biquad Filter;
			Sweepable Sweep;
			std::array<DelayLine, MaxChannels> Lines;
			std::array<float, MaxChannels> Low{};
			std::array<std::array<Comb, 8>, 2> Combs;
			std::array<std::array<AllPass, 4>, 2> AllPasses;
			std::array<float, MaxChannels> Held{};
			std::uint32_t HoldCount = 0;
			float Envelope = 0.0f;
			float Phase = 0.0f;
		};

		void Prepare(Unit& unit, std::uint32_t rate, std::uint32_t channels)
		{
			const float scale = static_cast<float>(rate) / 44100.0f;

			switch (unit.Spec->Type)
			{
			case AudioEffectType::Reverb:
			{
				static constexpr int CombSizes[8] = { 1116, 1188, 1277, 1356, 1422, 1491, 1557, 1617 };
				static constexpr int AllPassSizes[4] = { 556, 441, 341, 225 };

				for (int side = 0; side < 2; ++side)
				{
					for (int i = 0; i < 8; ++i)
					{
						unit.Combs[side][i].Data.assign(static_cast<std::size_t>((CombSizes[i] + side * 23) * scale) + 1, 0.0f);
					}

					for (int i = 0; i < 4; ++i)
					{
						unit.AllPasses[side][i].Data.assign(static_cast<std::size_t>((AllPassSizes[i] + side * 23) * scale) + 1, 0.0f);
					}
				}

				break;
			}
			case AudioEffectType::Delay:
				for (std::uint32_t c = 0; c < channels; ++c)
				{
					unit.Lines[c].Resize(static_cast<std::size_t>(rate * 2.1));
				}

				break;
			case AudioEffectType::Chorus:
			case AudioEffectType::Flanger:
			case AudioEffectType::Pitch:
				for (std::uint32_t c = 0; c < channels; ++c)
				{
					unit.Lines[c].Resize(static_cast<std::size_t>(rate * 0.12));
				}

				break;
			default:
				break;
			}
		}

		void Clear(Unit& unit)
		{
			unit.Sweep = {};
			unit.Filter.Z1 = {};
			unit.Filter.Z2 = {};

			for (auto& line : unit.Lines)
			{
				line.Clear();
			}

			for (auto& side : unit.Combs)
			{
				for (auto& comb : side)
				{
					std::fill(comb.Data.begin(), comb.Data.end(), 0.0f);
					comb.Store = 0.0f;
				}
			}

			for (auto& side : unit.AllPasses)
			{
				for (auto& pass : side)
				{
					std::fill(pass.Data.begin(), pass.Data.end(), 0.0f);
				}
			}

			unit.Low = {};
			unit.Held = {};
			unit.HoldCount = 0;
			unit.Envelope = 0.0f;
			unit.Phase = 0.0f;
		}

		float Shape(float x, int mode)
		{
			switch (mode)
			{
			case 1:
				return std::clamp(x, -1.0f, 1.0f);
			case 2:
			{
				// Folds back into -1..1 (a triangle of the input).
				const float t = std::fmod(std::abs(x + 1.0f), 4.0f);
				return (t < 2.0f ? t : 4.0f - t) - 1.0f;
			}
			default:
				return std::tanh(x);
			}
		}

		// One block (at most Block frames) of one effect, its parameters already glided.
		void Run(Unit& unit, float* frames, std::uint32_t count, std::uint32_t channels, float rate, float from = 1.0f, float to = 1.0f)
		{
			const auto& v = unit.Current;
			const std::uint32_t stereo = std::min(channels, 2u);
			// What an echo is fed comes in with the effect: fed at full from its first sample, the first
			// echo would start with a click however softly the effect itself was turned up.
			const auto feed = [&](std::uint32_t i) { return from + (to - from) * static_cast<float>(i + 1) / static_cast<float>(count); };

			switch (unit.Spec->Type)
			{
			case AudioEffectType::LowPass:
			case AudioEffectType::HighPass:
			case AudioEffectType::BandPass:
				unit.Sweep.Run(unit.Spec->Type, frames, count, channels, rate, v[0], v[1]);
				return;
			case AudioEffectType::LowShelf:
			case AudioEffectType::HighShelf:
			case AudioEffectType::Peak:
			{
				const auto type = unit.Spec->Type;
				const bool shelf = type == AudioEffectType::LowShelf || type == AudioEffectType::HighShelf;
				const float q = shelf ? 0.707f : (type == AudioEffectType::Peak ? v[2] : v[1]);
				const float gain = shelf || type == AudioEffectType::Peak ? v[1] : 0.0f;
				unit.Filter.Design(type, rate, v[0], q, gain);

				for (std::uint32_t i = 0; i < count; ++i)
				{
					for (std::uint32_t c = 0; c < channels; ++c)
					{
						auto& x = frames[i * channels + c];
						x = unit.Filter.Run(x, c);
					}
				}

				return;
			}
			case AudioEffectType::Reverb:
			{
				const float feedback = 0.7f + v[0] * 0.28f;
				const float damp = v[1] * 0.4f;
				const float wet = v[3] * 3.0f;
				const float wet1 = wet * (v[2] / 2.0f + 0.5f);
				const float wet2 = wet * ((1.0f - v[2]) / 2.0f);
				const float dry = 1.0f - v[3];

				for (std::uint32_t i = 0; i < count; ++i)
				{
					float* f = frames + i * channels;
					const float input = (f[0] + f[stereo - 1]) * 0.015f * feed(i);
					float out[2] = { 0.0f, 0.0f };

					for (int side = 0; side < 2; ++side)
					{
						for (auto& comb : unit.Combs[side])
						{
							out[side] += comb.Run(input, feedback, damp);
						}

						for (auto& pass : unit.AllPasses[side])
						{
							out[side] = pass.Run(out[side]);
						}
					}

					if (stereo == 2)
					{
						const float l = out[0] * wet1 + out[1] * wet2;
						const float r = out[1] * wet1 + out[0] * wet2;
						f[0] = f[0] * dry + l;
						f[1] = f[1] * dry + r;
					}
					else
					{
						f[0] = f[0] * dry + (out[0] + out[1]) * 0.5f * wet;
					}
				}

				return;
			}
			case AudioEffectType::Delay:
			{
				const float samples = v[0] * 0.001f * rate;
				const float feedback = v[1];
				const float mix = v[2];
				const bool pingPong = v[3] >= 0.5f && stereo == 2;
				const float k = 1.0f - std::exp(-2.0f * Pi * v[4] / rate);

				for (std::uint32_t i = 0; i < count; ++i)
				{
					float* f = frames + i * channels;
					float echoes[MaxChannels];

					for (std::uint32_t c = 0; c < channels; ++c)
					{
						const float echo = unit.Lines[c].Read(samples);
						unit.Low[c] += (echo - unit.Low[c]) * k;
						echoes[c] = unit.Low[c];
					}

					for (std::uint32_t c = 0; c < channels; ++c)
					{
						const float input = pingPong ? (c == 0 ? (f[0] + f[1]) * 0.5f : 0.0f) : f[c];
						const float fed = pingPong && c < 2 ? echoes[1 - c] : echoes[c];
						unit.Lines[c].Push(input * feed(i) + fed * feedback);
						f[c] = f[c] * (1.0f - mix) + echoes[c] * mix;
					}
				}

				return;
			}
			case AudioEffectType::Distortion:
			{
				const float drive = FromDecibels(v[0]);
				const int mode = static_cast<int>(std::lround(v[1]));
				const float k = 1.0f - std::exp(-2.0f * Pi * v[2] / rate);
				const float output = FromDecibels(v[3]);
				const float mix = v[4];

				for (std::uint32_t i = 0; i < count * channels; ++i)
				{
					const std::uint32_t c = i % channels;
					const float shaped = Shape(frames[i] * drive, mode);
					unit.Low[c] += (shaped - unit.Low[c]) * k;
					frames[i] = frames[i] * (1.0f - mix) + unit.Low[c] * output * mix;
				}

				return;
			}
			case AudioEffectType::Bitcrush:
			{
				const float levels = std::exp2(std::round(v[0]) - 1.0f);
				const auto hold = static_cast<std::uint32_t>(std::max(1.0f, std::round(v[1])));
				const float mix = v[2];

				for (std::uint32_t i = 0; i < count; ++i)
				{
					float* f = frames + i * channels;

					if (unit.HoldCount == 0)
					{
						for (std::uint32_t c = 0; c < channels; ++c)
						{
							unit.Held[c] = std::round(f[c] * levels) / levels;
						}
					}

					unit.HoldCount = (unit.HoldCount + 1) % hold;

					for (std::uint32_t c = 0; c < channels; ++c)
					{
						f[c] = f[c] * (1.0f - mix) + unit.Held[c] * mix;
					}
				}

				return;
			}
			case AudioEffectType::Compressor:
			case AudioEffectType::Limiter:
			{
				const bool limiter = unit.Spec->Type == AudioEffectType::Limiter;
				const float input = limiter ? FromDecibels(v[0]) : 1.0f;
				const float threshold = limiter ? v[1] : v[0];
				const float ratio = limiter ? 1000.0f : v[1];
				const float attack = limiter ? 0.0f : std::exp(-1.0f / (v[2] * 0.001f * rate));
				const float release = std::exp(-1.0f / ((limiter ? v[2] : v[3]) * 0.001f * rate));
				const float knee = limiter ? 0.0f : v[4];
				const float makeup = limiter ? 1.0f : FromDecibels(v[5]);
				const float ceiling = FromDecibels(threshold);

				for (std::uint32_t i = 0; i < count; ++i)
				{
					float* f = frames + i * channels;
					float peak = 0.0f;

					for (std::uint32_t c = 0; c < channels; ++c)
					{
						f[c] *= input;
						peak = std::max(peak, std::abs(f[c]));
					}

					// Gain reduction in dB from the soft-knee curve, then the envelope.
					const float level = ToDecibels(peak);
					const float over = level - threshold;
					float reduce = 0.0f;

					if (2.0f * over > knee)
					{
						reduce = over * (1.0f - 1.0f / ratio);
					}
					else if (knee > 0.0f && 2.0f * over > -knee)
					{
						const float x = over + knee / 2.0f;
						reduce = (1.0f - 1.0f / ratio) * x * x / (2.0f * knee);
					}

					const float coefficient = reduce > unit.Envelope ? attack : release;
					unit.Envelope = reduce + (unit.Envelope - reduce) * coefficient;
					const float gain = FromDecibels(-unit.Envelope) * makeup;

					for (std::uint32_t c = 0; c < channels; ++c)
					{
						f[c] *= gain;

						if (limiter)
						{
							f[c] = std::clamp(f[c], -ceiling, ceiling);
						}
					}
				}

				return;
			}
			case AudioEffectType::Chorus:
			case AudioEffectType::Flanger:
			{
				const float step = v[0] / rate;
				const float depth = v[1] * 0.001f * rate;
				const float base = v[2] * 0.001f * rate;
				const float feedback = v[3];
				const float mix = v[4];

				for (std::uint32_t i = 0; i < count; ++i)
				{
					float* f = frames + i * channels;

					for (std::uint32_t c = 0; c < channels; ++c)
					{
						const float lfo = 0.5f + 0.5f * std::sin(2.0f * Pi * (unit.Phase + 0.25f * static_cast<float>(c)));
						const float wet = unit.Lines[c].Read(base + depth * lfo);
						unit.Lines[c].Push(f[c] + wet * feedback);
						f[c] = f[c] * (1.0f - mix * 0.5f) + wet * mix;
					}

					unit.Phase += step;
					unit.Phase -= std::floor(unit.Phase);
				}

				return;
			}
			case AudioEffectType::Pitch:
			{
				// Two taps sweep a delay line at the pitch ratio, half a window apart,
				// crossfaded so each fades out before it jumps back.
				const float ratio = std::exp2(v[0] / 12.0f);
				const float window = v[1] * 0.001f * rate;
				const float step = (1.0f - ratio) / window;
				const float mix = v[2];

				for (std::uint32_t i = 0; i < count; ++i)
				{
					float* f = frames + i * channels;
					const float a = unit.Phase;
					const float b = a + 0.5f - std::floor(a + 0.5f);
					const float wa = std::sin(Pi * a);
					const float wb = std::sin(Pi * b);

					for (std::uint32_t c = 0; c < channels; ++c)
					{
						unit.Lines[c].Push(f[c]);
						const float wet = unit.Lines[c].Read(1.0f + a * window) * wa * wa + unit.Lines[c].Read(1.0f + b * window) * wb * wb;
						f[c] = f[c] * (1.0f - mix) + wet * mix;
					}

					unit.Phase += step;
					unit.Phase -= std::floor(unit.Phase);
				}

				return;
			}
			case AudioEffectType::Pan:
			{
				if (stereo < 2)
				{
					return;
				}

				const float angle = (v[0] + 1.0f) * Pi / 4.0f;
				const float left = std::cos(angle) * std::numbers::sqrt2_v<float>;
				const float right = std::sin(angle) * std::numbers::sqrt2_v<float>;
				const float width = v[1];

				for (std::uint32_t i = 0; i < count; ++i)
				{
					float* f = frames + i * channels;
					const float mid = (f[0] + f[1]) * 0.5f;
					const float side = (f[0] - f[1]) * 0.5f * width;
					f[0] = (mid + side) * std::min(left, 1.0f);
					f[1] = (mid - side) * std::min(right, 1.0f);
				}

				return;
			}
			case AudioEffectType::Gain:
			{
				const float gain = FromDecibels(v[0]);

				for (std::uint32_t i = 0; i < count * channels; ++i)
				{
					frames[i] *= gain;
				}

				return;
			}
			}
		}

	} // namespace

	int AudioEffectSpec::FindParam(std::string_view id) const
	{
		for (std::size_t i = 0; i < Params.size(); ++i)
		{
			if (Params[i].Id == id)
			{
				return static_cast<int>(i);
			}
		}

		return -1;
	}

	const std::vector<AudioEffectSpec>& AudioEffectLibrary()
	{
		static const std::vector<AudioEffectSpec> library = BuildLibrary();
		return library;
	}

	const AudioEffectSpec* FindAudioEffect(std::string_view id)
	{
		for (const auto& spec : AudioEffectLibrary())
		{
			if (spec.Id == id)
			{
				return &spec;
			}
		}

		return nullptr;
	}

	std::vector<float> AudioEffectDefaults(const AudioEffectSpec& spec)
	{
		std::vector<float> values;

		for (const auto& param : spec.Params)
		{
			values.push_back(param.Default);
		}

		return values;
	}

	struct AudioEffectChain::Impl
	{
		std::uint32_t Rate = 48000;
		std::uint32_t Channels = 2;
		std::mutex Lock;
		std::vector<std::unique_ptr<Unit>> Units;
		std::atomic<bool> Empty{ true };
		float Glide = 0.0f;
		float Fade = 0.0f; // Of Blend, a block.
		std::mutex SetLock; // One Set at a time. Lock is only for changing which effects there are.
	};

	AudioEffectChain::AudioEffectChain(std::uint32_t sampleRate, std::uint32_t channels) : impl(std::make_unique<Impl>())
	{
		impl->Rate = std::max(sampleRate, 8000u);
		impl->Channels = std::clamp(channels, 1u, MaxChannels);
		// Some 25 ms to reach a new value.
		impl->Fade = static_cast<float>(Block) / (0.02f * static_cast<float>(impl->Rate));
		impl->Glide = 1.0f - std::exp(-static_cast<float>(Block) / (0.025f * static_cast<float>(impl->Rate)));
	}

	AudioEffectChain::~AudioEffectChain() = default;

	void AudioEffectChain::Set(std::span<const AudioEffectSettings> effects)
	{
		std::lock_guard setting(impl->SetLock);
		std::vector<std::pair<const AudioEffectSpec*, const AudioEffectSettings*>> wanted;
		wanted.reserve(effects.size());

		for (const auto& settings : effects)
		{
			if (const auto* spec = FindAudioEffect(settings.Effect); spec && spec->Params.size() <= MaxParams)
			{
				wanted.push_back({ spec, &settings });
			}
		}

		bool same = wanted.size() == impl->Units.size();

		for (std::size_t i = 0; i < wanted.size() && same; ++i)
		{
			same = impl->Units[i]->Spec == wanted[i].first;
		}

		std::vector<std::unique_ptr<Unit>> created(wanted.size());
		bool empty = true;

		for (std::size_t i = 0; i < wanted.size(); ++i)
		{
			const auto& [spec, settings] = wanted[i];
			Unit* unit = i < impl->Units.size() && impl->Units[i]->Spec == spec ? impl->Units[i].get() : nullptr;
			const bool fresh = unit == nullptr;

			if (fresh)
			{
				created[i] = std::make_unique<Unit>();
				unit = created[i].get();
				unit->Spec = spec;
				Prepare(*unit, impl->Rate, impl->Channels);
			}

			auto values = AudioEffectDefaults(*spec);

			for (std::size_t p = 0; p < values.size() && p < settings->Values.size(); ++p)
			{
				const auto& param = spec->Params[p];
				values[p] = std::clamp(std::isfinite(settings->Values[p]) ? settings->Values[p] : param.Default, param.Min, param.Max);
			}

			for (std::size_t p = 0; p < values.size(); ++p)
			{
				unit->Target[p].store(values[p], std::memory_order_relaxed);
			}

			unit->Enabled.store(settings->Enabled, std::memory_order_relaxed);

			if (fresh)
			{
				unit->Current = std::move(values);
				unit->Blend = settings->Enabled ? 1.0f : 0.0f;
			}

			empty = empty && !settings->Enabled;
		}

		if (!same)
		{
			std::vector<std::unique_ptr<Unit>> retired; // Freed after the lock is let go.
			{
				std::lock_guard lock(impl->Lock);

				for (std::size_t i = 0; i < created.size(); ++i)
				{
					if (!created[i])
					{
						created[i] = std::move(impl->Units[i]);
					}
				}

				retired = std::move(impl->Units);
				impl->Units = std::move(created);
			}
		}

		impl->Empty.store(empty, std::memory_order_release);
	}

	void AudioEffectChain::Process(float* frames, std::uint32_t frameCount)
	{
		// Held elsewhere only for a few pointer moves, when the effects themselves change. (It used to
		// let the block through untouched then: a click, every time.)
		std::lock_guard lock(impl->Lock);
		const auto rate = static_cast<float>(impl->Rate);
		const auto channels = impl->Channels;
		std::array<float, Block * MaxChannels> dry;

		for (std::uint32_t at = 0; at < frameCount; at += Block)
		{
			const std::uint32_t count = std::min(Block, frameCount - at);
			float* block = frames + std::size_t(at) * channels;

			for (auto& unit : impl->Units)
			{
				const float goal = unit->Enabled.load(std::memory_order_relaxed) ? 1.0f : 0.0f;
				const float from = unit->Blend;

				if (from == 0.0f && goal == 0.0f)
				{
					continue;
				}

				for (std::size_t p = 0; p < unit->Current.size(); ++p)
				{
					auto& current = unit->Current[p];
					const float target = unit->Target[p].load(std::memory_order_relaxed);
					// Silent until now: it starts where it is wanted.
					current = unit->Spec->Params[p].Integer || from == 0.0f ? target : current + (target - current) * impl->Glide;
				}

				const float to = goal > from ? std::min(from + impl->Fade, goal) : std::max(from - impl->Fade, goal);
				unit->Blend = to;

				if (from == 1.0f && to == 1.0f)
				{
					Run(*unit, block, count, channels, rate);
					continue;
				}

				std::copy_n(block, std::size_t(count) * channels, dry.data());
				Run(*unit, block, count, channels, rate, from, to);

				for (std::uint32_t i = 0; i < count; ++i)
				{
					const float wet = from + (to - from) * static_cast<float>(i + 1) / static_cast<float>(count);

					for (std::uint32_t c = 0; c < channels; ++c)
					{
						float& x = block[i * channels + c];
						x = dry[i * channels + c] + (x - dry[i * channels + c]) * wet;
					}
				}

				if (to == 0.0f)
				{
					Clear(*unit); // No old tail when it comes back.
				}
			}
		}
	}

	void AudioEffectChain::Reset()
	{
		std::lock_guard setting(impl->SetLock);
		std::lock_guard lock(impl->Lock);

		for (auto& unit : impl->Units)
		{
			Clear(*unit);
			unit->Blend = unit->Enabled.load(std::memory_order_relaxed) ? 1.0f : 0.0f;

			for (std::size_t p = 0; p < unit->Current.size(); ++p)
			{
				unit->Current[p] = unit->Target[p].load(std::memory_order_relaxed);
			}
		}
	}

	std::uint32_t AudioEffectChain::GetSampleRate() const
	{
		return impl->Rate;
	}

	std::uint32_t AudioEffectChain::GetChannels() const
	{
		return impl->Channels;
	}

	bool AudioEffectChain::IsEmpty() const
	{
		return impl->Empty.load(std::memory_order_acquire);
	}

} // namespace Engine

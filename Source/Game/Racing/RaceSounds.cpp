#include "Game/Racing/RaceSounds.h"

#include "Game/Racing/BreakSounds.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <fstream>
#include <functional>
#include <string>
#include <system_error>
#include <vector>

namespace Game::Racing
{

	namespace
	{

		constexpr int Rate = 44100;
		constexpr float Pi = 3.14159265f;
		constexpr float TwoPi = 6.2831853f;
		// Bump when any sound changes, so old caches are rebuilt.
		constexpr const char* CacheVersion = "v9"; // v9: what breaks (BreakSounds.h).

		using Buffer = std::vector<float>;

		struct Rng
		{
			std::uint32_t State;

			explicit Rng(std::uint32_t seed) : State(seed ? seed : 1u) {}

			float Unit()
			{
				State ^= State << 13;
				State ^= State >> 17;
				State ^= State << 5;
				return static_cast<float>(State & 0xffffffu) / static_cast<float>(0x1000000u);
			}

			float Noise() { return Unit() * 2.0f - 1.0f; }

			float Range(float a, float b) { return a + (b - a) * Unit(); }
		};

		int Samples(float seconds)
		{
			return static_cast<int>(seconds * static_cast<float>(Rate));
		}

		float Time(int i)
		{
			return static_cast<float>(i) / static_cast<float>(Rate);
		}

		// One-pole low pass.
		struct LowPass
		{
			float Y = 0.0f;
			float A = 1.0f;

			void Set(float cutoff) { A = 1.0f - std::exp(-TwoPi * std::clamp(cutoff, 5.0f, 20000.0f) / static_cast<float>(Rate)); }

			float Run(float x)
			{
				Y += A * (x - Y);
				return Y;
			}
		};

		// RBJ biquad band pass (constant 0 dB peak).
		struct BandPass
		{
			float B0 = 0, B1 = 0, B2 = 0, A1 = 0, A2 = 0;
			float X1 = 0, X2 = 0, Y1 = 0, Y2 = 0;

			void Set(float centre, float q)
			{
				const float w = TwoPi * std::clamp(centre, 20.0f, 18000.0f) / static_cast<float>(Rate);
				const float alpha = std::sin(w) / (2.0f * std::max(q, 0.1f));
				const float a0 = 1.0f + alpha;
				B0 = alpha / a0;
				B1 = 0.0f;
				B2 = -alpha / a0;
				A1 = -2.0f * std::cos(w) / a0;
				A2 = (1.0f - alpha) / a0;
			}

			float Run(float x)
			{
				const float y = B0 * x + B1 * X1 + B2 * X2 - A1 * Y1 - A2 * Y2;
				X2 = X1;
				X1 = x;
				Y2 = Y1;
				Y1 = y;
				return y;
			}
		};

		float Env(float t, float attack, float decay)
		{
			if (t < 0.0f)
			{
				return 0.0f;
			}

			if (t < attack)
			{
				return t / std::max(attack, 1e-4f);
			}

			return std::exp(-(t - attack) / std::max(decay, 1e-4f));
		}

		void Normalize(Buffer& buffer, float peak)
		{
			float most = 1e-6f;

			for (float s : buffer)
			{
				most = std::max(most, std::abs(s));
			}

			const float scale = peak / most;

			for (float& s : buffer)
			{
				s *= scale;
			}
		}

		// Crossfades the extra tail into the head so the loop has no seam; returns `length` samples.
		Buffer MakeLoop(const Buffer& raw, int length)
		{
			const int fade = static_cast<int>(raw.size()) - length;
			Buffer out(raw.begin(), raw.begin() + length);

			for (int i = 0; i < fade && i < length; ++i)
			{
				const float t = static_cast<float>(i) / static_cast<float>(fade);
				out[static_cast<std::size_t>(i)] = raw[static_cast<std::size_t>(length + i)] * (1.0f - t) + raw[static_cast<std::size_t>(i)] * t;
			}

			return out;
		}

		// A small Schroeder room: four combs, two all-passes, mixed in.
		void Reverb(Buffer& buffer, float mix, float size)
		{
			const int combs[4] = { 1557, 1617, 1491, 1422 };
			const int passes[2] = { 225, 556 };
			Buffer wet(buffer.size(), 0.0f);

			for (int c = 0; c < 4; ++c)
			{
				const int delay = static_cast<int>(static_cast<float>(combs[c]) * size);
				Buffer line(static_cast<std::size_t>(delay), 0.0f);
				int at = 0;
				float filter = 0.0f;

				for (std::size_t i = 0; i < buffer.size(); ++i)
				{
					const float out = line[static_cast<std::size_t>(at)];
					filter = out * 0.6f + filter * 0.4f;
					line[static_cast<std::size_t>(at)] = buffer[i] + filter * 0.8f;
					at = (at + 1) % delay;
					wet[i] += out * 0.25f;
				}
			}

			for (int p = 0; p < 2; ++p)
			{
				Buffer line(static_cast<std::size_t>(passes[p]), 0.0f);
				int at = 0;

				for (float& s : wet)
				{
					const float delayed = line[static_cast<std::size_t>(at)];
					const float out = -s + delayed;
					line[static_cast<std::size_t>(at)] = s + delayed * 0.5f;
					at = (at + 1) % passes[p];
					s = out;
				}
			}

			for (std::size_t i = 0; i < buffer.size(); ++i)
			{
				buffer[i] = buffer[i] * (1.0f - mix * 0.5f) + wet[i] * mix;
			}
		}

		bool WriteWav(const std::filesystem::path& path, const Buffer& buffer)
		{
			std::ofstream file(path, std::ios::binary);

			if (!file)
			{
				return false;
			}

			const auto u32 = [&](std::uint32_t v)
			{
				file.write(reinterpret_cast<const char*>(&v), 4);
			};
			const auto u16 = [&](std::uint16_t v)
			{
				file.write(reinterpret_cast<const char*>(&v), 2);
			};
			const std::uint32_t bytes = static_cast<std::uint32_t>(buffer.size() * 2);
			file.write("RIFF", 4);
			u32(36 + bytes);
			file.write("WAVEfmt ", 8);
			u32(16);
			u16(1);
			u16(1);
			u32(Rate);
			u32(Rate * 2);
			u16(2);
			u16(16);
			file.write("data", 4);
			u32(bytes);

			for (float s : buffer)
			{
				const auto v = static_cast<std::int16_t>(std::clamp(s, -1.0f, 1.0f) * 32767.0f);
				file.write(reinterpret_cast<const char*>(&v), 2);
			}

			return static_cast<bool>(file);
		}

		// --- The sounds ---------------------------------------------------------------------------

		// A combustion engine: a harmonic stack on an integer fundamental (so a 1 s loop is
		// seamless), formant humps, a lumpy firing order and breathy intake noise.
		Buffer BoostLoop()
		{
			Rng rng(91);
			const int length = Samples(2.0f);
			const int extra = Samples(0.25f);
			Buffer raw(static_cast<std::size_t>(length + extra));
			LowPass roar;
			roar.Set(900.0f);
			LowPass roar2;
			roar2.Set(260.0f);
			BandPass hiss;
			hiss.Set(3200.0f, 0.8f);
			float crackle = 0.0f;

			for (int i = 0; i < length + extra; ++i)
			{
				const float t = Time(i);
				const float n = rng.Noise();
				float s = roar.Run(n) * 1.2f + roar2.Run(n) * 1.8f + hiss.Run(n) * 0.35f;
				// Turbine whistle with a slow wobble (whole cycles per loop).
				s += 0.12f * std::sin(TwoPi * 2200.0f * t + 3.0f * std::sin(TwoPi * 2.0f * t));
				s += 0.07f * std::sin(TwoPi * 3300.0f * t);

				// Afterburner crackle: a few soft pops a second (single-sample spikes at tens a
				// second read as the loop stuttering).
				if (rng.Unit() < 0.00012f)
				{
					crackle = 1.0f;
				}

				crackle *= 0.9985f;
				s += crackle * rng.Noise() * 0.5f;

				raw[static_cast<std::size_t>(i)] = std::tanh(s * 1.4f);
			}

			Buffer out = MakeLoop(raw, length);
			Normalize(out, 0.75f);
			return out;
		}

		Buffer SkidLoop()
		{
			Rng rng(7);
			const int length = Samples(1.0f);
			const int extra = Samples(0.15f);
			Buffer raw(static_cast<std::size_t>(length + extra));
			BandPass band;
			band.Set(1900.0f, 4.0f);
			float freq[3] = { 1150.0f, 1720.0f, 2380.0f };
			float phase[3] = {};
			float jitter = 0.0f;

			for (int i = 0; i < length + extra; ++i)
			{
				jitter = jitter * 0.999f + rng.Noise() * 0.6f;
				float s = band.Run(rng.Noise()) * 0.8f;

				for (int k = 0; k < 3; ++k)
				{
					phase[k] += TwoPi * (freq[k] + jitter * (8.0f + 6.0f * static_cast<float>(k))) / static_cast<float>(Rate);
					s += std::sin(phase[k]) * (0.32f - 0.08f * static_cast<float>(k)) * (0.75f + 0.25f * std::sin(TwoPi * 13.0f * Time(i) + static_cast<float>(k)));
				}

				raw[static_cast<std::size_t>(i)] = std::tanh(s * 1.3f);
			}

			Buffer out = MakeLoop(raw, length);
			Normalize(out, 0.7f);
			return out;
		}

		Buffer ScrapeLoop()
		{
			Rng rng(23);
			const int length = Samples(1.0f);
			const int extra = Samples(0.12f);
			Buffer raw(static_cast<std::size_t>(length + extra));
			std::array<BandPass, 5> metal;
			const float partials[5] = { 870.0f, 1730.0f, 2650.0f, 4100.0f, 6300.0f };

			for (int k = 0; k < 5; ++k)
			{
				metal[static_cast<std::size_t>(k)].Set(partials[k], 14.0f);
			}

			LowPass rumble;
			rumble.Set(180.0f);
			float grit = 0.0f;

			for (int i = 0; i < length + extra; ++i)
			{
				grit = rng.Unit() < 0.01f ? rng.Range(0.4f, 1.0f) : grit * 0.995f;
				const float n = rng.Noise() * (0.3f + grit);
				float s = rumble.Run(rng.Noise()) * 2.0f;

				for (std::size_t k = 0; k < metal.size(); ++k)
				{
					s += metal[k].Run(n) * (1.6f - 0.25f * static_cast<float>(k));
				}

				raw[static_cast<std::size_t>(i)] = std::tanh(s * 1.5f);
			}

			Buffer out = MakeLoop(raw, length);
			Normalize(out, 0.7f);
			return out;
		}

		Buffer NoiseLoop(float seconds, float cutoff, float swellHz, std::uint32_t seed, bool drops)
		{
			Rng rng(seed);
			const int length = Samples(seconds);
			const int extra = Samples(0.3f);
			Buffer raw(static_cast<std::size_t>(length + extra));
			LowPass lp;
			lp.Set(cutoff);
			LowPass lp2;
			lp2.Set(cutoff * 0.4f);

			for (int i = 0; i < length + extra; ++i)
			{
				const float n = rng.Noise();
				float s = lp.Run(n) * 0.8f + lp2.Run(n) * 1.2f;
				s *= 0.75f + 0.25f * std::sin(TwoPi * swellHz * Time(i));

				if (drops)
				{
					s = (n - lp.Y) * 0.35f + s * 0.3f; // High, hissy rain.

					if (rng.Unit() < 0.004f)
					{
						s += rng.Noise() * 0.9f;
					}
				}

				raw[static_cast<std::size_t>(i)] = s;
			}

			Buffer out = MakeLoop(raw, length);
			Normalize(out, 0.6f);
			return out;
		}

		Buffer Crowd(float seconds, bool loop, std::uint32_t seed)
		{
			Rng rng(seed);
			const int length = Samples(seconds);
			const int extra = loop ? Samples(0.4f) : 0;
			const int total = length + extra;
			Buffer raw(static_cast<std::size_t>(total), 0.0f);

			// Voices: formant-filtered noise shouting in bursts.
			for (int v = 0; v < 28; ++v)
			{
				BandPass formant1;
				BandPass formant2;
				formant1.Set(rng.Range(450.0f, 900.0f), 5.0f);
				formant2.Set(rng.Range(1100.0f, 2600.0f), 6.0f);
				float level = 0.0f;
				float target = 0.0f;

				for (int i = 0; i < total; ++i)
				{
					if (rng.Unit() < 0.00012f)
					{
						target = rng.Range(0.3f, 1.0f);
					}

					if (rng.Unit() < 0.00009f)
					{
						target = 0.0f;
					}

					level += (target - level) * 0.0008f;
					const float n = rng.Noise();
					raw[static_cast<std::size_t>(i)] += (formant1.Run(n) + formant2.Run(n) * 0.7f) * level;
				}
			}

			// Applause: hands, not hiss. Each clap is a short knock of noise band-passed round
			// 1-2 kHz with a quick decay; raw white-noise clicks sounded like radio static.
			for (int i = 0; i < total; ++i)
			{
				if (rng.Unit() < 0.0035f)
				{
					const float amp = rng.Range(0.25f, 0.7f);
					const int len = Samples(0.045f);
					BandPass palm;
					palm.Set(rng.Range(900.0f, 2100.0f), 1.6f);

					for (int k = 0; k < len && i + k < total; ++k)
					{
						const float t = static_cast<float>(k) / static_cast<float>(Rate);
						raw[static_cast<std::size_t>(i + k)] += palm.Run(rng.Noise()) * amp * std::exp(-t / 0.009f) * 2.5f;
					}
				}
			}

			// Take the fizz off the top, like a crowd heard across a stadium.
			LowPass soft1;
			LowPass soft2;
			soft1.Set(3200.0f);
			soft2.Set(3200.0f);

			for (float& sample : raw)
			{
				sample = soft2.Run(soft1.Run(sample));
			}

			Buffer out = loop ? MakeLoop(raw, length) : raw;

			if (!loop)
			{
				for (int i = 0; i < length; ++i)
				{
					const float t = Time(i) / seconds;
					out[static_cast<std::size_t>(i)] *= std::min(1.0f, t * 6.0f) * std::min(1.0f, (1.0f - t) * 3.0f);
				}
			}

			Normalize(out, 0.7f);
			return out;
		}

		void AddThump(Buffer& b, float at, float from, float to, float decay, float amp)
		{
			float phase = 0.0f;
			const int start = Samples(at);
			const int len = Samples(decay * 6.0f);

			for (int i = 0; i < len && start + i < static_cast<int>(b.size()); ++i)
			{
				const float t = Time(i);
				const float f = to + (from - to) * std::exp(-t / (decay * 0.5f));
				phase += TwoPi * f / static_cast<float>(Rate);
				b[static_cast<std::size_t>(start + i)] += std::sin(phase) * amp * Env(t, 0.002f, decay);
			}
		}

		void AddNoiseBurst(Buffer& b, Rng& rng, float at, float cutoff, float decay, float amp)
		{
			LowPass lp;
			lp.Set(cutoff);
			const int start = Samples(at);
			const int len = Samples(decay * 6.0f);

			for (int i = 0; i < len && start + i < static_cast<int>(b.size()); ++i)
			{
				b[static_cast<std::size_t>(start + i)] += lp.Run(rng.Noise()) * amp * Env(Time(i), 0.001f, decay);
			}
		}

		void AddRing(Buffer& b, float at, float freq, float decay, float amp)
		{
			const int start = Samples(at);
			const int len = Samples(decay * 6.0f);

			for (int i = 0; i < len && start + i < static_cast<int>(b.size()); ++i)
			{
				const float t = Time(i);
				b[static_cast<std::size_t>(start + i)] += std::sin(TwoPi * freq * t) * amp * Env(t, 0.001f, decay);
			}
		}

		// Metal crunch: bursts of noise through resonant metal bands.
		void AddCrunch(Buffer& b, Rng& rng, float at, float seconds, float amp)
		{
			std::array<BandPass, 4> bands;

			for (auto& band : bands)
			{
				band.Set(rng.Range(600.0f, 3200.0f), rng.Range(3.0f, 9.0f));
			}

			const int start = Samples(at);
			const int len = Samples(seconds);
			float grit = 1.0f;

			for (int i = 0; i < len && start + i < static_cast<int>(b.size()); ++i)
			{
				grit = rng.Unit() < 0.004f ? rng.Range(0.5f, 1.3f) : grit * 0.9993f;
				const float n = rng.Noise() * grit;
				float s = 0.0f;

				for (auto& band : bands)
				{
					s += band.Run(n);
				}

				b[static_cast<std::size_t>(start + i)] += s * amp * Env(Time(i), 0.003f, seconds * 0.35f);
			}
		}

		Buffer Whoosh(float seconds, float from, float to, float peakAt, float q, std::uint32_t seed)
		{
			Rng rng(seed);
			Buffer b(static_cast<std::size_t>(Samples(seconds)), 0.0f);
			BandPass band;

			for (int i = 0; i < static_cast<int>(b.size()); ++i)
			{
				const float t = Time(i) / seconds;
				band.Set(from * std::pow(to / from, t), q);
				const float env = t < peakAt ? std::pow(t / peakAt, 2.0f) : std::exp(-(t - peakAt) * 6.0f);
				b[static_cast<std::size_t>(i)] = band.Run(rng.Noise()) * env;
			}

			Normalize(b, 0.85f);
			return b;
		}

		Buffer Takedown(bool revenge)
		{
			Rng rng(revenge ? 77u : 55u);
			const float hit = 0.42f;
			Buffer b(static_cast<std::size_t>(Samples(2.8f)), 0.0f);
			// A sucking reverse rush into the hit.
			BandPass band;

			for (int i = 0; i < Samples(hit); ++i)
			{
				const float t = Time(i) / hit;
				band.Set(300.0f * std::pow(12.0f, t), 1.2f);
				b[static_cast<std::size_t>(i)] += band.Run(rng.Noise()) * t * t * 1.6f;
			}

			AddNoiseBurst(b, rng, hit, 3000.0f, 0.12f, 2.4f);
			AddThump(b, hit, 150.0f, 32.0f, 0.5f, 2.6f);
			AddCrunch(b, rng, hit, 1.1f, 1.5f);

			const std::vector<float> glass = MakeBreakSound(BreakKind::Glass, 1, Rate);

			for (std::size_t i = static_cast<std::size_t>(Samples(hit)), k = 0; i < b.size() && k < glass.size(); ++i, ++k)
			{
				b[i] += glass[k] * 0.55f;
			}

			if (revenge)
			{
				// A distorted minor stab over the hit.
				const float notes[] = { 220.0f, 261.6f, 329.6f, 440.0f };

				for (float f : notes)
				{
					const int start = Samples(hit);

					for (int i = 0; i < Samples(1.4f) && start + i < static_cast<int>(b.size()); ++i)
					{
						const float t = Time(i);
						const float saw = 2.0f * (f * t - std::floor(f * t + 0.5f));
						b[static_cast<std::size_t>(start + i)] += saw * 0.22f * Env(t, 0.004f, 0.5f);
					}
				}
			}

			for (float& s : b)
			{
				s = std::tanh(s * 1.5f);
			}

			Reverb(b, 0.4f, 1.25f);
			Normalize(b, 0.97f);
			return b;
		}

		Buffer Tone(float seconds, std::vector<std::pair<float, float>> notes, float squareness, float decay)
		{
			Buffer b(static_cast<std::size_t>(Samples(seconds)), 0.0f);

			for (const auto& [at, freq] : notes)
			{
				const int start = Samples(at);

				for (int i = 0; start + i < static_cast<int>(b.size()); ++i)
				{
					const float t = Time(i);
					const float s = std::sin(TwoPi * freq * t);
					const float sq = s >= 0.0f ? 1.0f : -1.0f;
					b[static_cast<std::size_t>(start + i)] += (s * (1.0f - squareness) + sq * squareness * 0.5f) * Env(t, 0.003f, decay);
				}
			}

			LowPass lp;
			lp.Set(6000.0f);

			for (float& s : b)
			{
				s = lp.Run(s);
			}

			Normalize(b, 0.7f);
			return b;
		}

		// --- Engines: combustion pulses --------------------------------------------------------
		// Each firing is a click plus a few milliseconds of noise; the train of them rings the
		// exhaust's resonances and is driven into soft saturation. Per-cylinder level and
		// timing differences give the lumpy, alive note real engines have (additive
		// harmonics alone sound like a synth). `rpmCurve` maps time 0..1 to the firing rate.
		Buffer Combustion(float seconds, const std::function<float(float)>& firingAt, int cylinders, float pipe, float bark, float rasp, std::uint32_t seed,
			const std::function<float(float)>& gainAt = {})
		{
			Rng rng(seed);
			const int length = Samples(seconds);
			Buffer out(static_cast<std::size_t>(length), 0.0f);
			std::vector<float> cylinderGain(static_cast<std::size_t>(cylinders));

			for (float& g : cylinderGain)
			{
				g = 0.8f + 0.4f * rng.Unit();
			}

			BandPass body;
			body.Set(pipe, 1.4f);
			BandPass barkBand;
			barkBand.Set(pipe * 3.1f, 2.0f);
			BandPass raspBand;
			raspBand.Set(1800.0f, 0.9f);
			LowPass thump;
			thump.Set(pipe * 0.8f);
			LowPass top;
			top.Set(5200.0f);
			float phase = 0.0f;
			int cylinder = 0;
			float burst = 0.0f; // Noise envelope of the latest firing.
			float burstGain = 0.0f;
			float nextJitter = 0.0f;

			for (int i = 0; i < length; ++i)
			{
				const float t = Time(i) / seconds;
				const float rate = firingAt(t);
				phase += rate / static_cast<float>(Rate) * (1.0f + nextJitter);
				float e = 0.0f;

				if (phase >= 1.0f)
				{
					phase -= 1.0f;
					burstGain = cylinderGain[static_cast<std::size_t>(cylinder)] * (0.9f + 0.2f * rng.Unit());
					cylinder = (cylinder + 1) % cylinders;
					nextJitter = (rng.Unit() - 0.5f) * 0.06f;
					e += burstGain * 1.0f; // The click.
					burst = 1.0f;
				}

				e += rng.Noise() * burst * burstGain * 0.7f;
				burst *= std::exp(-1.0f / (0.0025f * static_cast<float>(Rate)));
				const float x = body.Run(e) * 1.0f + barkBand.Run(e) * bark + raspBand.Run(e) * rasp + thump.Run(e) * 2.5f;
				const float gain = gainAt ? gainAt(t) : 1.0f;
				out[static_cast<std::size_t>(i)] = std::tanh(top.Run(x) * 3.0f) * gain;
			}

			return out;
		}

		// A seamless one-second loop at a steady firing rate (pitched up and down in game).
		Buffer EngineLoop(float firing, int cylinders, float pipe, float bark, float rasp, std::uint32_t seed)
		{
			const Buffer raw = Combustion(1.1f, [firing](float) { return firing; }, cylinders, pipe, bark, rasp, seed);
			Buffer out = MakeLoop(raw, Samples(1.0f));
			Normalize(out, 0.8f);
			return out;
		}

		// Piston stamp: a press hitting home. A hard metal transient, a short punch that drops
		// in pitch, and a couple of inharmonic rings from the steel.
		void AddStamp(Buffer& b, Rng& rng, float at, float weight)
		{
			AddThump(b, at, 190.0f * (0.8f + 0.2f * weight), 48.0f, 0.03f + 0.02f * weight, 1.1f * weight);
			const int start = Samples(at);
			BandPass click;
			click.Set(3400.0f, 1.6f);

			for (int i = 0; i < Samples(0.03f) && start + i < static_cast<int>(b.size()); ++i)
			{
				const float t = Time(i);
				b[static_cast<std::size_t>(start + i)] += click.Run(rng.Noise()) * 1.6f * weight * Env(t, 0.0005f, 0.005f);
			}

			const float partials[] = { 1180.0f, 2870.0f, 4630.0f };
			const float levels[] = { 0.22f, 0.14f, 0.08f };

			for (int k = 0; k < 3; ++k)
			{
				for (int i = 0; i < Samples(0.25f) && start + i < static_cast<int>(b.size()); ++i)
				{
					const float t = Time(i);
					b[static_cast<std::size_t>(start + i)] += std::sin(TwoPi * partials[k] * t) * levels[k] * weight * Env(t, 0.0008f, 0.045f);
				}
			}
		}

		// A rev with a gear change: a tonal engine voice (the firing note and its harmonics,
		// with a V8-style lope at half the firing rate) whose filter opens as the revs climb.
		// `points` maps time 0..1 to the firing rate in Hz; `shift` (0..1, negative: none)
		// puts a clutch dip and a gearbox clunk there; `stamp` (0..1) starts it with a stamp.
		Buffer Rev(float seconds, std::vector<std::pair<float, float>> points, float shift, std::uint32_t seed, float stamp = 0.0f)
		{
			const auto curve = [points](float t)
			{
				for (std::size_t k = 1; k < points.size(); ++k)
				{
					if (t <= points[k].first)
					{
						const float u = (t - points[k - 1].first) / std::max(points[k].first - points[k - 1].first, 1e-4f);
						const float s = u * u * (3.0f - 2.0f * u);
						return points[k - 1].second + (points[k].second - points[k - 1].second) * s;
					}
				}

				return points.back().second;
			};
			Rng rng(seed);
			const int length = Samples(seconds);
			Buffer b(static_cast<std::size_t>(length), 0.0f);
			float phase = 0.0f;
			float lope = 0.0f;
			LowPass tone;
			LowPass tone2;
			LowPass breath;
			breath.Set(900.0f);
			float lo = 1e9f;
			float hi = 0.0f;

			for (const auto& point : points)
			{
				lo = std::min(lo, point.second);
				hi = std::max(hi, point.second);
			}

			for (int i = 0; i < length; ++i)
			{
				const float t = Time(i) / seconds;
				const float f = curve(t);
				const float load = std::clamp((f - lo) / std::max(hi - lo, 1.0f), 0.0f, 1.0f);
				phase += f / static_cast<float>(Rate);
				phase -= std::floor(phase);
				lope += f * 0.5f / static_cast<float>(Rate);
				lope -= std::floor(lope);
				float x = 0.0f;

				for (int k = 1; k <= 10; ++k)
				{
					const float amp = (k == 2 ? 0.75f : (k == 3 ? 0.55f : 1.0f)) / static_cast<float>(k);
					x += std::sin(TwoPi * phase * static_cast<float>(k)) * amp;
				}

				x += std::sin(TwoPi * lope) * 0.45f;		 // The lope.
				x *= 0.75f + 0.25f * std::sin(TwoPi * lope); // Uneven firing.
				x += breath.Run(rng.Noise()) * (0.08f + 0.12f * load); // Intake rush.
				// The exhaust opens up with the revs.
				const float cutoff = 500.0f + 3200.0f * load;
				tone.Set(cutoff);
				tone2.Set(cutoff);
				x = tone2.Run(tone.Run(x));
				const float attack = std::min(1.0f, Time(i) / 0.012f);
				const float release = std::min(1.0f, (seconds - Time(i)) / 0.09f);
				b[static_cast<std::size_t>(i)] = std::tanh(x * (1.3f + 0.9f * load)) * attack * release;
			}

			if (shift >= 0.0f)
			{
				// The gearbox: the clutch dips the note, then a metallic clunk.
				const int at = Samples(shift * seconds);
				const int dip = Samples(0.06f);

				for (int i = 0; i < dip && at + i < static_cast<int>(b.size()); ++i)
				{
					b[static_cast<std::size_t>(at + i)] *= 0.2f + 0.8f * static_cast<float>(i) / static_cast<float>(dip);
				}

				AddStamp(b, rng, shift * seconds, 0.55f);
			}

			if (stamp > 0.0f)
			{
				AddStamp(b, rng, 0.0f, stamp);
			}

			Normalize(b, 0.8f);
			return b;
		}

		Buffer Horn()
		{
			Buffer b(static_cast<std::size_t>(Samples(0.9f)), 0.0f);
			LowPass lp;
			lp.Set(2200.0f);

			for (int i = 0; i < static_cast<int>(b.size()); ++i)
			{
				const float t = Time(i);
				const float bend = 1.0f - 0.1f * std::clamp((t - 0.3f) / 0.5f, 0.0f, 1.0f); // Doppler as it passes.
				const float a = std::sin(TwoPi * 349.0f * bend * t) >= 0.0f ? 1.0f : -1.0f;
				const float c = std::sin(TwoPi * 440.0f * bend * t) >= 0.0f ? 1.0f : -1.0f;
				b[static_cast<std::size_t>(i)] = lp.Run((a + c) * 0.5f) * std::min(1.0f, t * 30.0f) * std::min(1.0f, (0.9f - t) * 8.0f);
			}

			Normalize(b, 0.6f);
			return b;
		}

		Buffer Firework(std::uint32_t seed)
		{
			Rng rng(seed);
			Buffer b(static_cast<std::size_t>(Samples(2.6f)), 0.0f);
			float phase = 0.0f;

			for (int i = 0; i < Samples(0.7f); ++i)
			{
				const float t = Time(i) / 0.7f;
				phase += TwoPi * (700.0f + 1900.0f * t) / static_cast<float>(Rate);
				b[static_cast<std::size_t>(i)] += (std::sin(phase) * 0.25f + rng.Noise() * 0.08f) * t;
			}

			AddNoiseBurst(b, rng, 0.72f, 1800.0f, 0.25f, 2.0f);
			AddThump(b, 0.72f, 90.0f, 40.0f, 0.4f, 1.6f);

			for (int k = 0; k < 140; ++k)
			{
				AddNoiseBurst(b, rng, rng.Range(0.85f, 2.3f), rng.Range(3000.0f, 9000.0f), rng.Range(0.002f, 0.008f), rng.Range(0.2f, 0.7f));
			}

			Reverb(b, 0.35f, 1.3f);
			Normalize(b, 0.85f);
			return b;
		}

		Buffer Splash()
		{
			Rng rng(211);
			Buffer b(static_cast<std::size_t>(Samples(2.2f)), 0.0f);
			AddThump(b, 0.0f, 95.0f, 34.0f, 0.2f, 1.3f);
			AddNoiseBurst(b, rng, 0.0f, 2600.0f, 0.22f, 2.0f);

			for (int k = 0; k < 260; ++k)
			{
				const float at = 0.15f + 1.7f * rng.Unit() * rng.Unit();
				AddRing(b, at, rng.Range(500.0f, 2200.0f), rng.Range(0.006f, 0.02f), 0.16f * (1.0f - at / 2.2f));
				AddNoiseBurst(b, rng, at, rng.Range(2000.0f, 6000.0f), rng.Range(0.01f, 0.04f), 0.35f * (1.0f - at / 2.2f));
			}

			Reverb(b, 0.2f, 0.9f);
			Normalize(b, 0.85f);
			return b;
		}

		Buffer Roar()
		{
			Rng rng(223);
			constexpr float Seconds = 2.8f;
			Buffer b(static_cast<std::size_t>(Samples(Seconds)), 0.0f);
			BandPass throat;
			BandPass mouth;
			LowPass deep;
			deep.Set(170.0f);
			float phase = 0.0f;

			for (std::size_t i = 0; i < b.size(); ++i)
			{
				const float t = Time(static_cast<int>(i)) / Seconds;
				const float swell = std::sin(3.14159f * std::pow(t, 0.55f));
				const float pitch = 46.0f + 34.0f * swell + 4.0f * std::sin(t * 60.0f);
				phase += pitch / static_cast<float>(Rate);
				phase -= std::floor(phase);
				const float n = rng.Noise();
				const float cord = (phase * 2.0f - 1.0f) * (0.7f + 0.5f * n);
				throat.Set(260.0f + 260.0f * swell, 2.2f);
				mouth.Set(700.0f + 700.0f * swell, 3.0f);
				b[i] = std::tanh((throat.Run(cord) * 1.7f + mouth.Run(cord) * 0.9f + deep.Run(cord) * 2.0f) * 2.4f) * swell;
			}

			Reverb(b, 0.4f, 1.6f);
			Normalize(b, 0.9f);
			return b;
		}

		// Noise through a low pass that opens and closes, with knocks in it.
		Buffer Rolling(float seconds, float low, float high, float peak, int knocks, std::uint32_t seed)
		{
			Rng rng(seed);
			Buffer b(static_cast<std::size_t>(Samples(seconds)), 0.0f);
			LowPass a;
			LowPass c;

			for (std::size_t i = 0; i < b.size(); ++i)
			{
				const float t = Time(static_cast<int>(i)) / seconds;
				const float swell = t < peak ? std::pow(t / peak, 1.5f) : std::pow(1.0f - (t - peak) / (1.0f - peak), 1.6f);
				a.Set(low + (high - low) * swell);
				c.Set(90.0f);
				const float n = rng.Noise();
				b[i] = (a.Run(n) + c.Run(n) * 3.0f) * swell;
			}

			for (int k = 0; k < knocks; ++k)
			{
				AddThump(b, rng.Range(0.1f, seconds * 0.85f), rng.Range(70.0f, 130.0f), 36.0f, rng.Range(0.05f, 0.14f), rng.Range(0.2f, 0.6f));
			}

			for (float& s : b)
			{
				s = std::tanh(s * 1.6f);
			}

			Normalize(b, 0.9f);
			return b;
		}

		Buffer TrainHorn()
		{
			Buffer b(static_cast<std::size_t>(Samples(2.4f)), 0.0f);
			const float notes[] = { 311.1f, 370.0f, 415.3f, 554.4f };

			for (const auto& [from, to] : { std::pair{ 0.0f, 0.55f }, std::pair{ 0.7f, 2.1f } })
			{
				for (const float f : notes)
				{
					float phase = 0.0f;

					for (int i = Samples(from); i < Samples(to + 0.2f); ++i)
					{
						const float t = Time(i);
						const float env = std::min(1.0f, (t - from) * 18.0f) * std::clamp((to + 0.2f - t) / 0.2f, 0.0f, 1.0f);
						phase += f * (1.0f + 0.002f * std::sin(t * 31.0f)) / static_cast<float>(Rate);
						const float x = std::sin(TwoPi * phase);
						b[static_cast<std::size_t>(i)] += std::tanh(x * 2.2f + 0.5f * std::sin(TwoPi * phase * 3.0f)) * env * 0.25f;
					}
				}
			}

			Reverb(b, 0.4f, 1.8f);
			Normalize(b, 0.8f);
			return b;
		}

		Buffer SlowIn()
		{
			Rng rng(31);
			Buffer b(static_cast<std::size_t>(Samples(1.2f)), 0.0f);
			float phase = 0.0f;
			LowPass lp;
			lp.Set(400.0f);

			for (int i = 0; i < static_cast<int>(b.size()); ++i)
			{
				const float t = Time(i) / 1.2f;
				phase += TwoPi * (180.0f * std::pow(0.2f, t)) / static_cast<float>(Rate);
				b[static_cast<std::size_t>(i)] = (std::sin(phase) * 0.8f + lp.Run(rng.Noise()) * 1.5f) * std::min(1.0f, t * 12.0f) * (1.0f - t);
			}

			Reverb(b, 0.4f, 1.4f);
			Normalize(b, 0.8f);
			return b;
		}

	} // namespace

	std::filesystem::path EnsureRaceSounds()
	{
		std::error_code error;
		std::filesystem::path folder = std::filesystem::temp_directory_path(error);

		if (error)
		{
			return {};
		}

		folder /= "SwimEngine";
		folder /= "TakedownRushAudio";
		folder /= CacheVersion;
		std::filesystem::create_directories(folder, error);

		if (error)
		{
			return {};
		}

		const auto make = [&](const char* name, const std::function<Buffer()>& build)
		{
			const auto path = folder / name;

			if (!std::filesystem::exists(path, error))
			{
				WriteWav(path, build());
			}
		};

		make(RaceSound::EngineLow, [] { return EngineLoop(42.0f, 4, 120.0f, 0.35f, 0.08f, 3u); });
		make(RaceSound::EngineHigh, [] { return EngineLoop(96.0f, 4, 210.0f, 0.7f, 0.3f, 5u); });
		make(RaceSound::EngineCpu, [] { return EngineLoop(60.0f, 4, 160.0f, 0.5f, 0.2f, 9u); });
		make(RaceSound::Boost, [] { return BoostLoop(); });
		make(RaceSound::Skid, [] { return SkidLoop(); });
		make(RaceSound::Scrape, [] { return ScrapeLoop(); });
		make(RaceSound::Wind, [] { return NoiseLoop(3.0f, 500.0f, 1.0f / 3.0f, 41u, false); });
		make(RaceSound::Rain, [] { return NoiseLoop(3.0f, 2500.0f, 1.0f / 3.0f, 43u, true); });
		make(RaceSound::Crowd, [] { return Crowd(4.0f, true, 61u); });
		make(RaceSound::Cheer, [] { return Crowd(3.5f, false, 67u); });
		make(RaceSound::BoostStart, [] { return Whoosh(0.7f, 250.0f, 3500.0f, 0.25f, 1.3f, 71u); });
		make(RaceSound::Crash1, [] { return MakeBreakSound(BreakKind::CarCrash, 0, Rate); });
		make(RaceSound::Crash2, [] { return MakeBreakSound(BreakKind::CarCrash, 1, Rate); });
		make(RaceSound::Crash3, [] { return MakeBreakSound(BreakKind::CarCrash, 2, Rate); });
		make(RaceSound::Hit, [] { return MakeBreakSound(BreakKind::CarHit, 0, Rate); });
		make(RaceSound::Thud,
			[]
			{
				Rng rng(505u);
				Buffer b(static_cast<std::size_t>(Samples(0.35f)), 0.0f);
				AddThump(b, 0.0f, 95.0f, 50.0f, 0.07f, 1.5f);
				AddNoiseBurst(b, rng, 0.0f, 700.0f, 0.04f, 0.8f);
				Normalize(b, 0.8f);
				return b;
			});
		make(RaceSound::Glass, [] { return MakeBreakSound(BreakKind::Glass, 0, Rate); });
		make(RaceSound::Takedown, [] { return Takedown(false); });
		make(RaceSound::Revenge, [] { return Takedown(true); });
		make(RaceSound::NearMiss, [] { return Whoosh(0.55f, 2600.0f, 500.0f, 0.35f, 2.0f, 707u); });
		make(RaceSound::Horn, [] { return Horn(); });
		make(RaceSound::Beep, [] { return Tone(0.35f, { { 0.0f, 880.0f } }, 0.5f, 0.12f); });
		make(RaceSound::Go, [] { return Rev(1.3f, { { 0.0f, 32.0f }, { 0.3f, 120.0f }, { 0.42f, 132.0f }, { 0.5f, 84.0f }, { 0.8f, 128.0f }, { 1.0f, 70.0f } }, 0.46f, 811u, 1.0f); });
		make(RaceSound::Select, [] { return Rev(0.6f, { { 0.0f, 34.0f }, { 0.35f, 105.0f }, { 0.5f, 110.0f }, { 1.0f, 46.0f } }, -1.0f, 812u, 0.9f); });
		make(RaceSound::Move, [] { return Rev(0.2f, { { 0.0f, 32.0f }, { 0.3f, 52.0f }, { 1.0f, 34.0f } }, -1.0f, 813u, 0.75f); });
		make(RaceSound::Back, [] { return Rev(0.45f, { { 0.0f, 80.0f }, { 0.25f, 60.0f }, { 1.0f, 30.0f } }, 0.2f, 814u, 0.6f); });
		make(RaceSound::Firework, [] { return Firework(808u); });
		make(RaceSound::Lap, [] { return Tone(0.7f, { { 0.0f, 988.0f }, { 0.12f, 1319.0f } }, 0.3f, 0.2f); });
		make(RaceSound::Eliminated, [] { return Tone(1.0f, { { 0.0f, 330.0f }, { 0.2f, 247.0f }, { 0.4f, 185.0f } }, 0.9f, 0.25f); });
		make(RaceSound::Landing, [] { return MakeBreakSound(BreakKind::Landing, 0, Rate); });
		make(RaceSound::Splash, [] { return Splash(); });
		make(RaceSound::Roar, [] { return Roar(); });
		make(RaceSound::Rumble, [] { return Rolling(4.5f, 90.0f, 620.0f, 0.55f, 26, 227u); });
		make(RaceSound::Jet, [] { return Rolling(3.6f, 220.0f, 5200.0f, 0.5f, 0, 229u); });
		make(RaceSound::TrainHorn, [] { return TrainHorn(); });

		for (std::size_t kind = 0; kind < std::size(RaceSound::Breaks); ++kind)
		{
			for (int take = 0; take < BreakTakes; ++take)
			{
				make(RaceSound::Breaks[kind][take], [&] { return MakeBreakSound(static_cast<BreakKind>(kind), take, Rate); });
			}
		}

		make(RaceSound::SlowIn, [] { return SlowIn(); });
		make(RaceSound::Road, [] { return NoiseLoop(2.5f, 260.0f, 1.0f / 2.5f, 47u, false); });
		make(RaceSound::Ambience, [] { return NoiseLoop(6.0f, 700.0f, 1.0f / 6.0f, 53u, false); });
		make(RaceSound::PassBy, [] { return Whoosh(0.75f, 500.0f, 1700.0f, 0.45f, 1.1f, 59u); });
		make(RaceSound::BoostFull, [] { return Tone(0.6f, { { 0.0f, 784.0f }, { 0.07f, 988.0f }, { 0.14f, 1175.0f }, { 0.21f, 1568.0f } }, 0.2f, 0.15f); });
		return folder;
	}

} // namespace Game::Racing

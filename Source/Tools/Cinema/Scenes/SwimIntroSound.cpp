#include "Tools/Cinema/Scenes/SwimIntro.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

// The film's sound, all of it synthesised: no recordings. Layers, each drawn into a dry mix and a
// reverb send: the hall's air, the wave coming, its weight on concrete and steel, the water itself
// (a smooth roar under thousands of ringing bubbles), the tubes' ballasts, and a synthesiser pad with a
// soft pulse over it that swells as the whole sign comes on.
namespace Cinema::SwimIntro
{

	namespace
	{

		constexpr double Rate = 48000.0;
		constexpr double Tau = 6.283185307179586;

		class Random
		{

		  public:
			explicit Random(std::uint32_t seed) : state(seed * 2654435761u + 1u) {}

			float Next()
			{
				state ^= state << 13;
				state ^= state >> 17;
				state ^= state << 5;
				return float(state) * 2.3283064e-10f;
			}

			float Signed() { return Next() * 2.0f - 1.0f; }

		  private:
			std::uint32_t state;
		};

		// Two-pole state variable filter.
		struct Filter
		{
			float Low = 0.0f;
			float Band = 0.0f;
			float High = 0.0f;

			void Run(float in, float frequency, float damping)
			{
				const float g = std::tan(3.14159265f * std::min(frequency, 20000.0f) / float(Rate));
				const float a = 1.0f / (1.0f + g * (g + damping));
				const float v3 = in - ic2;
				const float v1 = a * (ic1 + g * v3);
				const float v2 = ic2 + g * v1;
				ic1 = 2.0f * v1 - ic1;
				ic2 = 2.0f * v2 - ic2;
				Low = v2;
				Band = v1;
				High = in - damping * v1 - v2;
			}

		  private:
			float ic1 = 0.0f;
			float ic2 = 0.0f;
		};

		float Ramp(double from, double to, double t)
		{
			const auto x = static_cast<float>(std::clamp((t - from) / (to - from), 0.0, 1.0));
			return x * x * (3.0f - 2.0f * x);
		}

		class Mix
		{

		  public:
			explicit Mix(double seconds) : dry(static_cast<std::size_t>(seconds * Rate) * 2), wet(dry.size()) {}

			std::size_t Frames() const { return dry.size() / 2; }

			void Add(std::size_t frame, float value, float pan, float send)
			{
				if (frame >= Frames())
				{
					return;
				}

				const float angle = (std::clamp(pan, -1.0f, 1.0f) + 1.0f) * 0.7853982f;
				const float l = value * std::cos(angle);
				const float r = value * std::sin(angle);
				dry[frame * 2] += l;
				dry[frame * 2 + 1] += r;
				wet[frame * 2] += l * send;
				wet[frame * 2 + 1] += r * send;
			}

			// A big concrete hall: eight delay lines feeding each other, darker each time round.
			std::vector<float> Finish()
			{
				constexpr std::array<int, 8> lengths{ 1933, 2389, 2843, 3271, 3677, 4159, 4733, 5347 };
				std::array<std::vector<float>, 8> lines;
				std::array<float, 8> dull{};

				for (std::size_t i = 0; i < lines.size(); ++i)
				{
					lines[i].assign(static_cast<std::size_t>(lengths[i]), 0.0f);
				}

				std::vector<float> out(dry.size());

				for (std::size_t frame = 0; frame < Frames(); ++frame)
				{
					std::array<float, 8> read{};
					float sum = 0.0f;

					for (std::size_t i = 0; i < lines.size(); ++i)
					{
						read[i] = lines[i][frame % lines[i].size()];
						dull[i] += (read[i] - dull[i]) * 0.42f;
						sum += dull[i];
					}

					for (std::size_t i = 0; i < lines.size(); ++i)
					{
						const float gain = std::pow(0.001f, float(lengths[i]) / float(Rate) / 2.6f);
						const float in = wet[frame * 2 + (i & 1u)];
						lines[i][frame % lines[i].size()] = in * 0.5f + (dull[i] - sum * 0.25f) * gain;
					}

					for (int c = 0; c < 2; ++c)
					{
						const float hall = c ? read[1] - read[3] + read[5] - read[7] : read[0] - read[2] + read[4] - read[6];
						out[frame * 2 + c] = dry[frame * 2 + c] + hall * 0.42f;
					}
				}

				// Remove what is below hearing, round the peaks off, and bring it to just under full scale.
				std::array<float, 2> drift{};
				float peak = 1e-6f;

				for (std::size_t i = 0; i < out.size(); ++i)
				{
					auto& d = drift[i & 1u];
					d += (out[i] - d) * 0.0052f;
					out[i] = std::tanh((out[i] - d) * 0.9f);
					peak = std::max(peak, std::abs(out[i]));
				}

				for (std::size_t i = 0; i < out.size(); ++i)
				{
					const double t = double(i / 2) / Rate;
					out[i] *= 0.54f / peak * Ramp(0.0, 0.05, t) * (1.0f - Ramp(Length - 0.55, Length - 0.01, t));
				}

				return out;
			}

		  private:
			std::vector<float> dry;
			std::vector<float> wet;
		};

		// A bubble or a drop landing: a short ring that rises as it closes.
		void Bubble(Mix& mix, double at, float frequency, float decay, float rise, float gain, float pan, float send)
		{
			const auto start = static_cast<std::size_t>(std::max(at, 0.0) * Rate);
			const auto count = static_cast<std::size_t>(decay * 7.0f * Rate);
			const float attack = std::max(24.0f, 0.4f * float(Rate) / frequency); // Never a click.
			double phase = 0.0;

			for (std::size_t i = 0; i < count; ++i)
			{
				const float t = float(i) / float(Rate);
				const float envelope = std::exp(-t / decay) * std::min(1.0f, float(i) / attack);
				phase += Tau * frequency * (1.0 + rise * t / decay * 0.1) / Rate;
				mix.Add(start + i, static_cast<float>(std::sin(phase)) * envelope * gain, pan, send);
			}
		}

		// Something hard being struck: a handful of partials that do not agree.
		void Clang(Mix& mix, double at, float base, float ring, float gain, float pan, std::uint32_t seed)
		{
			Random random(seed);
			constexpr std::array<float, 11> partials{ 1.0f, 1.47f, 2.09f, 2.56f, 3.39f, 4.08f, 5.21f, 6.17f, 7.83f, 9.62f, 12.4f };
			const auto start = static_cast<std::size_t>(at * Rate);

			for (std::size_t p = 0; p < partials.size(); ++p)
			{
				const float frequency = base * partials[p] * (1.0f + 0.02f * random.Signed());
				const float decay = ring / (1.0f + 0.45f * float(p));
				const float level = gain * (0.5f + 0.5f * random.Next()) / (1.0f + 0.35f * float(p));
				const double turn = random.Next() * Tau;
				const auto count = static_cast<std::size_t>(decay * 6.0f * Rate);

				for (std::size_t i = 0; i < count; ++i)
				{
					const double t = double(i) / Rate;
					mix.Add(start + i, static_cast<float>(std::sin(Tau * frequency * t + turn) * std::exp(-t / decay)) * level, pan, 0.5f);
				}
			}
		}

		// Weight without a kick: low noise that swells and lets go.
		void Thump(Mix& mix, double at, float frequency, float attack, float decay, float gain, std::uint32_t seed)
		{
			Random random(seed);
			Filter first;
			Filter second;
			const auto start = static_cast<std::size_t>(at * Rate);
			const auto count = static_cast<std::size_t>((attack + decay * 6.0f) * Rate);

			for (std::size_t i = 0; i < count; ++i)
			{
				const float t = float(i) / float(Rate);
				first.Run(random.Signed(), frequency, 1.2f);
				second.Run(first.Low, frequency * 1.3f, 1.4f);
				const float envelope = Ramp(0.0, attack, t) * std::exp(-std::max(t - attack, 0.0f) / decay);
				mix.Add(start + i, second.Low * envelope * gain, 0.0f, 0.3f);
			}
		}

		void Hall(Mix& mix)
		{
			Random random(5);
			Filter left;
			Filter right;
			float brownL = 0.0f;
			float brownR = 0.0f;

			for (std::size_t i = 0; i < mix.Frames(); ++i)
			{
				const double t = double(i) / Rate;
				brownL = brownL * 0.998f + random.Signed() * 0.06f;
				brownR = brownR * 0.998f + random.Signed() * 0.06f;
				const float swell = 0.30f + 0.70f * Ramp(0.0, WaveHits - 0.15, t) * (1.0f - 0.75f * Ramp(WaveHits, WaveHits + 2.6, t));
				left.Run(brownL, 130.0f, 0.8f);
				right.Run(brownR, 130.0f, 0.8f);
				const float drone = static_cast<float>(std::sin(Tau * 36.7 * t) + 0.6 * std::sin(Tau * 55.0 * t + 1.0) + 0.35 * std::sin(Tau * 73.6 * t)) *
									(0.7f + 0.3f * static_cast<float>(std::sin(Tau * 0.41 * t)));
				mix.Add(i, left.Low * 0.026f * swell, -0.8f, 0.15f);
				mix.Add(i, right.Low * 0.026f * swell, 0.8f, 0.15f);
				mix.Add(i, drone * 0.005f * swell, 0.0f, 0.1f);
			}
		}

		// What the water is doing, each part with its own colour. They come and go slowly: a noise that
		// swells or dies in a few hundredths of a second is a whip, not a wave.
		struct Flow
		{
			float Coming = 0.0f; // The wave, still far: a dark rumble.
			float Crash = 0.0f;	 // Broken water, everything at once.
			float Foam = 0.0f;	 // The seethe after it.
			float Runoff = 0.0f; // Sheets, then trickles, down the wall.
		};

		Flow FlowAt(double t)
		{
			Flow flow;
			flow.Coming = std::pow(Ramp(0.0, WaveHits + 0.1, t), 1.6f) * (1.0f - Ramp(WaveHits, WaveHits + 1.0, t));
			flow.Crash = Ramp(WaveHits - 0.45, WaveHits + 0.22, t) * static_cast<float>(std::exp(-std::max(t - WaveHits - 0.25, 0.0) / 0.85));
			flow.Foam = Ramp(WaveHits - 0.1, WaveHits + 1.0, t) * static_cast<float>(std::exp(-std::max(t - WaveHits - 0.9, 0.0) / 0.95));
			flow.Runoff = Ramp(1.7, 2.9, t) * (1.0f - 0.80f * Ramp(3.4, 5.8, t)) * (1.0f - 0.6f * Ramp(6.0, 8.0, t));
			return flow;
		}

		// The body of the wave: a deep, steady roar that falls away towards the treble, as surf does. It
		// only breathes; what makes it wet are the bubbles over it.
		void Roar(Mix& mix)
		{
			constexpr int Bands = 34;
			constexpr std::size_t Step = 64;

			for (int side = 0; side < 2; ++side)
			{
				for (int b = 0; b < Bands; ++b)
				{
					const float frequency = 90.0f * std::pow(11000.0f / 90.0f, float(b) / float(Bands - 1));
					const float octave = std::log2(frequency);
					Random random(1000u + static_cast<std::uint32_t>(b + side * Bands));
					Filter one;
					Filter two;
					const float width = 0.30f;
					const float unit = 1.0f / std::sqrt(frequency * width * 3.0f / float(Rate));
					const double breath = 0.35 + 0.9 * random.Next();
					const double turn = random.Next() * Tau;
					float gain = 0.0f;
					float target = 0.0f;

					for (std::size_t i = 0; i < mix.Frames(); ++i)
					{
						const double t = double(i) / Rate;

						if (i % Step == 0)
						{
							const Flow flow = FlowAt(t);
							// Decibels an octave, either side of where each part is loudest.
							const auto shape = [&](float low, float below, float high, float above)
							{
								const float under = std::max(std::log2(low) - octave, 0.0f) * below;
								const float over = std::max(octave - std::log2(high), 0.0f) * above;
								return std::pow(10.0f, -(under + over) / 20.0f);
							};
							const float total = 0.30f * flow.Coming * shape(190.0f, 7.0f, 420.0f, 6.0f) + 0.40f * flow.Crash * shape(300.0f, 6.0f, 900.0f, 4.0f) +
												0.13f * flow.Foam * shape(520.0f, 6.0f, 1500.0f, 4.0f) + 0.035f * flow.Runoff * shape(500.0f, 6.0f, 1300.0f, 5.0f);
							target = total * unit * (1.0f + 0.16f * static_cast<float>(std::sin(Tau * breath * t + turn)));
						}

						gain += (target - gain) * 0.004f;
						one.Run(random.Signed(), frequency, width);
						two.Run(one.Band * width, frequency, width);
						mix.Add(i, two.Band * width * gain * 0.062f, side ? 0.85f : -0.85f, 0.18f);
					}
				}
			}
		}

		// Air caught in water: a bubble rings at the pitch its size gives (Minnaert) and dies by its own
		// damping, the big ones low and slow; one near the surface rises in pitch as it closes. Metres.
		void Pop(Mix& mix, double at, float radius, float gain, float rise, float pan, float send)
		{
			const float damping = 0.13f / radius + 0.0072f * std::pow(radius, -1.5f);
			Bubble(mix, at, 3.0f / radius, 1.0f / damping, rise, gain * std::pow(radius / 0.004f, 0.75f), pan, send);
		}

		// A wave is a cloud of them. Three clouds: the gulps that give it depth, the splash, and the fizz.
		void Bubbles(Mix& mix)
		{
			struct Cloud
			{
				float Small, Large; // Radius.
				float Rate;			// A second, at full strength.
				float Gain;
				float Crash, Foam, Runoff, Coming;
			};

			constexpr std::array<Cloud, 3> clouds{ {
				{ 0.0050f, 0.0170f, 260.0f, 0.026f, 1.0f, 0.35f, 0.04f, 0.12f },
				{ 0.0014f, 0.0050f, 1700.0f, 0.040f, 1.0f, 0.55f, 0.12f, 0.03f },
				{ 0.0004f, 0.0014f, 4800.0f, 0.150f, 0.8f, 0.85f, 0.08f, 0.01f },
			} };
			std::uint32_t seed = 77;

			for (const Cloud& cloud : clouds)
			{
				Random random(seed++);

				for (double t = 0.05; t < Length - 0.4;)
				{
					const Flow flow = FlowAt(t);
					const float strength = cloud.Crash * flow.Crash + cloud.Foam * flow.Foam + cloud.Runoff * flow.Runoff + cloud.Coming * flow.Coming;
					// Fewer as it dies away, and each one softer.
					t += -std::log(std::max(random.Next(), 1e-6f)) / (cloud.Rate * std::max(strength, 0.004f));
					const float radius = cloud.Small * std::pow(cloud.Large / cloud.Small, random.Next());
					const float loud = (0.12f + 0.88f * std::pow(random.Next(), 2.5f)) * std::pow(std::min(strength, 1.0f), 0.35f);
					Pop(mix, t, radius, cloud.Gain * loud, random.Next() > 0.6f ? 1.2f * random.Next() : 0.1f, random.Signed() * 0.95f, 0.22f);
				}
			}
		}

		// Water thrown up and falling back: a gulp, then a shower of drops that thins out. Each has a
		// place in the room, and takes a third of a second or more.
		void Splashes(Mix& mix)
		{
			Random random(411);

			for (int k = 0; k < 30; ++k)
			{
				const bool hit = k < 15;
				const double at = hit ? WaveHits - 0.12 + 1.15 * random.Next() : 2.3 + 2.4 * random.Next();
				const float size = hit ? 0.6f + 0.4f * random.Next() : (0.40f + 0.4f * random.Next()) * (1.2f - 0.3f * float(at - 2.3));
				const float pan = random.Signed() * 0.85f;
				const float spread = 0.16f + 0.22f * random.Next();
				const int drops = static_cast<int>((hit ? 200.0f : 90.0f) * size);

				for (int i = 0; i < drops; ++i)
				{
					// Most of them early, the last ones long after; big first, small later.
					const float late = -std::log(std::max(random.Next() * random.Next(), 1e-5f)) * 0.5f;
					const float radius = 0.0008f + 0.0085f * std::pow(random.Next(), 2.4f) * std::exp(-late * 0.7f);
					Pop(mix, at + spread * late, radius, 0.042f * size * (0.2f + 0.8f * random.Next()), random.Next() > 0.5f ? 1.5f * random.Next() : 0.2f, pan + 0.25f * random.Signed(), 0.32f);
				}
			}
		}

		// Trickles off the ledges: one bubble after another out of the same mouth, its pitch wandering.
		// They go on under the sign, slower and slower, down to single drips in the hall.
		void Trickles(Mix& mix)
		{
			for (int k = 0; k < 6; ++k)
			{
				Random random(640u + static_cast<std::uint32_t>(k));
				const float pan = -0.9f + 0.36f * float(k);
				const float home = std::log(0.0016f + 0.0005f * float(k % 4));
				float place = home;

				for (double t = 1.9 + 0.22 * k; t < Length - 0.5;)
				{
					const float flow = FlowAt(t).Runoff;
					t += (0.25f - std::log(std::max(random.Next(), 1e-6f))) / (4.0f + 46.0f * flow);
					place += (home - place) * 0.12f + 0.16f * random.Signed();
					Pop(mix, t, std::exp(place), (0.020f + 0.030f * flow) * (0.25f + 0.75f * random.Next()), 0.3f + 1.6f * random.Next(), pan + 0.08f * random.Signed(), 0.35f);
				}
			}
		}

		void Impact(Mix& mix)
		{
			Thump(mix, WaveHits - 0.10, 150.0f, 0.10f, 0.30f, 0.6f, 9);
			Clang(mix, WaveHits + 0.03, 142.0f, 0.85f, 0.012f, -0.35f, 21);
			Clang(mix, WaveHits + 0.34, 211.0f, 0.65f, 0.007f, 0.6f, 23);
			// The sheet reaching the floor.
			Thump(mix, 2.12, 170.0f, 0.09f, 0.24f, 0.25f, 10);
		}

		float PanOf(int group)
		{
			if (group < LetterCount)
			{
				return -0.62f + 0.41f * float(group);
			}

			return group < WaveGroup ? -0.4f + 0.16f * float(group - EngineGroup) : 0.0f;
		}

		// Each tube hums with the mains while it burns, and cracks each time it catches.
		void Neon(Mix& mix)
		{
			for (int group = 0; group < WaveGroup + 3; ++group)
			{
				Random random(300u + static_cast<std::uint32_t>(group));
				Filter band;
				Filter crackle;
				const float weight = group < LetterCount ? 1.0f : group < WaveGroup ? 0.42f : 0.35f;
				const double hum = 120.0 * (1.0 + 0.0011 * (group % 5 - 2));
				float level = 0.0f;
				float previous = 0.0f;
				float arc = 0.0f;

				for (std::size_t i = static_cast<std::size_t>((LetterTimes[0] - 1.0) * Rate); i < mix.Frames(); ++i)
				{
					const double t = double(i) / Rate;
					const float now = Brightness(group, t);

					if (now - previous > 0.10f)
					{
						// It catches: a relay's tick, a spit of arc, the glass singing.
						// All of them at once would burst in over the chord: there each is only a touch.
						const float touch = t > FullTime - 0.08 ? 0.12f : 1.0f;
						const float jump = std::min(now - previous, 1.0f) * weight * touch;
						Bubble(mix, t, 2100.0f + 500.0f * random.Next(), 0.0035f, 0.0f, 0.06f * jump, PanOf(group), 0.45f);
						Bubble(mix, t + 0.001, 5200.0f + 2600.0f * random.Next(), 0.030f, 0.0f, 0.024f * jump, PanOf(group), 0.6f);
						Bubble(mix, t, 240.0f, 0.012f, -1.0f, 0.045f * jump * weight, PanOf(group), 0.3f);
						arc = std::max(arc, touch);
					}

					previous = now;
					level += (now - level) * 0.02f;
					arc *= 0.99945f;

					if (level < 1e-4f && arc < 1e-3f)
					{
						continue;
					}

					// A choke's buzz: a clipped wave with its low end filtered away.
					const double phase = Tau * hum * t;
					const float wave = std::tanh(static_cast<float>(std::sin(phase) + 0.45 * std::sin(phase * 2.0 + 0.7) + 0.35 * std::sin(phase * 3.0) + 0.2 * std::sin(phase * 7.0)) * 3.2f);
					band.Run(wave, 1150.0f, 0.55f);
					const float grit = random.Signed() * (std::sin(phase) > 0.55 ? 1.0f : 0.15f);
					crackle.Run(grit, 5200.0f, 0.5f);
					// The hum makes way for the chord.
					const float settle = 1.0f - 0.85f * Ramp(FullTime - 0.6, FullTime + 0.1, t);
					const float value = (band.Band * 0.024f + wave * 0.005f) * level * settle + crackle.Band * (0.009f * level * settle + 0.075f * arc * now);
					mix.Add(i, value * weight, PanOf(group), 0.22f);
				}
			}
		}

		// A soft synthesiser note: its overtones die one after another, as under a closing filter.
		void Pluck(Mix& mix, double at, float frequency, float ring, float gain, float pan)
		{
			const auto start = static_cast<std::size_t>(std::max(at, 0.0) * Rate);
			const auto count = static_cast<std::size_t>(ring * 6.0f * Rate);

			for (std::size_t i = 0; i < count; ++i)
			{
				const float t = float(i) / float(Rate);
				const float body = Ramp(0.0, 0.014, t) * std::exp(-t / ring) * gain;

				for (const float ear : { -1.0f, 1.0f })
				{
					const double phase = Tau * frequency * (1.0 + 0.0022 * ear) * t;
					float value = 0.0f;

					for (int n = 1; n <= 6 && frequency * float(n) < 12000.0f; ++n)
					{
						value += static_cast<float>(std::sin(phase * n)) / float(n) * std::exp(-t * float(n - 1) * 5.0f);
					}

					mix.Add(start + i, value * body * 0.6f, pan * 0.6f + ear * 0.4f, 0.7f);
				}
			}
		}

		// The whole sign at once: no fanfare. A warm synthesiser pad gathers from the last letter on and
		// is fullest well after everything lights, always a little under the wave. The chord is open (D, A,
		// E and a C sharp, no third), each note blooms and drifts by itself, and a soft pulse glimmers over it.
		void Reveal(Mix& mix)
		{
			Random random(900);
			constexpr double Lead = 1.25;
			const auto swell = [](double t) { return (0.35f * Ramp(-Lead, 0.0, t) + 0.65f * Ramp(-0.6, 0.8, t)) * std::exp(-0.36f * static_cast<float>(std::max(t - 0.6, 0.0))); };
			constexpr std::array<float, 9> notes{ 73.42f, 110.0f, 146.83f, 220.0f, 277.18f, 329.63f, 440.0f, 554.37f, 659.26f };

			for (std::size_t n = 0; n < notes.size(); ++n)
			{
				// The high ones open later.
				const double late = 0.07 * double(n);
				const double drift = 0.23 + 0.31 * random.Next();
				const double turn = random.Next() * Tau;

				for (int voice = 0; voice < 6; ++voice)
				{
					Filter low;
					const double frequency = notes[n] * (1.0 + 0.0038 * (voice - 2.5) + 0.0006 * random.Signed());
					const double vibrato = 3.6 + 1.6 * random.Next();
					double phase = random.Next();
					const float pan = (float(voice) - 2.5f) / 2.5f * (n < 1 ? 0.2f : 0.95f);
					const float gain = (n < 1 ? 0.0045f : n < 3 ? 0.0095f : 0.0135f) / (1.0f + 0.04f * float(n));

					for (std::size_t i = static_cast<std::size_t>((FullTime - Lead) * Rate); i < mix.Frames(); ++i)
					{
						const double t = double(i) / Rate - FullTime;
						const double step = frequency * (1.0 + 0.0013 * std::sin(Tau * vibrato * t + voice)) / Rate;
						phase += step;
						phase -= std::floor(phase);
						// A saw with its corner rounded (polyBLEP).
						double saw = 2.0 * phase - 1.0;

						if (phase < step)
						{
							const double x = phase / step;
							saw -= x + x - x * x - 1.0;
						}
						else if (phase > 1.0 - step)
						{
							const double x = (phase - 1.0) / step;
							saw -= x * x + x + x + 1.0;
						}

						// Half saw, half sine: the edge of a synthesiser without its rasp.
						const float wave = static_cast<float>(0.6 * saw - 0.55 * std::sin(Tau * phase));
						const float sweep = 1.0f + 0.30f * static_cast<float>(std::sin(Tau * drift * t + turn));
						const float open = (300.0f + 2100.0f * Ramp(-0.7, 1.3, t - late) * std::exp(-0.45f * static_cast<float>(std::max(t - 1.2, 0.0)))) * sweep;
						low.Run(wave, open, 0.85f);
						mix.Add(i, low.Low * gain * swell(t - late), pan, 0.5f);
					}
				}
			}

			// The glimmer: air at the top of the chord, every tone coming and going at its own pace ...
			for (const float frequency : { 880.0f, 1318.51f, 1760.0f, 2217.46f, 2637.02f, 3520.0f })
			{
				for (const float ear : { -1.0f, 1.0f })
				{
					const double pace = 0.6 + 1.5 * random.Next();
					const double turn = random.Next() * Tau;

					for (std::size_t i = static_cast<std::size_t>((FullTime - Lead) * Rate); i < mix.Frames(); ++i)
					{
						const double t = double(i) / Rate - FullTime;
						const float wave = static_cast<float>(std::sin(Tau * frequency * (1.0 + 0.0015 * ear) * t) * (0.55 + 0.45 * std::sin(Tau * pace * t + turn)));
						mix.Add(i, wave * 0.0150f * std::sqrt(880.0f / frequency) * swell(t - 0.25), ear * 0.9f, 0.7f);
					}
				}
			}

			// ... and a pulse that wanders through it, each note echoed on the other side.
			constexpr std::array<float, 8> pulse{ 587.33f, 880.0f, 659.26f, 1108.73f, 880.0f, 1318.51f, 1108.73f, 1760.0f };
			constexpr double Beat = 0.135;

			for (int k = 0; FullTime - 0.4 + Beat * k < Length - 0.8; ++k)
			{
				const double t = -0.4 + Beat * k;
				const float side = k % 2 ? 0.7f : -0.7f;
				const float gain = 0.048f * swell(t - 0.2) * (k % 4 ? 0.75f : 1.0f);
				Pluck(mix, FullTime + t, pulse[static_cast<std::size_t>(k) % pulse.size()], 0.17f, gain, side);
				Pluck(mix, FullTime + t + Beat * 1.5, pulse[static_cast<std::size_t>(k) % pulse.size()], 0.15f, gain * 0.45f, -side);
			}
		}

	} // namespace

	std::vector<float> Sound()
	{
		Mix mix(Length);
		Hall(mix);
		Roar(mix);
		Bubbles(mix);
		Splashes(mix);
		Trickles(mix);
		Impact(mix);
		Neon(mix);
		Reveal(mix);
		return mix.Finish();
	}

} // namespace Cinema::SwimIntro

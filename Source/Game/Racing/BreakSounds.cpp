#include "Game/Racing/BreakSounds.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <random>
#include <span>

namespace Game::Racing
{

	namespace
	{

		constexpr float TwoPi = 6.2831853f;

		struct Mode
		{
			float Hz = 0.0f;
			float Decay = 0.0f; // Seconds to 1/e.
			float Gain = 0.0f;
		};

		class Workshop
		{

		  public:
			Workshop(std::uint32_t seed, int samplesPerSecond, float seconds) : random(seed), rate(static_cast<float>(samplesPerSecond)), sound(static_cast<std::size_t>(seconds * rate), 0.0f) {}

			float Unit() { return std::uniform_real_distribution<float>(0.0f, 1.0f)(random); }

			float Range(float low, float high) { return low + (high - low) * Unit(); }

			// Evenly over octaves.
			float Pitch(float low, float high) { return low * std::pow(high / low, Unit()); }

			// Few large, many small, as fractures are.
			float Heavy(float power) { return std::pow(1.0f - Unit() * 0.985f, power) * 1.0f; }

			// The crackle of something giving way: clusters of tiny snaps, thick at first.
			std::vector<float> Crackle(float at, float lasts, float perSecond, float sharp)
			{
				std::vector<float> force(sound.size(), 0.0f);
				float cluster = 1.0f;

				for (float t = at; t < at + lasts;)
				{
					const float left = 1.0f - (t - at) / lasts;

					if (Unit() < 0.06f)
					{
						cluster = Range(0.15f, 2.2f);
					}

					t += -std::log(1.0f - Unit() * 0.999f) / std::max(perSecond * cluster * left, 20.0f);
					Knock(force, t, Range(0.00012f, 0.0007f) / sharp, Heavy(2.2f) * std::pow(left, 1.3f) * (Unit() < 0.5f ? -1.0f : 1.0f));
				}

				return force;
			}

			// One push of a given length, with the roughness of the surfaces in it.
			void Knock(std::vector<float>& force, float at, float width, float strength)
			{
				const int start = static_cast<int>(at * rate);
				const int count = std::max(static_cast<int>(width * rate), 2);

				for (int i = 0; i < count; ++i)
				{
					const std::size_t k = static_cast<std::size_t>(start + i);

					if (start + i < 0 || k >= force.size())
					{
						continue;
					}

					const float shape = std::sin(3.14159265f * (static_cast<float>(i) + 0.5f) / static_cast<float>(count));
					force[k] += strength * shape * (0.6f + 0.8f * (Unit() - 0.5f));
				}
			}

			// A body with these modes, pushed by `force`. `bend` lets its pitch wander while it folds.
			// `snap`: how much of the crackle itself is heard, next to what it sets ringing.
			void Ring(const std::vector<float>& force, std::span<const Mode> modes, float gain, float snap, float bend = 0.0f)
			{
				float last = 0.0f;

				for (std::size_t i = 0; i < force.size(); ++i)
				{
					sound[i] += (force[i] - last * 0.7f) * snap; // Its edges more than its push.
					last = force[i];
				}

				for (const Mode& mode : modes)
				{
					if (mode.Hz <= 20.0f || mode.Hz >= rate * 0.45f)
					{
						continue;
					}

					const float radius = std::exp(-1.0f / (std::max(mode.Decay, 0.0004f) * rate));
					const float phase = Unit() * TwoPi;
					const float wander = Range(1.5f, 6.0f);
					float y1 = 0.0f;
					float y2 = 0.0f;
					float turn = 2.0f * radius * std::cos(TwoPi * mode.Hz / rate);
					const float level = gain * mode.Gain * std::sin(TwoPi * mode.Hz / rate) * 3.0f;

					for (std::size_t i = 0; i < force.size(); ++i)
					{
						if (bend > 0.0f && (i & 63u) == 0)
						{
							const float hz = mode.Hz * (1.0f + bend * std::sin(phase + TwoPi * wander * static_cast<float>(i) / rate));
							turn = 2.0f * radius * std::cos(TwoPi * hz / rate);
						}

						const float y = turn * y1 - radius * radius * y2 + force[i];
						y2 = y1;
						y1 = y;
						sound[i] += y * level;
					}
				}
			}

			// The same for a single knock at a time, only as long as it rings.
			void Strike(float at, std::span<const Mode> modes, float width, float strength)
			{
				const std::size_t start = static_cast<std::size_t>(std::max(at, 0.0f) * rate);

				for (const Mode& mode : modes)
				{
					// A long, soft contact does not reach the high modes.
					const float reach = 1.0f / (1.0f + std::pow(mode.Hz * width * 1.6f, 2.0f));
					const float level = strength * mode.Gain * reach;
					const std::size_t count = static_cast<std::size_t>(mode.Decay * 6.5f * rate);

					if (level < 0.0004f || mode.Hz >= rate * 0.45f)
					{
						continue;
					}

					const float step = TwoPi * mode.Hz / rate;
					const float turn = 2.0f * std::cos(step);
					const float phase = Unit() * 0.6f;
					float s1 = std::sin(phase - step);
					float s2 = std::sin(phase - 2.0f * step);
					float envelope = level;
					const float fall = std::exp(-1.0f / (mode.Decay * rate));
					const float rise = std::max(width * rate, 1.0f);

					for (std::size_t i = 0; i < count && start + i < sound.size(); ++i)
					{
						const float s = turn * s1 - s2;
						s2 = s1;
						s1 = s;
						sound[start + i] += s * envelope * std::min(1.0f, static_cast<float>(i) / rise);
						envelope *= fall;
					}
				}
			}

			// Air and grit: noise between two pitches, dying away.
			void Hiss(float at, float attack, float decay, float low, float high, float strength)
			{
				const std::size_t start = static_cast<std::size_t>(std::max(at, 0.0f) * rate);
				const float a = 1.0f - std::exp(-TwoPi * high / rate);
				const float b = 1.0f - std::exp(-TwoPi * low / rate);
				float smooth = 0.0f;
				float again = 0.0f;
				float under = 0.0f;
				float grain = 1.0f;

				for (std::size_t i = start; i < sound.size(); ++i)
				{
					const float t = static_cast<float>(i - start) / rate;
					const float envelope = t < attack ? t / attack : std::exp(-(t - attack) / decay);

					if (t > attack && envelope < 0.0005f)
					{
						break;
					}

					if ((i & 127u) == 0)
					{
						grain = 0.35f + 1.3f * Unit() * Unit() * 2.0f;
					}

					smooth += a * ((Unit() * 2.0f - 1.0f) - smooth);
					again += a * (smooth - again);
					under += b * (again - under);
					sound[i] += (again - under) * envelope * strength * grain;
				}
			}

			// Free bars and planks: their overtones are no harmonics.
			std::vector<Mode> Plank(float hz, float quality)
			{
				constexpr float Ratios[] = { 1.0f, 2.756f, 5.404f, 8.933f, 13.34f };
				std::vector<Mode> modes;

				for (int k = 0; k < 5; ++k)
				{
					const float f = hz * Ratios[k] * Range(0.95f, 1.05f);
					modes.push_back({ f, std::min(quality / (3.14159265f * f) * Range(0.7f, 1.2f), 0.02f), Range(0.5f, 1.0f) / (1.0f + 0.55f * static_cast<float>(k)) });
					// Across the grain, next to it: what makes it a board and not a note.
					modes.push_back({ f * Range(1.12f, 1.55f), quality * 0.6f / (3.14159265f * f), Range(0.2f, 0.6f) / (1.0f + 0.55f * static_cast<float>(k)) });
				}

				return modes;
			}

			// Sheets: as many modes in every hertz, so mostly high ones.
			std::vector<Mode> Sheet(int count, float low, float high, float decay, float slope)
			{
				std::vector<Mode> modes;

				for (int k = 0; k < count; ++k)
				{
					const float f = Pitch(low, high);
					modes.push_back({ f, std::min(decay * std::pow(low / f, 0.35f) * Range(0.5f, 1.5f), 14.0f / f), Range(0.3f, 1.0f) * std::pow(low / f, slope) });
				}

				return modes;
			}

			std::vector<Mode> Shard(float hz)
			{
				std::vector<Mode> modes;

				for (const float ratio : { 1.0f, 1.73f, 2.33f, 3.91f })
				{
					modes.push_back({ hz * ratio * Range(0.96f, 1.04f), Range(0.012f, 0.07f), Range(0.3f, 1.0f) / ratio });
				}

				return modes;
			}

			// A piece on its way down: knocks closer and closer together, each on another edge.
			void Fall(float at, std::vector<Mode> modes, float strength, float width)
			{
				float gap = Range(0.09f, 0.26f);

				for (int bounce = 0; bounce < 7 && gap > 0.012f; ++bounce)
				{
					for (Mode& mode : modes)
					{
						mode.Gain = std::clamp(mode.Gain * Range(0.6f, 1.5f), 0.05f, 1.2f);
					}

					Strike(at, modes, width * Range(0.7f, 1.6f), strength);
					Hiss(at, 0.0004f, 0.004f, 700.0f, 5200.0f, strength * 0.9f);
					at += gap * Range(0.8f, 1.2f);
					gap *= Range(0.42f, 0.66f);
					strength *= Range(0.42f, 0.72f);
				}
			}

			// The nose of the car going in: felt more than heard, and not a tone.
			void Body(float strength, float hz, float decay)
			{
				const std::array<Mode, 4> modes{ Mode{ hz, decay, 1.0f }, Mode{ hz * 1.52f, decay * 0.7f, 0.7f }, Mode{ hz * 2.31f, decay * 0.5f, 0.45f }, Mode{ hz * 3.4f, decay * 0.35f, 0.3f } };
				Strike(0.0f, modes, 0.0022f, strength);
				Hiss(0.0f, 0.0012f, decay * 0.6f, 60.0f, 520.0f, strength * 2.2f);
			}

			void Planks(int boards, float low, float high, float strength, float spread)
			{
				for (int k = 0; k < boards; ++k)
				{
					// It bends, it tears for a few hundredths of a second, and then there are two.
					const float at = k == 0 ? 0.002f : spread * Unit() * Unit();
					const float loud = strength * (k < 2 ? 1.0f : Range(0.3f, 0.85f));
					const float hz = Pitch(low, high);
					Ring(Crackle(at, Range(0.03f, 0.11f), 2600.0f, 1.0f), Plank(hz, 14.0f), loud * 0.11f, loud * 1.1f, 0.05f);
					Strike(at, Plank(hz * 0.8f, 11.0f), 0.00035f, loud * 0.75f);
					Hiss(at, 0.0003f, 0.009f, 900.0f, 12000.0f, loud * 1.7f);
					Fall(at + Range(0.16f, 0.62f), Plank(hz * Range(1.2f, 2.1f), 26.0f), loud * Range(0.16f, 0.34f), 0.0006f);
				}
			}

			void Splinters(int count, float from, float to, float strength)
			{
				for (int k = 0; k < count; ++k)
				{
					const float share = Unit() * Unit();
					Strike(from + (to - from) * share, Plank(Pitch(900.0f, 3400.0f), 20.0f), 0.00012f, strength * Heavy(1.6f) * (1.0f - 0.7f * share));
				}
			}

			void Metal(float at, float lasts, float strength, float low, float decay)
			{
				const std::vector<Mode> sheet = Sheet(72, low, 9500.0f, decay, 0.25f);
				Ring(Crackle(at, lasts, 1500.0f, 1.3f), sheet, strength * 0.05f, strength * 0.9f, 0.035f);
				// Panels that pop from one shape into the other.
				const int pops = 3 + static_cast<int>(lasts * 14.0f);

				for (int k = 0; k < pops; ++k)
				{
					const float when = at + lasts * Unit() * Unit();
					Strike(when, Sheet(18, low * Range(0.8f, 1.8f), 6800.0f, decay * 0.6f, 0.35f), 0.0002f, strength * Range(0.12f, 0.34f));
				}

				Hiss(at, 0.0008f, lasts * 0.35f, 1200.0f, 12000.0f, strength * 0.8f);
			}

			void Shatter(float at, float lasts, int shards, float strength)
			{
				Hiss(at, 0.0003f, 0.018f, 2600.0f, 13000.0f, strength * 1.2f);

				for (int k = 0; k < shards; ++k)
				{
					const float share = Unit() * Unit();
					Strike(at + lasts * share, Shard(Pitch(2100.0f, 7800.0f)), 0.00005f, strength * 0.24f * Heavy(1.5f) * (1.0f - 0.75f * share));
				}
			}

			// Out of doors: the ground and a few walls answer, duller and later; there is no room.
			// `bright`: how much more of what is above 900 Hz (a near, hard break is mostly that).
			std::vector<float> Finish(float peak, float outside, float bright)
			{
				const float corner = 1.0f - std::exp(-TwoPi * 900.0f / rate);
				float under = 0.0f;

				for (float& s : sound)
				{
					under += corner * (s - under);
					s += (s - under) * bright;
				}

				const std::vector<float> dry = sound;
				constexpr int Answers = 22;

				for (int k = 0; k < Answers; ++k)
				{
					const float share = static_cast<float>(k) / Answers;
					const std::size_t delay = static_cast<std::size_t>((0.004f + 0.24f * std::pow(share, 1.6f) * Range(0.8f, 1.2f)) * rate);
					const float loud = outside * 0.34f * std::exp(-share * 3.2f) * (Unit() < 0.5f ? -1.0f : 1.0f);
					const float dull = 1.0f - std::exp(-TwoPi * (5200.0f * std::exp(-share * 2.2f)) / rate);
					float low = 0.0f;

					for (std::size_t i = delay; i < sound.size(); ++i)
					{
						low += dull * (dry[i - delay] - low);
						sound[i] += low * loud;
					}
				}

				// Loud first, but not so much that nothing after it is heard.
				float level = 0.0f;
				float most = 1.0e-6f;

				for (const float s : sound)
				{
					most = std::max(most, std::abs(s));
				}

				for (float& s : sound)
				{
					const float x = s / most;
					level = std::max(std::abs(x), level * std::exp(-1.0f / (0.045f * rate)));
					s = x / std::pow(0.08f + level, 0.42f);
				}

				most = 1.0e-6f;

				for (float& s : sound)
				{
					s = std::tanh(s * 1.15f);
					most = std::max(most, std::abs(s));
				}

				const std::size_t tail = std::min(static_cast<std::size_t>(0.08f * rate), sound.size());

				for (std::size_t i = 0; i < sound.size(); ++i)
				{
					const std::size_t left = sound.size() - 1 - i;
					sound[i] *= peak / most * (left < tail ? static_cast<float>(left) / static_cast<float>(tail) : 1.0f);
				}

				return std::move(sound);
			}

		  private:
			std::mt19937 random;
			float rate;
			std::vector<float> sound;
		};

	} // namespace

	std::vector<float> MakeBreakSound(BreakKind kind, int take, int rate)
	{
		const std::uint32_t seed = 7919u * (static_cast<std::uint32_t>(kind) + 1u) + 104729u * static_cast<std::uint32_t>(take + 1);

		switch (kind)
		{
		case BreakKind::Planks:
		{
			Workshop w(seed, rate, 1.7f);
			w.Body(0.55f, 92.0f, 0.045f);
			w.Planks(7, 190.0f, 620.0f, 0.9f, 0.16f);
			w.Splinters(46, 0.004f, 0.9f, 0.20f);
			return w.Finish(0.92f, 0.8f, 5.0f);
		}
		case BreakKind::Billboard:
		{
			Workshop w(seed, rate, 2.6f);
			w.Body(0.9f, 68.0f, 0.075f);
			w.Planks(11, 110.0f, 430.0f, 1.0f, 0.34f);
			w.Metal(0.015f, 0.42f, 0.6f, 230.0f, 0.10f);
			w.Splinters(70, 0.01f, 1.5f, 0.2f);
			w.Hiss(0.02f, 0.05f, 0.32f, 300.0f, 3800.0f, 0.30f);
			return w.Finish(0.95f, 1.0f, 6.0f);
		}
		case BreakKind::Cart:
		{
			Workshop w(seed, rate, 1.9f);
			w.Body(0.6f, 84.0f, 0.05f);
			w.Metal(0.001f, 0.24f, 0.95f, 240.0f, 0.075f);

			for (int k = 0; k < 6; ++k)
			{
				w.Fall(w.Range(0.18f, 0.7f), w.Sheet(9, w.Range(480.0f, 1500.0f), 6800.0f, 0.045f, 0.5f), w.Range(0.06f, 0.17f), 0.0003f);
			}

			w.Shatter(0.06f, 0.7f, 16, 0.22f);
			return w.Finish(0.92f, 0.8f, 5.0f);
		}
		case BreakKind::Drums:
		{
			Workshop w(seed, rate, 2.0f);
			w.Body(0.55f, 78.0f, 0.05f);

			for (int k = 0; k < 3; ++k)
			{
				// Hollow, with the lid and the ribs on top.
				const float hz = w.Range(118.0f, 190.0f);
				std::vector<Mode> drum{ { hz, 0.085f, 1.0f }, { hz * 1.59f, 0.07f, 0.8f }, { hz * 2.14f, 0.06f, 0.6f }, { hz * 2.92f, 0.05f, 0.5f } };
				const std::vector<Mode> ribs = w.Sheet(22, 480.0f, 5200.0f, 0.06f, 0.5f);
				drum.insert(drum.end(), ribs.begin(), ribs.end());
				w.Strike(0.05f * static_cast<float>(k) * w.Unit(), drum, 0.0005f, 0.42f);
				w.Fall(w.Range(0.2f, 0.55f), drum, w.Range(0.14f, 0.24f), 0.0011f);
			}

			w.Metal(0.002f, 0.13f, 0.45f, 260.0f, 0.05f);
			return w.Finish(0.9f, 0.9f, 2.5f);
		}
		case BreakKind::Boxes:
		{
			Workshop w(seed, rate, 1.1f);
			w.Body(0.6f, 104.0f, 0.03f);
			const std::vector<Mode> card = w.Sheet(26, 130.0f, 2100.0f, 0.006f, 0.35f);
			w.Ring(w.Crackle(0.001f, 0.34f, 1700.0f, 0.6f), card, 0.35f, 0.6f);
			w.Hiss(0.0f, 0.001f, 0.05f, 220.0f, 3100.0f, 1.2f);

			for (int k = 0; k < 6; ++k)
			{
				const float at = w.Range(0.08f, 0.6f);
				w.Strike(at, card, 0.0012f, w.Range(0.08f, 0.22f));
				w.Hiss(at, 0.002f, 0.03f, 260.0f, 2600.0f, w.Range(0.15f, 0.4f));
			}

			return w.Finish(0.85f, 0.5f, 5.0f);
		}
		case BreakKind::Straw:
		{
			Workshop w(seed, rate, 1.2f);
			w.Body(0.8f, 72.0f, 0.045f);
			w.Hiss(0.0f, 0.004f, 0.11f, 700.0f, 6200.0f, 0.9f);
			w.Hiss(0.03f, 0.08f, 0.24f, 1800.0f, 9000.0f, 0.4f);
			w.Ring(w.Crackle(0.0f, 0.6f, 2400.0f, 2.2f), w.Sheet(20, 1500.0f, 8000.0f, 0.0012f, 0.2f), 0.2f, 0.5f);
			return w.Finish(0.75f, 0.35f, 0.4f);
		}
		case BreakKind::Cafe:
		{
			Workshop w(seed, rate, 1.8f);
			w.Body(0.4f, 98.0f, 0.04f);
			w.Planks(5, 260.0f, 760.0f, 0.75f, 0.14f);
			w.Shatter(0.012f, 1.0f, 44, 0.5f);

			// Cups and plates.
			for (int k = 0; k < 5; ++k)
			{
				w.Fall(w.Range(0.08f, 0.5f), w.Shard(w.Range(1250.0f, 2700.0f)), w.Range(0.08f, 0.18f), 0.0001f);
			}

			w.Splinters(24, 0.004f, 0.8f, 0.14f);
			return w.Finish(0.9f, 0.7f, 4.0f);
		}
		case BreakKind::CarCrash:
		{
			Workshop w(seed, rate, 2.7f);
			w.Body(1.0f, 58.0f, 0.095f);
			w.Body(0.6f, 112.0f, 0.05f);
			w.Metal(0.001f, 0.55f, 1.15f, 190.0f, 0.085f);
			w.Metal(w.Range(0.10f, 0.2f), 0.4f, 0.65f, 210.0f, 0.06f);
			w.Shatter(0.02f, 1.2f, 80, 0.36f);
			w.Hiss(0.0f, 0.001f, 0.09f, 120.0f, 5200.0f, 1.3f);

			for (int k = 0; k < 11; ++k)
			{
				w.Fall(w.Range(0.25f, 1.5f), w.Sheet(8, w.Range(330.0f, 1700.0f), 6000.0f, 0.04f, 0.5f), w.Range(0.04f, 0.14f), 0.0004f);
			}

			return w.Finish(0.95f, 1.0f, 6.0f);
		}
		case BreakKind::CarHit:
		{
			Workshop w(seed, rate, 0.8f);
			w.Body(0.8f, 86.0f, 0.045f);
			w.Metal(0.0f, 0.12f, 0.85f, 190.0f, 0.045f);
			w.Hiss(0.0f, 0.0006f, 0.03f, 200.0f, 4200.0f, 0.9f);
			return w.Finish(0.88f, 0.7f, 5.0f);
		}
		case BreakKind::Glass:
		{
			Workshop w(seed, rate, 1.3f);
			w.Strike(0.0f, w.Sheet(14, 420.0f, 2600.0f, 0.012f, 0.4f), 0.0003f, 0.35f);
			w.Shatter(0.0f, 0.95f, 150, 0.8f);
			return w.Finish(0.75f, 0.6f, 0.1f);
		}
		case BreakKind::Landing:
		default:
		{
			Workshop w(seed, rate, 0.8f);
			w.Body(1.0f, 62.0f, 0.06f);
			w.Hiss(0.0f, 0.003f, 0.06f, 160.0f, 1500.0f, 1.3f);			 // Tyres.
			w.Metal(0.012f, 0.06f, 0.22f, 210.0f, 0.03f);				 // What is loose.
			w.Strike(0.035f, w.Sheet(8, 150.0f, 900.0f, 0.03f, 0.6f), 0.002f, 0.4f); // The springs at their stops.
			return w.Finish(0.82f, 0.5f, 1.5f);
		}
		}
	}

} // namespace Game::Racing

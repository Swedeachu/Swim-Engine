#include "Tools/Cinema/Scenes/SwimIntro.h"

#include <algorithm>
#include <array>
#include <cmath>

namespace Cinema
{

	namespace SwimIntro
	{

		namespace
		{

			float Smooth(double from, double to, double t)
			{
				const auto x = static_cast<float>(std::clamp((t - from) / (to - from), 0.0, 1.0));
				return x * x * (3.0f - 2.0f * x);
			}

			// A tube catching: a few false starts, then a hold that hums a little.
			float Strike(double time, double at, std::uint32_t seed)
			{
				const double t = time - at;

				if (t < 0.0)
				{
					// The odd dim spark before it holds.
					const double early = t + 0.85;

					if (early < 0.0)
					{
						return 0.0f;
					}

					const auto slot = static_cast<std::uint32_t>(early * 24.0);
					return Hash01(seed * 977u + slot) > 0.86f ? 0.16f * Hash01(seed * 31u + slot) : 0.0f;
				}

				if (t < 0.42)
				{
					const auto slot = static_cast<std::uint32_t>(t * 30.0);
					const float chance = 0.35f + 1.3f * static_cast<float>(t);
					return Hash01(seed * 1543u + slot) < chance ? 0.45f + 0.55f * Hash01(seed * 17u + slot) : 0.06f;
				}

				return 0.92f + 0.03f * static_cast<float>(std::sin(t * 41.0 + seed));
			}

		} // namespace

		float Brightness(int group, double time)
		{
			// Everything dips as the big coil charges, then overshoots.
			const float dip = 1.0f - 0.75f * Smooth(FullTime - 0.16, FullTime - 0.03, time) * (time < FullTime ? 1.0f : 0.0f);
			const double after = time - FullTime;
			const float surge = after < 0.0 ? 0.0f : static_cast<float>(1.5 * std::exp(-after * 4.5));
			float value = 0.0f;

			if (group < LetterCount)
			{
				value = Strike(time, LetterTimes[group], static_cast<std::uint32_t>(group) + 3u);
			}
			else if (group < WaveGroup)
			{
				value = Strike(time, EngineTime + 0.035 * (group - EngineGroup), static_cast<std::uint32_t>(group) + 40u);
			}
			else
			{
				value = after < 0.0 ? 0.0f : Smooth(0.0, 0.10, after - 0.07 * (group - WaveGroup)) * 0.95f;
			}

			return value * (dip + surge);
		}

	} // namespace SwimIntro

	namespace
	{

		using namespace SwimIntro;

		constexpr float SignZ = 0.165f;
		constexpr float HalfWidth = 4.8f;
		constexpr float WallTop = 5.0f;
		constexpr float BeamX = 3.42f;

		using Stroke = std::vector<glm::vec2>;

		// Capitals as single strokes, one unit high.
		std::vector<Stroke> Letter(char c, float& width)
		{
			switch (c)
			{
			case 'S':
				width = 0.66f;
				return { { { 0.66f, 0.76f }, { 0.66f, 1.0f }, { 0.0f, 1.0f }, { 0.0f, 0.5f }, { 0.66f, 0.5f }, { 0.66f, 0.0f }, { 0.0f, 0.0f }, { 0.0f, 0.24f } } };
			case 'W':
				width = 1.06f;
				return { { { 0.0f, 1.0f }, { 0.14f, 0.0f }, { 0.32f, 0.0f }, { 0.46f, 0.70f }, { 0.60f, 0.70f }, { 0.74f, 0.0f }, { 0.92f, 0.0f }, { 1.06f, 1.0f } } };
			case 'I':
				width = 0.0f;
				return { { { 0.0f, 0.0f }, { 0.0f, 1.0f } } };
			case 'M':
				width = 1.0f;
				return { { { 0.0f, 0.0f }, { 0.0f, 1.0f }, { 0.17f, 1.0f }, { 0.43f, 0.36f }, { 0.57f, 0.36f }, { 0.83f, 1.0f }, { 1.0f, 1.0f }, { 1.0f, 0.0f } } };
			case 'E':
				width = 0.60f;
				return { { { 0.60f, 1.0f }, { 0.0f, 1.0f }, { 0.0f, 0.0f }, { 0.60f, 0.0f } }, { { 0.02f, 0.5f }, { 0.52f, 0.5f } } };
			case 'N':
				width = 0.70f;
				return { { { 0.0f, 0.0f }, { 0.0f, 1.0f }, { 0.12f, 1.0f }, { 0.58f, 0.0f }, { 0.70f, 0.0f }, { 0.70f, 1.0f } } };
			case 'G':
				width = 0.70f;
				return { { { 0.70f, 0.78f }, { 0.70f, 1.0f }, { 0.0f, 1.0f }, { 0.0f, 0.0f }, { 0.70f, 0.0f }, { 0.70f, 0.46f }, { 0.38f, 0.46f } } };
			default:
				width = 0.5f;
				return {};
			}
		}

		// Formwork: panel joints, tie holes, and the swell of the boards.
		constexpr float PanelWidth = 1.71f;
		constexpr float PanelHeight = 1.22f;

		float WallRelief(float x, float y)
		{
			const auto groove = [](float d, float wobble)
			{
				const float w = 0.0065f + 0.004f * wobble;
				return std::exp(-(d * d) / (2.0f * w * w));
			};
			const auto nearest = [](float value, float step) { return std::abs(value - std::round(value / step) * step); };
			const float wobble = Noise({ x * 6.0f, y * 6.0f, 3.0f });
			const float chip = std::max(0.0f, Fbm({ x * 9.0f, y * 9.0f, 8.0f }, 3) - 0.52f);
			const float dx = nearest(x + PanelWidth * 0.5f, PanelWidth);
			const float dy = nearest(y, PanelHeight);
			float z = (Fbm({ x * 1.3f, y * 1.3f, 0.0f }, 4) - 0.47f) * 0.022f;
			z += (Hash01(static_cast<std::uint32_t>(std::floor((x + PanelWidth * 0.5f) / PanelWidth) * 71 + std::floor(y / PanelHeight) * 13 + 900)) - 0.5f) * 0.006f;
			z -= 0.016f * std::max(groove(dx, wobble), groove(dy, wobble));
			z -= chip * 0.11f * std::exp(-std::min(dx, dy) * 26.0f);
			const float hx = std::abs(nearest(x + PanelWidth * 0.5f, PanelWidth) - PanelWidth * 0.25f);
			const float hy = std::abs(dy - PanelHeight * 0.25f);
			const float hole = std::sqrt(hx * hx + hy * hy);
			z -= 0.034f * (1.0f - std::clamp((hole - 0.012f) / 0.012f, 0.0f, 1.0f));
			return z;
		}

		class Intro final : public Scene
		{

		  public:
			Intro()
			{
				Liquid.Low = { -HalfWidth, 0.0f, 0.0f };
				Liquid.High = { HalfWidth, 4.3f, 2.9f };
				Liquid.Curb = 0.10f;
				Liquid.TimeScale = 0.80f;
				Liquid.Start = WaveStart;
				Liquid.End = Length;
				Walls();
				Steel();
				Sign();
			}

			double Duration() const override { return Length; }

			Moment At(double time) const override
			{
				Moment m;
				const float push = Smooth(0.0, Length, time);
				const float early = static_cast<float>(time / Length);
				// The hit shakes the camera, and the strike nudges it.
				const float hit = static_cast<float>(time < WaveHits - 0.25 ? 0.0 : std::exp(-(time - WaveHits + 0.25) * 2.2));
				const float kick = static_cast<float>(time < FullTime ? 0.0 : std::exp(-(time - FullTime) * 7.0));
				const auto wobble = [&](float seed, float rate) { return Noise({ static_cast<float>(time) * rate, seed, 0.0f }) - 0.5f; };
				const float shake = 0.05f * hit + 0.014f * kick;
				m.View.Eye = glm::mix(glm::vec3(-0.95f, 1.30f, 6.9f), glm::vec3(0.0f, 1.62f, 5.55f), 0.35f * early + 0.65f * push);
				m.View.Eye += glm::vec3(wobble(1.0f, 9.0f), wobble(5.0f, 11.0f), 0.0f) * shake;
				m.View.Target = glm::mix(glm::vec3(-0.25f, 1.62f, 0.0f), glm::vec3(0.0f, 1.30f, 0.0f), push);
				m.View.Target += glm::vec3(wobble(9.0f, 12.0f), wobble(13.0f, 10.0f), 0.0f) * (shake * 1.4f);
				m.View.Roll = wobble(21.0f, 8.0f) * 1.2f * hit;
				m.View.FieldOfView = 41.0f;
				m.View.Focus = glm::distance(m.View.Eye, glm::vec3(m.View.Eye.x, m.View.Eye.y, 0.1f));
				m.View.Lens = 0.012f;

				// A cold work light rakes the wall from the upper left; it dims as the sign takes over.
				const float up = Smooth(0.1, 1.1, time);
				const float down = 1.0f - 0.82f * Smooth(LetterTimes[0] - 0.9, FullTime - 0.2, time);
				const float key = up * down;
				const float travel = Smooth(0.0, 4.5, time);
				const auto box = [&](glm::vec3 center, glm::vec3 target, float w, float h, glm::vec3 color)
				{
					const auto to = glm::normalize(target - center);
					const auto side = glm::normalize(glm::cross(glm::vec3(0, 1, 0), to));
					const auto top = glm::cross(to, side);
					m.SoftBoxes.push_back({ center, side * w, top * h, color });
				};
				box({ -4.6f + 1.6f * travel, 4.9f, 1.7f }, { 0.2f, 1.7f, 0.0f }, 0.9f, 0.28f, glm::vec3(0.72f, 0.88f, 1.0f) * (125.0f * key));
				box({ 5.0f, 2.6f, 2.4f }, { 1.0f, 1.6f, 0.0f }, 0.35f, 1.3f, glm::vec3(0.35f, 0.55f, 1.0f) * (26.0f * key));
				box({ 0.0f, 6.5f, 5.5f }, { 0.0f, 1.5f, 0.0f }, 2.6f, 0.6f, glm::vec3(0.55f, 0.72f, 1.0f) * (11.0f * (0.06f + 0.94f * key)));

				const glm::vec3 blue(0.055f, 0.36f, 1.0f);
				const glm::vec3 red(1.0f, 0.10f, 0.13f);
				const glm::vec3 teal(0.03f, 0.80f, 0.78f);

				for (int group = 0; group < WaveGroup + 3; ++group)
				{
					const float b = Brightness(group, time);
					const auto color = group < LetterCount ? blue * 9.0f : group < WaveGroup ? red * 9.5f : teal * 6.5f;
					m.Glow[group] = glm::vec4(color * b, 0.38f);
				}

				m.Ambient = glm::vec3(0.025f, 0.034f, 0.050f) * (0.4f + 0.6f * up);
				m.Damp = 0.55f;
				m.Haze = 0.010f;
				m.Exposure = 1.45f - 0.45f * Smooth(LetterTimes[0] - 0.6, LetterTimes[3], time);
				m.Bloom = 0.085f + 0.05f * kick;
				m.Fade = Smooth(0.0, 0.7, time) * (1.0f - Smooth(FadeTime, Length - 0.06, time));
				return m;
			}

			std::vector<WaterParticle> Water(float spacing) const override
			{
				// The breaker: a long body of water sweeping in from the left and into the wall, tall
				// at its front and trailing off, ragged on top.
				std::vector<WaterParticle> water;
				const float length = 5.4f;
				const float entry = Liquid.Low.x;
				std::uint32_t seed = 1;

				for (float s = 0.0f; s < length; s += spacing)
				{
					for (float z = spacing * 0.5f; z < 1.9f; z += spacing)
					{
						const float along = s / length;
						// The front reaches further by the wall and curls ahead of its foot at the top.
						const float ragged = Fbm({ s * 1.7f, z * 2.6f, 4.0f }, 4) - 0.47f;
						const float crest = (3.05f * std::pow(1.0f - along, 0.75f) + 0.10f) * (1.0f - 0.26f * z) + ragged * 1.5f;
						const float thick = 0.40f + 1.35f * std::pow(std::max(0.0f, 1.0f - along), 1.3f);

						for (float y = spacing * 0.5f; y < crest; y += spacing)
						{
							const float lean = 0.55f * y / 3.0f - 0.30f * z + 0.9f * (Fbm({ y * 2.1f, z * 2.1f, 31.0f }, 3) - 0.44f);

							if (s < 0.55f - lean || z > thick * (0.72f + 0.5f * Noise({ s * 2.0f, y * 2.0f, 60.0f })))
							{
								continue;
							}

							const glm::vec3 jitter(Hash01(seed), Hash01(seed + 1), Hash01(seed + 2));
							seed += 3;
							const glm::vec3 velocity(8.4f + 0.5f * y - 1.6f * along, 1.5f - 0.5f * along + 0.25f * y, -1.2f * std::min(z, 1.0f));
							glm::vec3 p(0.0f, y, z);
							p += (jitter - 0.5f) * (spacing * 0.6f);
							// Where it is when the clock starts, to come through the edge in order.
							const float wait = s / 8.4f;
							p.x += entry;
							water.push_back({ p - velocity * wait, velocity });
						}
					}
				}

				// Then the water that went over the top comes down the whole wall, thinning to strings.
				const float high = Liquid.High.y;

				for (float s = 0.0f; s < 9.0f; s += spacing)
				{
					const float along = s / 9.0f;

					for (float x = Liquid.Low.x + 0.3f; x < Liquid.High.x - 0.3f; x += spacing)
					{
						const float strand = Fbm({ x * 1.9f, s * 0.35f, 70.0f }, 4);
						const float fine = Fbm({ x * 9.0f, s * 1.1f, 90.0f }, 3);
						const float deep = 0.30f * (1.0f - 0.80f * along) + (strand - 0.47f) * 0.85f + (fine - 0.44f) * 0.30f * (0.4f + along) - 0.17f * along;
						const float start = 0.5f * (Noise({ x * 0.8f, 5.0f, 5.0f }) + 0.18f * x / HalfWidth);

						if (s < start)
						{
							continue;
						}

						for (float d = spacing * 0.5f; d < std::min(deep, 0.42f); d += spacing)
						{
							const glm::vec3 jitter(Hash01(seed), Hash01(seed + 1), Hash01(seed + 2));
							seed += 3;
							const glm::vec3 velocity(0.5f, -3.4f, 0.10f - 0.5f * d);
							glm::vec3 p(x, high, 0.24f + d);
							p += (jitter - 0.5f) * (spacing * 0.6f);
							water.push_back({ p - velocity * (0.62f + s / 3.4f), velocity });
						}
					}
				}

				return water;
			}

			std::vector<float> Sound() const override { return SwimIntro::Sound(); }

		  private:
			void Walls()
			{
				Solid.Surface(1880, 1000, [](float u, float v)
				{
					const float x = (u * 2.0f - 1.0f) * HalfWidth;
					const float y = -0.05f + v * (WallTop + 0.05f);
					return glm::vec3(x, y, WallRelief(x, y));
				}, Material::Concrete);
				Solid.Surface(960, 640, [](float u, float v)
				{
					const float x = (u * 2.0f - 1.0f) * HalfWidth;
					const float z = 6.4f - v * 6.5f;
					return glm::vec3(x, (Fbm({ x * 1.1f, z * 1.1f, 50.0f }, 5) - 0.50f) * 0.03f, z);
				}, Material::Concrete);
			}

			void Plate(const glm::vec3& low, const glm::vec3& high, float pitch, float bolt)
			{
				Solid.Box(low, high, 0.004f, Material::Steel);
				const float inset = bolt * 2.6f;
				const auto row = [&](float y)
				{
					const float width = high.x - low.x - inset * 2.0f;
					const int count = std::max(1, static_cast<int>(std::round(width / pitch)));

					for (int i = 0; i <= count; ++i)
					{
						const float x = low.x + inset + width * float(i) / float(count);
						Solid.Bolt({ x, y, high.z }, { 0, 0, 1 }, bolt, Hash01(static_cast<std::uint32_t>(x * 1000.0f) + static_cast<std::uint32_t>(y * 777.0f)) * 3.0f, Material::Bolt);
					}
				};
				row(low.y + inset);
				row(high.y - inset);
			}

			void Steel()
			{
				// A riveted plinth in four plates.
				for (int i = 0; i < 4; ++i)
				{
					const float x = -HalfWidth + 2.4f * float(i);
					Plate({ x + 0.006f, 0.02f, 0.0f }, { x + 2.394f, 0.50f, 0.045f + 0.004f * float(i % 2) }, 0.27f, 0.017f);
				}

				Blocks.push_back({ { -HalfWidth, 0.0f, 0.0f }, { HalfWidth, 0.5f, 0.045f } });

				// Columns: rolled sections, bolted to the wall through their back flanges.
				for (const float x : { -BeamX, BeamX })
				{
					const float w = 0.17f;
					Solid.Box({ x - w, 0.0f, 0.0f }, { x + w, WallTop, 0.055f }, 0.004f, Material::Steel);
					Solid.Box({ x - 0.012f, 0.0f, 0.05f }, { x + 0.012f, WallTop, 0.25f }, 0.002f, Material::Steel);
					Solid.Box({ x - w, 0.0f, 0.245f }, { x + w, WallTop, 0.272f }, 0.005f, Material::Steel);

					for (float y = 0.62f; y < WallTop; y += 0.31f)
					{
						for (const float side : { -0.105f, 0.105f })
						{
							Solid.Bolt({ x + side, y, 0.272f }, { 0, 0, 1 }, 0.019f, Hash01(static_cast<std::uint32_t>(y * 100.0f + side * 1000.0f + 500.0f)), Material::Bolt);
						}
					}

					Blocks.push_back({ { x - w, 0.0f, 0.0f }, { x + w, WallTop, 0.272f } });
				}

				// The beam across the top, and a pipe under it.
				Solid.Box({ -HalfWidth, 3.52f, 0.0f }, { HalfWidth, 3.545f, 0.20f }, 0.003f, Material::Steel);
				Solid.Box({ -HalfWidth, 3.80f, 0.0f }, { HalfWidth, 3.825f, 0.20f }, 0.003f, Material::Steel);
				Solid.Box({ -HalfWidth, 3.52f, 0.02f }, { HalfWidth, 3.825f, 0.045f }, 0.003f, Material::Steel);

				for (float x = -HalfWidth + 0.2f; x < HalfWidth; x += 0.24f)
				{
					if (std::abs(std::abs(x) - BeamX) > 0.2f)
					{
						Solid.Bolt({ x, 3.67f, 0.045f }, { 0, 0, 1 }, 0.018f, Hash01(static_cast<std::uint32_t>((x + 9.0f) * 100.0f)) * 2.0f, Material::Bolt);
					}
				}

				Blocks.push_back({ { -HalfWidth, 3.52f, 0.0f }, { HalfWidth, 3.825f, 0.20f } });
				Solid.Cylinder({ -HalfWidth, 3.33f, 0.09f }, { HalfWidth, 3.33f, 0.09f }, 0.038f, 0.0f, Material::Steel, 32);

				for (float x = -4.2f; x < 4.5f; x += 1.2f)
				{
					Solid.Cylinder({ x - 0.02f, 3.33f, 0.09f }, { x + 0.02f, 3.33f, 0.09f }, 0.045f, 0.004f, Material::Bolt, 32);
					Solid.Box({ x - 0.02f, 3.285f, 0.0f }, { x + 0.02f, 3.375f, 0.09f }, 0.003f, Material::Bolt);
				}

				// Flat bars that carry the sign.
				for (const float y : { 1.76f, 2.34f, 1.02f })
				{
					Solid.Box({ -2.42f, y - 0.022f, 0.022f }, { 2.42f, y + 0.022f, 0.034f }, 0.002f, Material::Steel);

					for (float x = -2.36f; x < 2.4f; x += 0.59f)
					{
						Solid.Bolt({ x, y, 0.034f }, { 0, 0, 1 }, 0.010f, Hash01(static_cast<std::uint32_t>((x + 5.0f) * 50.0f)), Material::Bolt);
					}
				}

				// The transformer that feeds it, with its conduit.
				Solid.Box({ 2.62f, 0.78f, 0.0f }, { 3.02f, 1.32f, 0.17f }, 0.012f, Material::Steel);

				for (const float x : { 2.67f, 2.97f })
				{
					for (const float y : { 0.83f, 1.27f })
					{
						Solid.Bolt({ x, y, 0.17f }, { 0, 0, 1 }, 0.010f, x, Material::Bolt);
					}
				}

				for (int i = 0; i < 5; ++i)
				{
					const float y = 0.94f + 0.045f * float(i);
					Solid.Box({ 2.72f, y, 0.166f }, { 2.92f, y + 0.014f, 0.182f }, 0.003f, Material::Rubber);
				}

				const glm::vec3 conduit[] = { { 2.82f, 1.32f, 0.07f }, { 2.82f, 3.31f, 0.07f } };
				Solid.Sweep(conduit, 0.017f, Material::Bolt, 20);
				Blocks.push_back({ { 2.62f, 0.78f, 0.0f }, { 3.02f, 1.32f, 0.17f } });
			}

			void Tube(std::span<const glm::vec3> path, float radius, int group, bool closed)
			{
				Neon.Sweep(path, radius, Material::Neon + static_cast<std::uint32_t>(group), 16, closed);
				const std::size_t count = path.size() - (closed ? 0 : 1);

				// Lights need not be as fine as the glass.
				for (std::size_t i = 0; i < count; i += 3)
				{
					const auto next = closed ? (i + 3) % path.size() : std::min(i + 3, path.size() - 1);
					Tubes.push_back({ path[i], i + 3 > path.size() && closed ? path[0] : path[next], radius, static_cast<std::uint32_t>(group) });
				}
			}

			void Post(const glm::vec3& at, float radius)
			{
				Solid.Cylinder({ at.x, at.y, 0.03f }, { at.x, at.y, at.z - radius }, radius * 0.35f, 0.001f, Material::Porcelain, 20);
				Solid.Cylinder({ at.x, at.y, at.z - radius - 0.014f }, { at.x, at.y, at.z - radius * 0.5f }, radius * 0.62f, 0.003f, Material::Porcelain, 20);
			}

			// The end of a tube: a metal cap like a fluorescent lamp's, and its lead back to the wall.
			void Cap(const glm::vec3& end, const glm::vec3& inward, float radius)
			{
				const auto back = end - inward * (radius * 0.75f);
				Solid.Cylinder(back, end + inward * (radius * 1.1f), radius * 1.10f, radius * 0.14f, Material::Bolt, 40);
				Solid.Cylinder(end + inward * (radius * 1.0f), end + inward * (radius * 1.25f), radius * 1.15f, radius * 0.05f, Material::Rubber, 40);
				const float wire = std::max(radius * 0.16f, 0.0055f);
				const glm::vec3 lead[] = { back + inward * 0.004f, back - inward * (radius * 0.9f), glm::vec3(back.x - inward.x * radius, back.y - inward.y * radius - 0.03f, 0.05f),
					glm::vec3(back.x + 0.02f, back.y - 0.12f, 0.0f) };
				Solid.Sweep(Rounded(lead, radius * 0.8f, 0.006f), wire, Material::Rubber, 12);
			}

			float Word(const char* text, float height, float gap, float centerX, float baseY, int firstGroup, float radius, float corner)
			{
				float total = 0.0f;

				for (const char* c = text; *c; ++c)
				{
					float width = 0.0f;
					Letter(*c, width);
					total += width * height + (c[1] ? gap : 0.0f);
				}

				float x = centerX - total * 0.5f;
				int group = firstGroup;

				for (const char* c = text; *c; ++c, ++group)
				{
					float width = 0.0f;

					const auto strokes = Letter(*c, width);

					for (const auto& stroke : strokes)
					{
						std::vector<glm::vec3> corners;

						for (const auto& p : stroke)
						{
							corners.emplace_back(x + p.x * height, baseY + p.y * height, SignZ);
						}

						const auto path = Rounded(corners, corner, 0.012f);
						Tube(path, radius, group, false);
						if (&stroke == &strokes.front())
						{
							Cap(path.front(), glm::normalize(path[1] - path[0]), radius);
						}

						Cap(path.back(), glm::normalize(path[path.size() - 2] - path.back()), radius);

						for (std::size_t i = 14; i + 8 < path.size(); i += 34)
						{
							Post(path[i], radius);
						}
					}

					x += width * height + gap;
				}

				return total;
			}

			void Sign()
			{
				const float width = Word("SWIM", 1.04f, 0.37f, 0.0f, 1.59f, 0, 0.063f, 0.19f);
				Word("ENGINE", 0.39f, 0.22f, 0.0f, 0.945f, EngineGroup, 0.034f, 0.095f);

				// Three swells under the name.
				for (int line = 0; line < 3; ++line)
				{
					std::vector<glm::vec3> path;
					const float half = width * (0.54f - 0.09f * float(line));

					for (float x = -half; x <= half; x += 0.012f)
					{
						const float ease = 1.0f - std::pow(std::abs(x) / half, 3.0f);
						path.emplace_back(x, 0.745f - 0.085f * float(line) + 0.034f * ease * std::sin(x * 6.4f + 0.9f * float(line)), SignZ - 0.01f);
					}

					Tube(path, 0.0235f, WaveGroup + line, false);
					Cap(path.front(), glm::normalize(path[1] - path[0]), 0.0235f);
					Cap(path.back(), glm::normalize(path[path.size() - 2] - path.back()), 0.0235f);

					for (std::size_t i = 20; i + 10 < path.size(); i += 60)
					{
						Post(path[i], 0.0235f);
					}
				}
			}
		};

	} // namespace

	std::unique_ptr<Scene> MakeSwimIntro()
	{
		return std::make_unique<Intro>();
	}

} // namespace Cinema

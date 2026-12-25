#include "Tools/BoostFire/BoostFire.h"
#include "Engine/Math/Easing.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <fstream>
#include <functional>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

namespace Racing
{

	namespace
	{

		// The picture: a cell a frame, stacked. RaceFonts.cpp has the same numbers.
		constexpr int CellWidth = 640;
		constexpr int CellHeight = 144;
		constexpr int Frames = 40;
		constexpr int Blend = 14; // Frames past the end that fade into the start, for the loop.
		constexpr double Fps = 30.0;

		// The gas: 4.4 mm a cell, so 2.1 m of burner under 0.55 m of flame.
		constexpr int NX = 480;
		constexpr int NY = 124;
		constexpr int NZ = 52;
		constexpr float Cell = 0.0044f;

		void ForRows(int count, const std::function<void(int)>& row)
		{
			std::atomic<int> next{ 0 };
			std::vector<std::thread> threads;

			for (int t = 0; t < std::clamp(static_cast<int>(std::thread::hardware_concurrency()) - 4, 1, 14); ++t)
			{
				threads.emplace_back(
					[&]
					{
						for (int i = next++; i < count; i = next++)
						{
							row(i);
						}
					});
			}

			for (std::thread& thread : threads)
			{
				thread.join();
			}
		}

		float Hash(int x, int y, int z)
		{
			std::uint32_t h = static_cast<std::uint32_t>(x) * 374761393u + static_cast<std::uint32_t>(y) * 668265263u + static_cast<std::uint32_t>(z) * 2147483647u;
			h = (h ^ (h >> 13)) * 1274126177u;
			return static_cast<float>((h ^ (h >> 16)) & 0xffffffu) / 16777215.0f;
		}

		float Noise(float x, float y, float z)
		{
			const int ix = static_cast<int>(std::floor(x));
			const int iy = static_cast<int>(std::floor(y));
			const int iz = static_cast<int>(std::floor(z));
			const auto ease = [](float t) { return t * t * (3.0f - 2.0f * t); };
			const float fx = ease(x - static_cast<float>(ix));
			const float fy = ease(y - static_cast<float>(iy));
			const float fz = ease(z - static_cast<float>(iz));
			float sum = 0.0f;

			for (int k = 0; k < 8; ++k)
			{
				const int a = k & 1;
				const int b = (k >> 1) & 1;
				const int c = k >> 2;
				sum += Hash(ix + a, iy + b, iz + c) * (a ? fx : 1.0f - fx) * (b ? fy : 1.0f - fy) * (c ? fz : 1.0f - fz);
			}

			return sum;
		}

		float Fractal(float x, float y, float z, int octaves)
		{
			float sum = 0.0f;
			float weight = 0.5f;

			for (int k = 0; k < octaves; ++k)
			{
				sum += (Noise(x, y, z) - 0.5f) * weight;
				x = x * 2.03f + 17.1f;
				y = y * 2.01f + 5.3f;
				z = z * 1.97f + 9.7f;
				weight *= 0.5f;
			}

			return sum;
		}

		using Field = std::vector<float>;

		constexpr std::size_t At(int x, int y, int z)
		{
			return (static_cast<std::size_t>(z) * NY + static_cast<std::size_t>(y)) * NX + static_cast<std::size_t>(x);
		}

		// Air, and fuel that rises through it because it burns. Everything sits in the cells' middles.
		class Gas
		{

		  public:
			Gas()
			{
				for (Field* f : { &u, &v, &w, &fuel, &heat, &pressure, &scratch, &ahead, &back, &divergence, &curlX, &curlY, &curlZ, &curl })
				{
					f->assign(static_cast<std::size_t>(NX) * NY * NZ, 0.0f);
				}
			}

			void Step(float dt)
			{
				Feed(dt);
				Forces(dt);
				Project();
				// Velocity plain, what is seen without the smear (MacCormack).
				oldU = u;
				oldV = v;
				oldW = w;
				Advect(u, dt, true);
				Advect(v, dt, true);
				Advect(w, dt, true);
				Advect(fuel, dt, true);
				Advect(heat, dt, true);
				time += dt;
			}

			// Straight through along z, front to back. What comes out: soot that glows, the blue
			// zone where the fuel meets the air, and how much of what is behind it hides.
			std::array<float, 3> Look(float px, float py) const
			{
				const float x = px / CellWidth * NX - 0.5f;
				const float y = (CellHeight - 1 - py) / CellHeight * NY - 0.5f;
				float through = 1.0f;
				float glow = 0.0f;
				float blue = 0.0f;

				for (int z = NZ - 1; z >= 0; --z)
				{
					const float f = Sample(fuel, x, y, static_cast<float>(z));
					const float t = Sample(heat, x, y, static_cast<float>(z));

					if (t < 0.02f && f < 0.02f)
					{
						continue;
					}

					// Rich, hot gas is full of glowing soot; brightness goes with a high power of the heat.
					const float soot = Engine::SmoothStep(0.05f, 0.42f, f) * std::pow(std::clamp(t, 0.0f, 1.3f), 3.4f);
					const float edge = std::exp(-std::pow((f - 0.12f) / 0.07f, 2.0f)) * Engine::SmoothStep(0.25f, 0.8f, t);
					glow += soot * through * 0.13f;
					blue += edge * through * 0.10f;
					through *= 1.0f - std::min(soot * 0.055f, 0.5f);
				}

				return { glow, blue, 1.0f - through };
			}

		  private:
			static float Sample(const Field& f, float x, float y, float z)
			{
				x = std::clamp(x, 0.0f, NX - 1.001f);
				y = std::clamp(y, 0.0f, NY - 1.001f);
				z = std::clamp(z, 0.0f, NZ - 1.001f);
				const int ix = static_cast<int>(x);
				const int iy = static_cast<int>(y);
				const int iz = static_cast<int>(z);
				const float fx = x - static_cast<float>(ix);
				const float fy = y - static_cast<float>(iy);
				const float fz = z - static_cast<float>(iz);
				const float* p = &f[At(ix, iy, iz)];
				const auto plane = [&](const float* q)
				{
					const float a = q[0] + (q[1] - q[0]) * fx;
					const float b = q[NX] + (q[NX + 1] - q[NX]) * fx;
					return a + (b - a) * fy;
				};
				const float a = plane(p);
				return a + (plane(p + NX * NY) - a) * fz;
			}

			void Trace(const Field& from, Field& to, float dt)
			{
				const float scale = dt / Cell;
				ForRows(NZ,
					[&](int z)
					{
						for (int y = 0; y < NY; ++y)
						{
							for (int x = 0; x < NX; ++x)
							{
								const std::size_t i = At(x, y, z);
								// Half way first: gas on a curl stays on it.
								const float mx = static_cast<float>(x) - oldU[i] * scale * 0.5f;
								const float my = static_cast<float>(y) - oldV[i] * scale * 0.5f;
								const float mz = static_cast<float>(z) - oldW[i] * scale * 0.5f;
								to[i] = Sample(from, static_cast<float>(x) - Sample(oldU, mx, my, mz) * scale, static_cast<float>(y) - Sample(oldV, mx, my, mz) * scale,
									static_cast<float>(z) - Sample(oldW, mx, my, mz) * scale);
							}
						}
					});
			}

			void Advect(Field& f, float dt, bool sharp)
			{
				Trace(f, ahead, dt);

				if (!sharp)
				{
					f.swap(ahead);
					return;
				}

				Trace(ahead, back, -dt);
				const float scale = dt / Cell;
				ForRows(NZ,
					[&](int z)
					{
						for (int y = 0; y < NY; ++y)
						{
							for (int x = 0; x < NX; ++x)
							{
								const std::size_t i = At(x, y, z);
								const float better = ahead[i] + 0.5f * (f[i] - back[i]);
								// No new highs or lows.
								const int ix = std::clamp(static_cast<int>(static_cast<float>(x) - oldU[i] * scale), 0, NX - 2);
								const int iy = std::clamp(static_cast<int>(static_cast<float>(y) - oldV[i] * scale), 0, NY - 2);
								const int iz = std::clamp(static_cast<int>(static_cast<float>(z) - oldW[i] * scale), 0, NZ - 2);
								float low = 1e9f;
								float high = -1e9f;

								for (int k = 0; k < 8; ++k)
								{
									const float n = f[At(ix + (k & 1), iy + ((k >> 1) & 1), iz + (k >> 2))];
									low = std::min(low, n);
									high = std::max(high, n);
								}

								scratch[i] = better < low || better > high ? ahead[i] : better;
							}
						}
					});
				f.swap(scratch);
			}

			void Feed(float dt)
			{
				const float t = static_cast<float>(time);
				ForRows(NZ,
					[&](int z)
					{
						const float dz = (static_cast<float>(z) - NZ * 0.5f) / (NZ * 0.27f);

						for (int y = 0; y < NY; ++y)
						{
							for (int x = 0; x < NX; ++x)
							{
								const std::size_t i = At(x, y, z);
								// The streak burns along its length, here more and there less, and stops at its end.
								if (y >= 6 && y < 17 && std::abs(dz) < 1.0f)
								{
									const float along = static_cast<float>(x);
									const float end = 1.0f - Engine::SmoothStep(NX * 0.915f, NX * 0.945f, along);
									const float patch = Noise(along * 0.045f + t * 1.1f, t * 2.4f, 3.0f) * 0.50f + Noise(along * 0.13f - t * 1.7f, t * 5.0f, static_cast<float>(z) * 0.09f) * 0.50f;
									const float feed = (0.50f + 0.50f * Engine::SmoothStep(0.26f, 0.66f, patch)) * end * (1.0f - dz * dz);
									fuel[i] = std::max(fuel[i], feed);
									heat[i] = std::max(heat[i], std::min(feed * 1.35f, 1.0f));
									v[i] += feed * dt * 4.0f;
								}

								// It burns up, thin gas soonest, and what has burnt goes cold by radiating.
								const float f = fuel[i];
								fuel[i] = std::max(0.0f, f - dt * (1.75f + 2.5f * (1.0f - f)));
								const float h = heat[i] + dt * 5.0f * std::min(f, 0.5f) * (1.12f - heat[i]);
								heat[i] = std::max(0.0f, h - dt * (0.55f + 3.4f * h * h * h * (1.0f - std::min(f * 1.6f, 0.85f))));
							}
						}
					});
			}

			void Forces(float dt)
			{
				const float t = static_cast<float>(time);
				ForRows(NZ,
					[&](int z)
					{
						for (int y = 0; y < NY; ++y)
						{
							for (int x = 0; x < NX; ++x)
							{
								const std::size_t i = At(x, y, z);
								v[i] += dt * 18.0f * heat[i];
								// The air round it rolls, or the flames would stand up like a comb.
								const float px = static_cast<float>(x) * 0.034f + t * 0.8f;
								const float py = static_cast<float>(y) * 0.05f - t * 3.2f;
								const float pz = static_cast<float>(z) * 0.05f;
								const float rolls = dt * 32.0f * std::min(heat[i] * 1.5f, 1.0f);
								u[i] += rolls * (Noise(px, py, pz + 3.0f) - 0.5f + 0.5f * (Noise(px * 2.3f, py * 2.1f, pz + 9.0f) - 0.5f));
								w[i] += rolls * 0.6f * (Noise(px + 31.0f, py, pz) - 0.5f);
								// A breeze from ahead, gusting.
								const float gust = 0.55f + 0.5f * Noise(static_cast<float>(x) * 0.012f, static_cast<float>(y) * 0.03f, t * 1.9f);
								u[i] += (-gust - u[i]) * dt * 0.9f;

								if (x > 0 && y > 0 && z > 0 && x < NX - 1 && y < NY - 1 && z < NZ - 1)
								{
									curlX[i] = (w[i + NX] - w[i - NX]) - (v[i + NX * NY] - v[i - NX * NY]);
									curlY[i] = (u[i + NX * NY] - u[i - NX * NY]) - (w[i + 1] - w[i - 1]);
									curlZ[i] = (v[i + 1] - v[i - 1]) - (u[i + NX] - u[i - NX]);
									curl[i] = std::sqrt(curlX[i] * curlX[i] + curlY[i] * curlY[i] + curlZ[i] * curlZ[i]);
								}
							}
						}
					});
				ForRows(NZ - 2,
					[&](int row)
					{
						const int z = row + 1;

						for (int y = 1; y < NY - 1; ++y)
						{
							for (int x = 1; x < NX - 1; ++x)
							{
								const std::size_t i = At(x, y, z);
								float nx = curl[i + 1] - curl[i - 1];
								float ny = curl[i + NX] - curl[i - NX];
								float nz = curl[i + NX * NY] - curl[i - NX * NY];
								const float length = std::sqrt(nx * nx + ny * ny + nz * nz) + 1e-4f;
								nx /= length;
								ny /= length;
								nz /= length;
								const float push = dt * 7.0f; // Gives the small curls back what the grid takes.
								u[i] += push * (ny * curlZ[i] - nz * curlY[i]);
								v[i] += push * (nz * curlX[i] - nx * curlZ[i]);
								w[i] += push * (nx * curlY[i] - ny * curlX[i]);
							}
						}
					});
			}

			void Project()
			{
				ForRows(NZ,
					[&](int z)
					{
						for (int y = 0; y < NY; ++y)
						{
							for (int x = 0; x < NX; ++x)
							{
								const std::size_t i = At(x, y, z);

								if (y < 2)
								{
									v[i] = std::max(v[i], 0.0f);
								}

								const float right = u[At(std::min(x + 1, NX - 1), y, z)] - u[At(std::max(x - 1, 0), y, z)];
								const float up = v[At(x, std::min(y + 1, NY - 1), z)] - v[At(x, std::max(y - 1, 0), z)];
								const float deep = w[At(x, y, std::min(z + 1, NZ - 1))] - w[At(x, y, std::max(z - 1, 0))];
								// Burning gas swells.
								divergence[i] = 0.5f * (right + up + deep) - 0.012f * heat[i] * std::min(fuel[i], 0.6f);
							}
						}
					});

				// Red and black in turns, over-relaxed. Open all round: no pressure at the edges.
				for (int pass = 0; pass < 56; ++pass)
				{
					ForRows(NZ - 2,
						[&](int row)
						{
							const int z = row + 1;

							for (int y = 1; y < NY - 1; ++y)
							{
								for (int x = 1 + ((y + z + pass) & 1); x < NX - 1; x += 2)
								{
									const std::size_t i = At(x, y, z);
									const float below = y == 1 ? pressure[i] : pressure[i - NX]; // The ground.
									const float want = (pressure[i - 1] + pressure[i + 1] + below + pressure[i + NX] + pressure[i - NX * NY] + pressure[i + NX * NY] - divergence[i]) / 6.0f;
									pressure[i] += 1.75f * (want - pressure[i]);
								}
							}
						});
				}

				ForRows(NZ - 2,
					[&](int row)
					{
						const int z = row + 1;

						for (int y = 1; y < NY - 1; ++y)
						{
							for (int x = 1; x < NX - 1; ++x)
							{
								const std::size_t i = At(x, y, z);
								u[i] -= 0.5f * (pressure[i + 1] - pressure[i - 1]);
								v[i] -= 0.5f * (pressure[i + NX] - pressure[i - NX]);
								w[i] -= 0.5f * (pressure[i + NX * NY] - pressure[i - NX * NY]);
							}
						}
					});
			}

			Field u, v, w, fuel, heat, pressure, scratch, ahead, back, divergence, curlX, curlY, curlZ, curl;
			Field oldU, oldV, oldW;
			double time = 0.0;
		};

		void WriteTga(const std::filesystem::path& path, int width, int height, int channels, const std::vector<std::uint8_t>& rgb)
		{
			std::array<std::uint8_t, 18> head{};
			head[2] = 2;
			head[12] = static_cast<std::uint8_t>(width & 255);
			head[13] = static_cast<std::uint8_t>(width >> 8);
			head[14] = static_cast<std::uint8_t>(height & 255);
			head[15] = static_cast<std::uint8_t>(height >> 8);
			head[16] = static_cast<std::uint8_t>(channels * 8);
			head[17] = static_cast<std::uint8_t>(0x20 | (channels == 4 ? 8 : 0)); // Top row first.
			std::vector<std::uint8_t> bytes = rgb;

			for (std::size_t i = 0; i + 2 < bytes.size(); i += static_cast<std::size_t>(channels))
			{
				std::swap(bytes[i], bytes[i + 2]);
			}

			std::ofstream file(path, std::ios::binary);
			file.write(reinterpret_cast<const char*>(head.data()), head.size());
			file.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));

			if (!file)
			{
				throw std::runtime_error("Cannot write " + path.string());
			}
		}

		std::uint8_t Byte(float value)
		{
			return static_cast<std::uint8_t>(std::clamp(value, 0.0f, 1.0f) * 255.0f + 0.5f);
		}

		// Red: glowing soot, green: the blue zone (square roots, a quarter of the real thing), blue: cover.
		void Fire(const std::filesystem::path& path)
		{
			Gas gas;
			constexpr int Steps = 3; // A frame.
			const float dt = static_cast<float>(1.0 / Fps / Steps);

			for (int k = 0; k < 75; ++k)
			{
				gas.Step(dt);
			}

			std::vector<std::vector<float>> shots;

			for (int frame = 0; frame < Frames + Blend; ++frame)
			{
				for (int k = 0; k < Steps; ++k)
				{
					gas.Step(dt);
				}

				std::vector<float> shot(static_cast<std::size_t>(CellWidth) * CellHeight * 3);
				ForRows(CellHeight,
					[&](int y)
					{
						for (int x = 0; x < CellWidth; ++x)
						{
							const auto seen = gas.Look(static_cast<float>(x) + 0.5f, static_cast<float>(y) + 0.5f);
							std::copy(seen.begin(), seen.end(), &shot[(static_cast<std::size_t>(y) * CellWidth + static_cast<std::size_t>(x)) * 3]);
						}
					});
				shots.push_back(std::move(shot));
				std::printf("Fire: %d of %d\n", frame + 1, Frames + Blend);
				std::fflush(stdout);
			}

			std::vector<std::uint8_t> sheet(static_cast<std::size_t>(CellWidth) * CellHeight * Frames * 3);

			for (int frame = 0; frame < Frames; ++frame)
			{
				const float old = frame < Blend ? 1.0f - (static_cast<float>(frame) + 0.5f) / Blend : 0.0f;

				for (int y = 0; y < CellHeight; ++y)
				{
					// Nothing is cut off at the top and the bottom.
					const float edge = Engine::SmoothStep(0.0f, 16.0f, static_cast<float>(y)) * Engine::SmoothStep(5.0f, 20.0f, static_cast<float>(CellHeight - 1 - y));

					for (int x = 0; x < CellWidth * 3; ++x)
					{
						const std::size_t i = static_cast<std::size_t>(y) * CellWidth * 3 + static_cast<std::size_t>(x);
						float value = shots[static_cast<std::size_t>(frame)][i];

						if (old > 0.0f)
						{
							value += (shots[static_cast<std::size_t>(frame + Frames)][i] - value) * old;
						}

						value *= edge;
						sheet[static_cast<std::size_t>(frame) * CellWidth * CellHeight * 3 + i] = Byte(x % 3 == 2 ? value : std::sqrt(value * 0.25f));
					}
				}
			}

			WriteTga(path, CellWidth, CellHeight * Frames, 3, sheet);
		}

		// Red: rubber on the road, green: where it glows when it burns, blue: its relief.
		void Streak(const std::filesystem::path& path)
		{
			constexpr int Width = 1280;
			constexpr int Height = 80;
			std::vector<std::uint8_t> image(static_cast<std::size_t>(Width) * Height * 3);
			const auto relief = [](float x, float y)
			{
				// Across: two shoulders and a middle rib between the grooves; along: slanted sipes.
				const float across = (y - Height * 0.5f) / (Height * 0.5f);
				const float a = std::abs(across);
				const float groove = Engine::SmoothStep(0.0f, 0.05f, std::abs(a - 0.30f)) * (0.35f + 0.65f * Engine::SmoothStep(0.0f, 0.03f, std::abs(a - 0.62f)));
				const float slant = std::fmod(x + (a > 0.3f ? a * 58.0f : across * 16.0f) + 400.0f, a > 0.3f ? 25.0f : 50.0f);
				const float sipe = Engine::SmoothStep(0.0f, 2.6f, std::min(slant, (a > 0.3f ? 25.0f : 50.0f) - slant));
				return groove * (0.25f + 0.75f * sipe);
			};
			ForRows(Height,
				[&](int iy)
				{
					for (int ix = 0; ix < Width; ++ix)
					{
						const float x = static_cast<float>(ix);
						const float y = static_cast<float>(iy);
						const float across = std::abs(y - Height * 0.5f) / (Height * 0.5f);
						// Laid down in smears along the way it slid, thin where the road's stones are low.
						const float smear = Fractal(x * 0.010f, y * 0.21f, 2.0f, 4) * 1.1f;
						const float grain = Fractal(x * 0.23f, y * 0.23f, 7.0f, 3);
						const float edge = 1.0f - Engine::SmoothStep(0.80f, 0.985f, across + smear * 0.16f + grain * 0.14f);
						const float tread = relief(x, y);
						const float rubber = edge * std::clamp(0.62f + 0.38f * tread + smear * 0.45f + grain * 0.55f, 0.0f, 1.0f);
						const float light = std::clamp(0.5f + (relief(x + 1.0f, y + 1.2f) - relief(x - 1.0f, y - 1.2f)) * 0.42f + grain * 0.5f, 0.0f, 1.0f);
						// The blocks glow, brightest in the middle of the streak, in patches.
						const float ember = edge * (0.22f + 0.78f * tread) * (1.0f - 0.55f * across * across) * std::clamp(0.72f + smear * 1.3f + grain * 0.8f, 0.0f, 1.0f);
						const std::size_t i = (static_cast<std::size_t>(iy) * Width + static_cast<std::size_t>(ix)) * 3;
						image[i] = Byte(rubber);
						image[i + 1] = Byte(ember);
						image[i + 2] = Byte(light);
					}
				});
			WriteTga(path, Width, Height, 3, image);
		}

		struct Vec
		{
			float X = 0.0f;
			float Y = 0.0f;
			float Z = 0.0f;

			Vec operator+(const Vec& o) const { return { X + o.X, Y + o.Y, Z + o.Z }; }

			Vec operator-(const Vec& o) const { return { X - o.X, Y - o.Y, Z - o.Z }; }

			Vec operator*(float s) const { return { X * s, Y * s, Z * s }; }
		};

		float Dot(const Vec& a, const Vec& b) { return a.X * b.X + a.Y * b.Y + a.Z * b.Z; }

		Vec Unit(const Vec& a) { return a * (1.0f / std::sqrt(std::max(Dot(a, a), 1e-12f))); }

		struct Surface
		{
			float Away = 0.0f;
			int Stuff = 0; // 0 rubber, 1 metal, 2 the disc behind.
		};

		// A wide slick-shouldered tyre on a five-spoke wheel; its axle is z.
		Surface Wheel(const Vec& p)
		{
			constexpr float Outer = 1.0f;
			constexpr float Rim = 0.66f;
			constexpr float Half = 0.36f;
			const float r = std::sqrt(p.X * p.X + p.Y * p.Y);
			const float angle = std::atan2(p.Y, p.X);
			const float z = std::abs(p.Z);
			// The carcass: a rounded ring with a belly in its side.
			const float dx = std::abs(r - (Outer + Rim) * 0.5f) - (Outer - Rim) * 0.5f + 0.09f;
			const float dz = z - Half + 0.09f - 0.025f * std::cos((r - 0.83f) * 9.0f);
			float rubber = std::sqrt(std::max(dx, 0.0f) * std::max(dx, 0.0f) + std::max(dz, 0.0f) * std::max(dz, 0.0f)) + std::min(std::max(dx, dz), 0.0f) - 0.09f;

			if (r > 0.9f)
			{
				const float ribs = std::min(std::abs(z - 0.11f), std::abs(z - 0.23f));
				const float turn = angle * 34.0f / 6.2831853f + z * 1.7f;
				const float block = std::abs(turn - std::round(turn)) * 6.2831853f / 34.0f * r;
				rubber = std::max(rubber, 0.022f - ribs);

				if (z > 0.12f)
				{
					rubber = std::max(rubber, std::min(0.013f - block, r - 0.955f));
				}
			}
			else if (r > 0.7f)
			{
				// Rings moulded into the sidewall.
				rubber += 0.004f * Engine::SmoothStep(0.6f, 1.0f, std::cos(r * 120.0f));
			}

			float metal = std::max(std::abs(r - 0.655f) - 0.028f, z - 0.33f);
			const float spoke = std::fmod(angle + 6.2831853f * 2.0f, 6.2831853f / 5.0f) - 3.14159265f / 5.0f;
			const float wide = 0.055f + 0.05f * r;
			const float split = std::abs(std::abs(spoke * r) - wide * 0.55f) - wide * 0.36f;
			const float face = std::abs(p.Z - (0.20f + 0.08f * r)) - 0.05f;
			metal = std::min(metal, std::max({ split, face, r - 0.655f }));
			metal = std::min(metal, std::max(r - 0.15f, std::abs(p.Z - 0.19f) - 0.075f));
			const float disc = std::max(r - 0.47f, std::abs(p.Z - 0.02f) - 0.03f);
			Surface found{ rubber * 0.8f, 0 };
			found = metal * 0.8f < found.Away ? Surface{ metal * 0.8f, 1 } : found;
			return disc < found.Away ? Surface{ disc, 2 } : found;
		}

		void Tyre(const std::filesystem::path& path)
		{
			constexpr int Size = 256;
			constexpr int Grid = 4;
			std::vector<std::uint8_t> image(static_cast<std::size_t>(Size) * Size * 4);
			// Turned a little to its right, so that the tread is seen, and from slightly above.
			const float yaw = 0.62f;
			const float pitch = 0.10f;
			const auto turn = [&](const Vec& p)
			{
				const Vec a{ p.X, p.Y * std::cos(pitch) - p.Z * std::sin(pitch), p.Y * std::sin(pitch) + p.Z * std::cos(pitch) };
				return Vec{ a.X * std::cos(yaw) - a.Z * std::sin(yaw), a.Y, a.X * std::sin(yaw) + a.Z * std::cos(yaw) };
			};
			const Vec key = turn(Unit({ -0.45f, 0.8f, 0.6f }));
			const Vec fire = turn(Unit({ 0.95f, -0.05f, 0.35f }));
			ForRows(Size,
				[&](int iy)
				{
					for (int ix = 0; ix < Size; ++ix)
					{
						Vec sum;
						float cover = 0.0f;

						for (int s = 0; s < Grid * Grid; ++s)
						{
							const float sx = (static_cast<float>(ix) + (static_cast<float>(s % Grid) + 0.5f) / Grid) / Size * 2.0f - 1.0f;
							const float sy = 1.0f - (static_cast<float>(iy) + (static_cast<float>(s / Grid) + 0.5f) / Grid) / Size * 2.0f;
							const Vec from = turn({ 0.0f, 0.0f, 6.0f });
							const Vec ray = turn(Unit({ sx * 1.16f, sy * 1.16f, -6.0f }));
							float along = 4.2f;
							Surface hit;

							for (int k = 0; k < 160 && along < 8.0f; ++k)
							{
								hit = Wheel(from + ray * along);

								if (hit.Away < 0.0008f)
								{
									break;
								}

								along += hit.Away;
							}

							if (hit.Away >= 0.0008f)
							{
								continue;
							}

							const Vec p = from + ray * along;
							constexpr float E = 0.0015f;
							const Vec n = Unit({ Wheel(p + Vec{ E, 0, 0 }).Away - Wheel(p - Vec{ E, 0, 0 }).Away, Wheel(p + Vec{ 0, E, 0 }).Away - Wheel(p - Vec{ 0, E, 0 }).Away,
								Wheel(p + Vec{ 0, 0, E }).Away - Wheel(p - Vec{ 0, 0, E }).Away });
							float open = 1.0f;

							for (int k = 1; k <= 5; ++k)
							{
								const float reach = 0.035f * static_cast<float>(k);
								open -= std::max(reach - Wheel(p + n * reach).Away, 0.0f) * 2.6f / static_cast<float>(k);
							}

							open = std::clamp(open, 0.08f, 1.0f);
							const auto lit = [&](const Vec& light)
							{
								float t = 0.02f;
								float seen = 1.0f;

								for (int k = 0; k < 48 && t < 1.8f; ++k)
								{
									const float d = Wheel(p + light * t).Away;
									seen = std::min(seen, 10.0f * d / t);
									t += std::max(d, 0.01f);
								}

								return std::max(Dot(n, light), 0.0f) * std::clamp(seen, 0.0f, 1.0f);
							};
							const Vec base = hit.Stuff == 0 ? Vec{ 0.022f, 0.021f, 0.021f } : hit.Stuff == 1 ? Vec{ 0.42f, 0.42f, 0.44f } : Vec{ 0.12f, 0.115f, 0.11f };
							const float shine = hit.Stuff == 0 ? 0.05f : 0.75f;
							const float tight = hit.Stuff == 0 ? 14.0f : 46.0f;
							const Vec eye = ray * -1.0f;
							const auto gloss = [&](const Vec& light) { return std::pow(std::max(Dot(n, Unit(light + eye)), 0.0f), tight) * shine; };
							const float day = lit(key);
							const float flame = lit(fire);
							const float edge = std::pow(1.0f - std::max(Dot(n, eye), 0.0f), 4.0f) * open;
							const Vec white{ 1.0f, 0.97f, 0.92f };
							const Vec orange{ 1.0f, 0.42f, 0.10f };
							Vec c = base * (0.55f * open);
							c = c + Vec{ base.X * white.X, base.Y * white.Y, base.Z * white.Z } * (day * 1.7f) + white * (day > 0.0f ? gloss(key) * 1.3f * day : 0.0f);
							c = c + Vec{ base.X * orange.X, base.Y * orange.Y, base.Z * orange.Z } * (flame * 1.7f) + orange * (gloss(fire) * 1.1f * flame);
							c = c + white * (edge * (hit.Stuff == 0 ? 0.035f : 0.2f));
							sum = sum + c;
							cover += 1.0f;
						}

						const std::size_t i = (static_cast<std::size_t>(iy) * Size + static_cast<std::size_t>(ix)) * 4;
						const auto encode = [](float v) { v = v / (1.0f + v * 0.35f); return std::pow(std::clamp(v, 0.0f, 1.0f), 1.0f / 2.2f); };
						const float share = 1.0f / std::max(cover, 1.0f);
						image[i] = Byte(encode(sum.X * share));
						image[i + 1] = Byte(encode(sum.Y * share));
						image[i + 2] = Byte(encode(sum.Z * share));
						image[i + 3] = Byte(cover / (Grid * Grid));
					}
				});
			WriteTga(path, Size, Size, 4, image);
		}

	} // namespace

	void BakeBoostFire(const std::filesystem::path& folder)
	{
		std::filesystem::create_directories(folder);
		Streak(folder / "boost_streak.tga");
		Tyre(folder / "boost_tyre.tga");
		Fire(folder / "boost_fire.tga");
	}

} // namespace Racing

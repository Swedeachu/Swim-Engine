#include "Tools/Bake/Bake.h"

#include "Engine/Runtime/Procedural/SurfaceTextures.h"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <span>
#include <stdexcept>
#include <vector>

// The pictures of the HUD and the menus. All of them are premultiplied (a colour already times its
// alpha), as the UI draws them.
namespace TakedownRush::Bake
{

	namespace
	{

		using Engine::Procedural::TextureImage;

		Swim::Tooling::Image Whole(int width, int height, std::vector<std::uint8_t> pixels)
		{
			return { static_cast<std::uint32_t>(width), static_cast<std::uint32_t>(height), std::move(pixels) };
		}

		float Hash(int x, int y)
		{
			std::uint32_t h = static_cast<std::uint32_t>(x) * 374761393u + static_cast<std::uint32_t>(y) * 668265263u;
			h = (h ^ (h >> 13)) * 1274126177u;
			return static_cast<float>((h ^ (h >> 16)) & 0xffffu) / 65535.0f;
		}

		// A worn, dot-matrix dark panel (premultiplied RGBA): fine horizontal bars, specks and
		// scratches, like the HUD strips of the PS2-era Burnout games.
		Swim::Tooling::Image Grunge(int w, int h)
		{
			std::vector<std::uint8_t> pixels(static_cast<std::size_t>(w * h * 4));

			for (int y = 0; y < h; ++y)
			{
				for (int x = 0; x < w; ++x)
				{
					float v = 0.07f + ((y % 3) == 0 ? 0.035f : 0.0f) + ((x + y) % 4 == 0 ? 0.012f : 0.0f);
					v += (Hash(x, y) - 0.5f) * 0.05f;
					v += Hash(x / 7, y / 3 + 91) > 0.93f ? 0.06f : 0.0f; // Specks.
					v += (Hash(x / 23, 7) > 0.8f && std::abs(y - static_cast<int>(Hash(x / 23, 3) * h)) < 1) ? 0.08f : 0.0f; // Scratches.
					const float alpha = std::clamp(0.8f + (Hash(x / 5, y / 5 + 17) - 0.5f) * 0.12f, 0.0f, 1.0f);
					const float c = std::clamp(v, 0.0f, 1.0f);
					auto* p = &pixels[static_cast<std::size_t>((y * w + x) * 4)];
					p[0] = static_cast<std::uint8_t>(c * 1.05f * alpha * 255.0f);
					p[1] = static_cast<std::uint8_t>(c * 0.98f * alpha * 255.0f);
					p[2] = static_cast<std::uint8_t>(c * 0.88f * alpha * 255.0f);
					p[3] = static_cast<std::uint8_t>(alpha * 255.0f);
				}
			}

			return Whole(w, h, std::move(pixels));
		}

		// Diagonal yellow and black hazard stripes, worn at the edges (premultiplied RGBA).
		Swim::Tooling::Image Hazard(int w, int h)
		{
			std::vector<std::uint8_t> pixels(static_cast<std::size_t>(w * h * 4));

			for (int y = 0; y < h; ++y)
			{
				for (int x = 0; x < w; ++x)
				{
					const bool yellow = ((x + y) / 16) % 2 == 0;
					const float wear = Hash(x / 2, y / 2) > 0.9f ? 0.55f : 1.0f;
					const float shade = 0.85f + 0.15f * Hash(x / 9, y / 9 + 5);
					auto* p = &pixels[static_cast<std::size_t>((y * w + x) * 4)];
					p[0] = static_cast<std::uint8_t>((yellow ? 0.98f * wear : 0.06f) * shade * 255.0f);
					p[1] = static_cast<std::uint8_t>((yellow ? 0.76f * wear : 0.055f) * shade * 255.0f);
					p[2] = static_cast<std::uint8_t>((yellow ? 0.08f : 0.05f) * shade * 255.0f);
					p[3] = 255;
				}
			}

			return Whole(w, h, std::move(pixels));
		}

		// A down-pointing triangle, bright blue with a dark rim and a lighter top edge.
		Swim::Tooling::Image Marker(int size)
		{
			std::vector<std::uint8_t> pixels(static_cast<std::size_t>(size * size * 4), 0);

			for (int y = 0; y < size; ++y)
			{
				for (int x = 0; x < size; ++x)
				{
					// Triangle: top edge at y=0.1, point at y=0.9; half width shrinks downwards.
					const float u = (static_cast<float>(x) + 0.5f) / static_cast<float>(size) - 0.5f;
					const float v = (static_cast<float>(y) + 0.5f) / static_cast<float>(size);
					const float half = 0.45f * (0.9f - v) / 0.8f;
					const float inside = std::min({ v - 0.1f, 0.9f - v, half - std::abs(u) });

					if (inside < -0.03f)
					{
						continue;
					}

					auto* p = &pixels[static_cast<std::size_t>((y * size + x) * 4)];
					const bool rim = inside < 0.03f;
					const float light = 1.0f - 0.5f * (v - 0.1f) / 0.8f;
					p[0] = static_cast<std::uint8_t>(rim ? 8 : 40 * light);
					p[1] = static_cast<std::uint8_t>(rim ? 14 : 120 * light + 40);
					p[2] = static_cast<std::uint8_t>(rim ? 40 : 255);
					p[3] = static_cast<std::uint8_t>(rim ? 230 : 255);
				}
			}

			return Whole(size, size, std::move(pixels));
		}

		// A yellow diamond road sign with a black border and a crash pictogram: two car blocks
		// meeting under a jagged burst.
		Swim::Tooling::Image Sign(int size)
		{
			std::vector<std::uint8_t> pixels(static_cast<std::size_t>(size * size * 4), 0);
			const float s = static_cast<float>(size);

			for (int y = 0; y < size; ++y)
			{
				for (int x = 0; x < size; ++x)
				{
					const float u = (static_cast<float>(x) + 0.5f) / s - 0.5f;
					const float v = (static_cast<float>(y) + 0.5f) / s - 0.5f;
					const float diamond = std::abs(u) + std::abs(v);

					if (diamond > 0.49f)
					{
						continue;
					}

					auto* p = &pixels[static_cast<std::size_t>((y * size + x) * 4)];
					float r = 0.98f, g = 0.74f, b = 0.06f;

					if (diamond > 0.43f || (diamond > 0.38f && diamond < 0.405f))
					{
						r = g = b = 0.04f; // Border and inner rule.
					}
					else
					{
						// Cars: two blocks nose to nose; burst above where they meet.
						const bool left = u > -0.27f && u < -0.03f && v > 0.02f && v < 0.13f;
						const bool right = u > 0.03f && u < 0.27f && v > 0.02f && v < 0.13f;
						const bool roofs = (u > -0.21f && u < -0.09f && v > -0.04f && v < 0.03f) || (u > 0.09f && u < 0.21f && v > -0.04f && v < 0.03f);
						const float a = std::atan2(v + 0.1f, u);
						const float burst = 0.1f + 0.05f * std::abs(std::sin(a * 4.0f));
						const bool star = std::sqrt(u * u + (v + 0.1f) * (v + 0.1f)) < burst && v < 0.0f;

						if (left || right || roofs)
						{
							r = g = b = 0.05f;
						}
						else if (star)
						{
							r = 0.95f;
							g = 0.25f;
							b = 0.05f;
						}

						// Worn print.
						const float wear = Hash(x / 3, y / 3) > 0.93f ? 0.75f : 1.0f;
						r *= wear;
						g *= wear;
						b *= wear;
					}

					p[0] = static_cast<std::uint8_t>(r * 255.0f);
					p[1] = static_cast<std::uint8_t>(g * 255.0f);
					p[2] = static_cast<std::uint8_t>(b * 255.0f);
					p[3] = 255;
				}
			}

			return Whole(size, size, std::move(pixels));
		}

		std::uint8_t Encode(float linear)
		{
			const float v = std::clamp(linear, 0.0f, 1.0f);
			return static_cast<std::uint8_t>((v < 0.0031308f ? v * 12.92f : 1.055f * std::pow(v, 1.0f / 2.4f) - 0.055f) * 255.0f + 0.5f);
		}

		// Three numbers a pixel, as TakedownRushBoostFire leaves them, into a colour.
		template <typename Colour>
		Swim::Tooling::Image Paint(const std::filesystem::path& file, Colour colour)
		{
			std::ifstream stream(file, std::ios::binary);
			const std::vector<char> bytes((std::istreambuf_iterator<char>(stream)), std::istreambuf_iterator<char>());
			TextureImage from;

			if (!Engine::Procedural::ReadTga(std::as_bytes(std::span(bytes)), from))
			{
				throw std::runtime_error("cannot read " + file.filename().string() + ": run TakedownRushBoostFire");
			}

			std::vector<std::uint8_t> pixels(from.Pixels.size());

			for (std::size_t i = 0; i + 3 < pixels.size(); i += 4)
			{
				const glm::vec4 c = colour(glm::vec4(from.Pixels[i], from.Pixels[i + 1], from.Pixels[i + 2], from.Pixels[i + 3]) / 255.0f);
				pixels[i] = Encode(c.r);
				pixels[i + 1] = Encode(c.g);
				pixels[i + 2] = Encode(c.b);
				pixels[i + 3] = static_cast<std::uint8_t>(std::clamp(c.a, 0.0f, 1.0f) * 255.0f + 0.5f);
			}

			return Whole(from.Width, from.Height, std::move(pixels));
		}

		// Light that saturates channel by channel, as film does: deep at the tips, near white inside.
		glm::vec4 Glow(float light, const glm::vec3& strength, const glm::vec3& more, float cover)
		{
			const glm::vec3 c = glm::vec3(1.0f) - glm::exp(-(strength * light + more));
			// Bright fire hides what is behind it, or it would vanish against the sky.
			return { c, std::max(cover * 0.45f, std::max({ c.r, c.g, c.b }) * 0.94f) };
		}

		// 40 frames, one under the other.
		glm::vec4 Fire(const glm::vec4& p, const glm::vec3& soot, const glm::vec3& zone)
		{
			return Glow(std::pow(p.r * p.r * 4.0f, 1.7f) * 1.15f, soot, zone * (p.g * p.g * 4.0f), p.b);
		}

		glm::vec4 Ember(const glm::vec4& p, const glm::vec3& strength)
		{
			const glm::vec4 c = Glow(p.g * p.g * 1.6f + p.g * 0.12f, strength, glm::vec3(0.0f), 0.0f);
			return glm::vec4(glm::vec3(c) * p.r, c.a * p.r);
		}

	} // namespace

	void AddHud(Swim::AssetBaker::Baker& baker)
	{
		baker.AddPicture("Textures/Hud/Marker.png", [] { return Marker(64); });
		baker.AddPicture("Textures/Hud/Sign.png", [] { return Sign(128); });
		baker.AddPicture("Textures/Hud/Grunge.png", [] { return Grunge(256, 64); });
		baker.AddPicture("Textures/Hud/Hazard.png", [] { return Hazard(128, 32); });

		const std::filesystem::path baked = baker.GetAssets().parent_path() / "Tools" / "BoostFire" / "Baked";
		const auto fire = baked / "boost_fire.tga";
		const auto streak = baked / "boost_streak.tga";
		const auto tyre = baked / "boost_tyre.tga";
		baker.AddPicture("Textures/Hud/BoostFire.png", [fire] { return Paint(fire, [](const glm::vec4& p) { return Fire(p, { 4.4f, 0.84f, 0.08f }, { 0.02f, 0.03f, 0.05f }); }); });
		baker.AddPicture("Textures/Hud/BoostFireBlue.png", [fire] { return Paint(fire, [](const glm::vec4& p) { return Fire(p, { 0.34f, 1.35f, 4.8f }, { 0.10f, 0.35f, 1.6f }); }); });
		baker.AddPicture("Textures/Hud/BoostEmber.png", [streak] { return Paint(streak, [](const glm::vec4& p) { return Ember(p, { 3.2f, 0.36f, 0.02f }); }); });
		baker.AddPicture("Textures/Hud/BoostEmberBlue.png", [streak] { return Paint(streak, [](const glm::vec4& p) { return Ember(p, { 0.12f, 0.62f, 3.2f }); }); });
		baker.AddPicture("Textures/Hud/BoostStreak.png",
			[streak]
			{
				return Paint(streak,
					[](const glm::vec4& p)
					{
						// Black rubber with the light along its edges, so that it is seen on dark roads too.
						const float a = p.r * 0.93f;
						return glm::vec4(glm::vec3(0.012f + 0.085f * std::pow(p.b, 3.0f)) * a, a);
					});
			});
		baker.AddPicture("Textures/Hud/BoostTyre.png", [tyre] { return Paint(tyre, [](const glm::vec4& p) { return glm::vec4(glm::pow(glm::vec3(p), glm::vec3(2.2f)) * p.a, p.a); }); });
	}

} // namespace TakedownRush::Bake

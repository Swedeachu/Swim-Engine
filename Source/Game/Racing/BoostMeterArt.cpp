#include "Game/Racing/BoostMeter.h"

#include "Engine/Systems/Renderer/Runtime/MeshLibrary.h"
#include "Game/Racing/RacingTextures.h"
#include "Game/Racing/RacingWork.h"

#include <algorithm>
#include <cmath>

// The bakes in colour (the meter that shows them: BoostMeter.cpp).
namespace Game::Racing
{

	namespace
	{

		constexpr int FireWidth = 640;
		constexpr int FireHeight = 144;

		std::uint8_t Encode(float linear)
		{
			const float v = std::clamp(linear, 0.0f, 1.0f);
			return static_cast<std::uint8_t>((v < 0.0031308f ? v * 12.92f : 1.055f * std::pow(v, 1.0f / 2.4f) - 0.055f) * 255.0f + 0.5f);
		}

		// Three numbers of the bake into a premultiplied colour.
		template <typename Colour>
		PreparedPicture Paint(const char* name, const TextureImage& from, Colour colour)
		{
			std::vector<std::uint8_t> pixels(from.Pixels.size());
			constexpr int Rows = 64;
			ForEachTask((from.Height + Rows - 1) / Rows,
				[&](int batch)
				{
					for (int y = batch * Rows; y < std::min(from.Height, (batch + 1) * Rows); ++y)
					{
						for (int x = 0; x < from.Width; ++x)
						{
							const std::size_t i = static_cast<std::size_t>(y * from.Width + x) * 4;
							const glm::vec4 c = colour(glm::vec4(from.Pixels[i], from.Pixels[i + 1], from.Pixels[i + 2], from.Pixels[i + 3]) / 255.0f);
							pixels[i] = Encode(c.r);
							pixels[i + 1] = Encode(c.g);
							pixels[i + 2] = Encode(c.b);
							pixels[i + 3] = static_cast<std::uint8_t>(std::clamp(c.a, 0.0f, 1.0f) * 255.0f + 0.5f);
						}
					}
				});
			return { name, Engine::MakeTextureAsset(static_cast<std::uint32_t>(from.Width), static_cast<std::uint32_t>(from.Height), pixels, true, false) };
		}

		// Light that saturates channel by channel, as film does: deep at the tips, near white inside.
		glm::vec4 Glow(float light, const glm::vec3& strength, const glm::vec3& more, float cover)
		{
			const glm::vec3 c = glm::vec3(1.0f) - glm::exp(-(strength * light + more));
			// Bright fire hides what is behind it, or it would vanish against the sky.
			return { c, std::max(cover * 0.45f, std::max({ c.r, c.g, c.b }) * 0.94f) };
		}

	} // namespace

	std::vector<PreparedPicture> PrepareBoostMeter(const std::filesystem::path& textures)
	{
		std::vector<PreparedPicture> out;
		TextureImage image;

		if (ReadTga(textures / "boost_fire.tga", image) && image.Width == FireWidth && image.Height % FireHeight == 0)
		{
			const auto fire = [](const glm::vec4& p, const glm::vec3& soot, const glm::vec3& zone) { return Glow(std::pow(p.r * p.r * 4.0f, 1.7f) * 1.15f, soot, zone * (p.g * p.g * 4.0f), p.b); };
			out.push_back(Paint("Racing/BoostFire", image, [&](const glm::vec4& p) { return fire(p, { 4.4f, 0.84f, 0.08f }, { 0.02f, 0.03f, 0.05f }); }));
			out.push_back(Paint("Racing/BoostFireBlue", image, [&](const glm::vec4& p) { return fire(p, { 0.34f, 1.35f, 4.8f }, { 0.10f, 0.35f, 1.6f }); }));
		}

		if (ReadTga(textures / "boost_streak.tga", image))
		{
			out.push_back(Paint("Racing/BoostStreak", image,
				[](const glm::vec4& p)
				{
					// Black rubber with the light along its edges, so that it is seen on dark roads too.
					const float a = p.r * 0.93f;
					return glm::vec4(glm::vec3(0.012f + 0.085f * std::pow(p.b, 3.0f)) * a, a);
				}));
			const auto ember = [](const glm::vec4& p, const glm::vec3& strength)
			{
				const glm::vec4 c = Glow(p.g * p.g * 1.6f + p.g * 0.12f, strength, glm::vec3(0.0f), 0.0f);
				return glm::vec4(glm::vec3(c) * p.r, c.a * p.r);
			};
			out.push_back(Paint("Racing/BoostEmber", image, [&](const glm::vec4& p) { return ember(p, { 3.2f, 0.36f, 0.02f }); }));
			out.push_back(Paint("Racing/BoostEmberBlue", image, [&](const glm::vec4& p) { return ember(p, { 0.12f, 0.62f, 3.2f }); }));
		}

		if (ReadTga(textures / "boost_tyre.tga", image))
		{
			out.push_back(Paint("Racing/BoostTyre", image, [](const glm::vec4& p) { return glm::vec4(glm::pow(glm::vec3(p), glm::vec3(2.2f)) * p.a, p.a); }));
		}

		return out;
	}

} // namespace Game::Racing

#include "Game/Racing/RaceFonts.h"

#include "Engine/Runtime/UiRuntime.h"
#include "Engine/Systems/Renderer/Runtime/MeshLibrary.h"
#include "Engine/Systems/Text/FontCollection.h"
#include "Engine/Systems/Text/FontFace.h"
#include "Engine/Systems/UI/Widgets/UiBasicWidgets.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <span>
#include <vector>

namespace Game::Racing
{

	namespace
	{

		using Face = std::shared_ptr<const Swim::Text::FontFace>;
		using Collection = std::shared_ptr<const Swim::Text::FontCollection>;

		std::filesystem::path SystemFonts()
		{
#ifdef _WIN32
			if (const char* windows = std::getenv("WINDIR"))
			{
				return std::filesystem::path(windows) / "Fonts";
			}

			return "C:/Windows/Fonts";
#else
			return "/usr/share/fonts/truetype/msttcorefonts";
#endif
		}

		Face Load(const char* file)
		{
			std::ifstream stream(SystemFonts() / file, std::ios::binary);

			if (!stream)
			{
				return nullptr;
			}

			std::vector<char> bytes((std::istreambuf_iterator<char>(stream)), std::istreambuf_iterator<char>());

			try
			{
				return std::make_shared<Swim::Text::FontFace>(std::as_bytes(std::span(bytes)));
			}
			catch (...)
			{
				return nullptr;
			}
		}

		// The first face found, then the engine's fonts behind it for any missing glyph.
		Collection Pick(std::initializer_list<const char*> files, const Collection& fallback)
		{
			for (const char* file : files)
			{
				if (Face face = Load(file))
				{
					std::vector<Face> faces{ face };

					for (std::uint32_t i = 0; fallback && i < fallback->GetCount(); ++i)
					{
						faces.push_back(fallback->GetFace(i));
					}

					return std::make_shared<const Swim::Text::FontCollection>(std::move(faces));
				}
			}

			return fallback;
		}

		float Hash(int x, int y)
		{
			std::uint32_t h = static_cast<std::uint32_t>(x) * 374761393u + static_cast<std::uint32_t>(y) * 668265263u;
			h = (h ^ (h >> 13)) * 1274126177u;
			return static_cast<float>((h ^ (h >> 16)) & 0xffffu) / 65535.0f;
		}

		// A worn, dot-matrix dark panel (premultiplied RGBA): fine horizontal bars, specks and
		// scratches, like the HUD strips of the PS2-era Burnout games.
		std::vector<std::uint8_t> GrungePixels(int w, int h)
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

			return pixels;
		}

		// Licking flames, FlameFrameCount frames stacked top to bottom (premultiplied RGBA). The
		// phase loops, so cycling the frames gives an endless burn.
		std::vector<std::uint8_t> FlamePixels(int w, int frameHeight)
		{
			const int h = frameHeight * FlameFrameCount;
			std::vector<std::uint8_t> pixels(static_cast<std::size_t>(w * h * 4), 0);
			constexpr float Tau = 6.2831853f;

			// Tongues of flame rising off the bar's top edge: each column's height is a few
			// travelling waves (whole cycles across the width and the frames, so it loops),
			// the tongues sway as they rise, and the gaps between them are clear.
			for (int f = 0; f < FlameFrameCount; ++f)
			{
				const float t = static_cast<float>(f) / FlameFrameCount * Tau;

				for (int yy = 0; yy < frameHeight; ++yy)
				{
					const float up = 1.0f - static_cast<float>(yy) / static_cast<float>(frameHeight - 1); // 0 at the base.

					for (int x = 0; x < w; ++x)
					{
						const float u = (static_cast<float>(x) + 5.0f * std::sin(up * 5.0f - 2.0f * t)) / static_cast<float>(w);
						const float height = std::clamp(0.42f + 0.3f * std::sin(Tau * 7.0f * u + t) + 0.22f * std::sin(Tau * 13.0f * u - 2.0f * t + 1.3f) +
								0.14f * std::sin(Tau * 23.0f * u + 3.0f * t) + (Hash(x, yy + f * 977) - 0.5f) * 0.05f,
							0.1f, 1.0f);
						const float i = std::pow(std::clamp(1.0f - up / height, 0.0f, 1.0f), 0.8f);
						float r, g, b;

						if (i > 0.75f)
						{
							const float k = (i - 0.75f) / 0.25f;
							r = 1.0f, g = 0.78f + 0.17f * k, b = 0.25f + 0.35f * k;
						}
						else if (i > 0.4f)
						{
							const float k = (i - 0.4f) / 0.35f;
							r = 1.0f, g = 0.38f + 0.4f * k, b = 0.04f + 0.21f * k;
						}
						else
						{
							const float k = i / 0.4f;
							r = 0.7f + 0.3f * k, g = 0.1f + 0.28f * k, b = 0.02f * k;
						}

						const float alpha = std::clamp(i / 0.3f, 0.0f, 1.0f) * (0.88f + 0.12f * Hash(x * 3 + 1, yy + f * 131));
						auto* p = &pixels[static_cast<std::size_t>(((f * frameHeight + yy) * w + x) * 4)];
						p[0] = static_cast<std::uint8_t>(r * alpha * 255.0f);
						p[1] = static_cast<std::uint8_t>(g * alpha * 255.0f);
						p[2] = static_cast<std::uint8_t>(b * alpha * 255.0f);
						p[3] = static_cast<std::uint8_t>(alpha * 255.0f);
					}
				}
			}

			return pixels;
		}

		// Diagonal yellow and black hazard stripes, worn at the edges (premultiplied RGBA).
		std::vector<std::uint8_t> HazardPixels(int w, int h)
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

			return pixels;
		}

		// A down-pointing triangle, bright blue with a dark rim and a lighter top edge.
		std::vector<std::uint8_t> MarkerPixels(int size)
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

			return pixels;
		}

		// A yellow diamond road sign with a black border and a crash pictogram: two car blocks
		// meeting under a jagged burst.
		std::vector<std::uint8_t> SignPixels(int size)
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

			return pixels;
		}

	} // namespace

	void EnsureRaceArt(Engine::MeshLibrary& meshes)
	{
		if (!meshes.FindTexture(MarkerTextureName))
		{
			meshes.RegisterTexture(MarkerTextureName, 64, 64, MarkerPixels(64), true, false);
		}

		if (!meshes.FindTexture(SignTextureName))
		{
			meshes.RegisterTexture(SignTextureName, 128, 128, SignPixels(128), true, false);
		}

		if (!meshes.FindTexture(GrungeTextureName))
		{
			meshes.RegisterTexture(GrungeTextureName, 256, 64, GrungePixels(256, 64), true, false);
		}

		if (!meshes.FindTexture(FlameTextureName))
		{
			meshes.RegisterTexture(FlameTextureName, 256, 64 * FlameFrameCount, FlamePixels(256, 64), true, false);
		}

		if (!meshes.FindTexture(HazardTextureName))
		{
			meshes.RegisterTexture(HazardTextureName, 128, 32, HazardPixels(128, 32), true, false);
		}
	}

	const RaceFontSet& RaceFonts(const Engine::UiRuntime& ui)
	{
		static RaceFontSet set;
		static bool loaded = false;

		if (!loaded)
		{
			loaded = true;
			set.Display = Pick({ "impact.ttf", "IMPACT.TTF" }, ui.GetBoldFonts());
			set.Label = Pick({ "ARIALNBI.TTF", "arialnbi.ttf", "arialbi.ttf" }, ui.GetBoldFonts());
			set.Small = Pick({ "ARIALNB.TTF", "arialnb.ttf", "arialbd.ttf" }, ui.GetBoldFonts());
		}

		return set;
	}

	Swim::UI::UiTextOptions ArcadeTextOptions(bool italic, bool shadow)
	{
		using namespace Swim::UI;
		UiTextOptions options;
		UiTextFormat format = UiTextFormat::None;

		if (italic)
		{
			format = format | UiTextFormat::Italic;
		}

		if (shadow)
		{
			format = format | UiTextFormat::Shadow;
		}

		if (format != UiTextFormat::None)
		{
			UiTextStyleSpan span;
			span.Format = format;
			options.Styles.push_back(span);
		}

		options.Shadow.Offset = { 1.1f, 1.1f };
		options.Shadow.Color = { 0.0f, 0.0f, 0.0f, 0.9f };
		options.Shadow.MultiplyTextColor = false;
		return options;
	}

	Swim::UI::UiNodeId ArcadeLabel(Swim::UI::UiDocument& document, Swim::UI::UiNodeId parent, const std::shared_ptr<const Swim::Text::FontCollection>& fonts,
		const std::string& text, float size, const Swim::UI::UiStyle& style, bool italic, bool shadow)
	{
		const auto node = Swim::UI::CreateLabel(document, parent, fonts, text, size, style);
		document.SetText(node, fonts, text, size, ArcadeTextOptions(italic, shadow));
		return node;
	}

	void SetArcadeText(Swim::UI::UiDocument& document, Swim::UI::UiNodeId node, const std::string& text,
		const std::shared_ptr<const Swim::Text::FontCollection>& fonts, float size, bool italic, bool shadow)
	{
		if (!document.Contains(node) || !fonts || document.GetText(node) == text)
		{
			return;
		}

		document.SetText(node, fonts, text, size, ArcadeTextOptions(italic, shadow));
	}

} // namespace Game::Racing

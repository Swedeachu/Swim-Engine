#include "Ui/StrikersKit.h"

#include "Engine/Runtime/UiRuntime.h"
#include "Engine/Systems/Renderer/Runtime/RenderServices.h"
#include "Engine/Systems/Scene/Scene.h"
#include "Engine/Systems/Text/FontCollection.h"
#include "Engine/Systems/Text/FontFace.h"
#include "Engine/Systems/UI/Widgets/UiBasicWidgets.h"
#include "StrikersAudio.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <span>

namespace SuperStrikers::Kit
{

	using namespace Swim::UI;

	namespace
	{

		using Font = std::shared_ptr<const Swim::Text::FontFace>;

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

		// The full stop of one of the fonts, one round line without a corner, makes the engine's glyph
		// generator give up. It gets twelve corners nobody will see; other fonts are left as they are.
		void MendFullStop(std::vector<char>& font)
		{
			constexpr std::array<std::uint8_t, 12> Broken = { 0, 1, 0, 119, 0xff, 0xe1, 1, 0xc5, 1, 0x2d, 0, 11 }; // One contour, its bounds, its last point.
			constexpr std::array<std::array<std::int16_t, 2>, 12> Dot = { { { 117, 135 }, { 140, 219 }, { 201, 280 }, { 285, 303 }, { 369, 280 }, { 430, 219 }, { 453, 135 }, { 430, 51 }, { 369, -10 }, { 285, -33 }, { 201, -10 }, { 140, 51 } } };
			const auto at = std::search(font.begin(), font.end(), Broken.begin(), Broken.end(), [](char a, std::uint8_t b) { return static_cast<std::uint8_t>(a) == b; });

			if (font.end() - at < 84)
			{
				return;
			}

			auto out = at + Broken.size();
			const auto put = [&out](int value)
			{
				*out++ = static_cast<char>(static_cast<std::uint16_t>(value) >> 8);
				*out++ = static_cast<char>(value & 0xff);
			};
			put(0); // No instructions.

			for (std::size_t i = 0; i < Dot.size(); ++i)
			{
				*out++ = 1; // Straight on to the next.
			}

			for (const std::size_t axis : { std::size_t{ 0 }, std::size_t{ 1 } })
			{
				for (std::size_t i = 0; i < Dot.size(); ++i)
				{
					put(Dot[i][axis] - (i > 0 ? Dot[i - 1][axis] : 0));
				}
			}
		}

		Font Load(const char* file)
		{
			std::ifstream stream(SystemFonts() / file, std::ios::binary);

			if (!stream)
			{
				return nullptr;
			}

			std::vector<char> bytes((std::istreambuf_iterator<char>(stream)), std::istreambuf_iterator<char>());
			MendFullStop(bytes);

			try
			{
				return std::make_shared<Swim::Text::FontFace>(std::as_bytes(std::span(bytes)));
			}
			catch (...)
			{
				return nullptr;
			}
		}

		// The first of them that is there, with the engine's own behind it for what it lacks.
		Fonts::Collection Pick(std::initializer_list<const char*> files, const Fonts::Collection& fallback)
		{
			for (const char* file : files)
			{
				if (Font face = Load(file))
				{
					std::vector<Font> faces{ face };

					for (std::uint32_t i = 0; fallback && i < fallback->GetCount(); ++i)
					{
						faces.push_back(fallback->GetFace(i));
					}

					return std::make_shared<const Swim::Text::FontCollection>(std::move(faces));
				}
			}

			return fallback;
		}

		float Distance(std::uint32_t a, std::uint32_t b)
		{
			float sum = 0.0f;

			for (const int shift : { 16, 8, 0 })
			{
				const float d = (static_cast<float>((a >> shift) & 0xffu) - static_cast<float>((b >> shift) & 0xffu)) / 255.0f;
				sum += d * d;
			}

			return std::sqrt(sum);
		}

	} // namespace

	const Fonts& GetFonts(const Engine::UiRuntime& ui)
	{
		static Fonts fonts;

		if (!fonts.Display)
		{
			fonts.Display = Pick({ "HATTEN.TTF", "impact.ttf", "Impact.ttf" }, ui.GetBoldFonts());
			fonts.Label = Pick({ "TCCEB.TTF", "ARIALNB.TTF", "arialbd.ttf", "Arial_Bold.ttf" }, ui.GetBoldFonts());
			fonts.Small = Pick({ "ARIALNB.TTF", "arialbd.ttf", "Arial_Bold.ttf" }, ui.GetBoldFonts());
		}

		return fonts;
	}

	std::uint32_t Hex(const glm::vec3& srgb)
	{
		const auto part = [](float v) { return static_cast<std::uint32_t>(std::clamp(v, 0.0f, 1.0f) * 255.0f + 0.5f); };
		return (part(srgb.x) << 16) | (part(srgb.y) << 8) | part(srgb.z);
	}

	std::uint32_t Mix(std::uint32_t a, std::uint32_t b, float t)
	{
		std::uint32_t out = 0;

		for (const int shift : { 16, 8, 0 })
		{
			const float from = static_cast<float>((a >> shift) & 0xffu);
			const float to = static_cast<float>((b >> shift) & 0xffu);
			out |= static_cast<std::uint32_t>(from + (to - from) * std::clamp(t, 0.0f, 1.0f) + 0.5f) << shift;
		}

		return out;
	}

	float Brightness(std::uint32_t colour)
	{
		return (0.299f * static_cast<float>((colour >> 16) & 0xffu) + 0.587f * static_cast<float>((colour >> 8) & 0xffu) + 0.114f * static_cast<float>(colour & 0xffu)) / 255.0f;
	}

	std::uint32_t TeamColour(int team)
	{
		const TeamInfo& info = GetTeam(team);
		const std::uint32_t primary = Hex(info.Primary);
		// The night-coloured shirts take some of their glow along, or they would sink into the page.
		const float light = Brightness(primary);
		return light >= 0.36f ? primary : Mix(primary, Hex(info.Accent), (0.36f - light) * 1.7f + 0.1f);
	}

	std::uint32_t OnColour(std::uint32_t colour) { return Brightness(colour) > 0.52f ? Ink : Paper; }

	std::array<std::uint32_t, 2> MatchColours(int home, int away)
	{
		const std::uint32_t a = TeamColour(home);
		std::uint32_t b = TeamColour(away);

		if (Distance(a, b) < 0.38f)
		{
			const TeamInfo& info = GetTeam(away);
			const std::uint32_t other = Hex(info.Secondary);
			b = Brightness(other) > 0.4f && Distance(a, other) > 0.38f ? other : Mix(Hex(info.Accent), Brightness(a) > 0.5f ? Ink : Paper, 0.45f);
		}

		return { a, b };
	}

	std::array<std::uint32_t, 2> CrestColours(int team)
	{
		const std::uint32_t shield = Hex(GetTeam(team).Primary);
		const std::uint32_t second = Hex(GetTeam(team).Secondary);
		// The second colour where it stands out against the first, paper or ink where it does not.
		return { shield, Distance(shield, second) > 0.55f ? second : OnColour(shield) };
	}

	std::string Upper(std::string text)
	{
		std::transform(text.begin(), text.end(), text.begin(), [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
		return text;
	}

	std::string Number(float value, int decimals)
	{
		char text[32];
		std::snprintf(text, sizeof(text), "%.*f", decimals, static_cast<double>(value));
		return text;
	}

	std::string Minute(float minute)
	{
		const int whole = static_cast<int>(minute) + 1;
		return whole > 90 ? "90+" + std::to_string(whole - 90) + "'" : std::to_string(whole) + "'";
	}

	Style Pin(float anchorX, float anchorY, float pivotX, float pivotY, float x, float y)
	{
		Style style;
		style.Absolute = true;
		style.AnchorMin = style.AnchorMax = { anchorX, anchorY };
		style.Pivot = { pivotX, pivotY };
		style.Offset = { x, y };
		return style;
	}

	Style At(float x, float y, float width, float height)
	{
		Style style = Pin(0, 0, 0, 0, x, y);

		if (width > 0.0f)
		{
			style.Width = UiLength::Pixels(width);
		}

		if (height > 0.0f)
		{
			style.Height = UiLength::Pixels(height);
		}

		return style;
	}

	Style Fill()
	{
		Style style;
		style.Absolute = true;
		style.AnchorMin = { 0.0f, 0.0f };
		style.AnchorMax = { 1.0f, 1.0f };
		return style;
	}

	Style RowOf(float gap)
	{
		Style style;
		style.Flow = UiFlow::Row;
		style.AlignItems = UiAlign::Center;
		style.Gap = gap;
		return style;
	}

	void PlayUi(Engine::Scene& scene, const char* name)
	{
		StrikersAudio::PlayUi(scene.GetAudio(), name);
	}

	// --- The sheet. -------------------------------------------------------------------------

	void Sheet::Use(Engine::UiRuntime& ui, std::shared_ptr<UiDocument> page)
	{
		Reset();
		fonts = &GetFonts(ui);
		Art::Check(ui);
		document = std::move(page);
	}

	void Sheet::Reset()
	{
		document.reset();
		art.clear();
		allUp = true;
	}

	void Sheet::Update()
	{
		if (!document || !Art::Ready() || allUp)
		{
			return;
		}

		allUp = true;

		for (auto& [id, hung] : art)
		{
			const Node node{ id };

			if (!hung.Up && document->Contains(node))
			{
				Hang(node, hung);
			}
		}
	}

	Node Sheet::Box(Node parent, const Style& style) { return CreateStyledNode(*document, parent, style); }

	Node Sheet::Text(Node parent, const std::string& text, float size, std::uint32_t colour, bool shadow)
	{
		Style style;
		style.TextColor = UiSrgbHex(colour);
		const Node node = CreateLabel(*document, parent, fonts->Small, text, size, style);

		if (shadow)
		{
			UiTextOptions options;
			UiTextStyleSpan span;
			span.Format = UiTextFormat::Shadow;
			options.Styles.push_back(span);
			options.Shadow.Offset = { 1.0f, 1.0f };
			options.Shadow.Color = { 0.0f, 0.0f, 0.0f, 0.75f };
			options.Shadow.MultiplyTextColor = false;
			document->SetText(node, fonts->Small, text, size, options);
		}

		return node;
	}

	Node Sheet::Icon(Node parent, Art::Icon icon, float size, std::uint32_t colour, const Style& base)
	{
		Style style = base;
		style.Width = style.Height = UiLength::Pixels(size);
		const Node node = Box(parent, style);
		Hang(node, { icon, colour });
		Prune();
		return node;
	}

	void Sheet::Hang(Node node, Hung hung)
	{
		const UiColor tint = UiSrgbHex(hung.Colour);
		const UiImage image = Art::Get(hung.What, tint);
		hung.Up = image.Texture != 0;
		allUp = allUp && hung.Up;

		if (hung.Up)
		{
			document->SetImage(node, image);
		}

		art[node.Value] = hung;
	}

	// What was removed is forgotten now and then.
	void Sheet::Prune()
	{
		if (art.size() < pruneAt)
		{
			return;
		}

		std::erase_if(art, [&](const auto& entry) { return !document->Contains(Node{ entry.first }); });
		pruneAt = std::max<std::size_t>(512, art.size() * 2);
	}

	void Sheet::SetVisible(Node node, bool visible)
	{
		if (document->Contains(node) && document->GetStyle(node).Visible != visible)
		{
			auto style = document->GetStyle(node);
			style.Visible = visible;
			document->SetStyle(node, style);
		}
	}

	void Sheet::SetAnchor(Node node, float x, float y)
	{
		if (document->Contains(node) && (document->GetStyle(node).AnchorMin.X != x || document->GetStyle(node).AnchorMin.Y != y))
		{
			auto style = document->GetStyle(node);
			style.AnchorMin = style.AnchorMax = { x, y };
			document->SetStyle(node, style);
		}
	}

	void Sheet::Remove(Node& node)
	{
		if (document && node && document->Contains(node))
		{
			document->Remove(node);
		}

		node = {};
	}

} // namespace SuperStrikers::Kit

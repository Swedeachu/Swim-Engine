#include "Game/ManCat/ManCatUi.h"

#include "Engine/Runtime/UiRuntime.h"
#include "Engine/Systems/Text/FontCollection.h"
#include "Engine/Systems/Text/FontFace.h"
#include "Engine/Systems/UI/Widgets/UiBasicWidgets.h"

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <span>
#include <vector>

namespace Game::ManCat::Ui
{

	namespace
	{

		using Face = std::shared_ptr<const Swim::Text::FontFace>;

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

		Fonts Pick(std::initializer_list<const char*> files, const Fonts& fallback)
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

	} // namespace

	const FontSet& GetFonts(const Engine::UiRuntime& ui)
	{
		static FontSet set;
		static bool loaded = false;

		if (!loaded)
		{
			loaded = true;
			set.Display = Pick({ "ARIALNB.TTF", "arialnb.ttf", "arialbd.ttf" }, ui.GetBoldFonts());
			set.Label = Pick({ "ARIALNB.TTF", "arialnb.ttf", "arialbd.ttf" }, ui.GetBoldFonts());
			// Bahnschrift (a variable font) breaks the MSDF glyph generator; the narrow Arials do not.
			set.Small = Pick({ "ARIALN.TTF", "arialn.ttf", "arial.ttf" }, ui.GetFonts());
		}

		return set;
	}

	std::string Tracked(const std::string& text)
	{
		// Wide spacing with plain spaces between letters (every face has a space glyph).
		std::string out;
		out.reserve(text.size() * 2);

		for (std::size_t i = 0; i < text.size(); ++i)
		{
			out += text[i];

			if (i + 1 < text.size())
			{
				out += text[i] == ' ' ? "  " : " ";
			}
		}

		return out;
	}

	Swim::UI::UiTextOptions TextOptions(bool shadow)
	{
		using namespace Swim::UI;
		UiTextOptions options;

		if (shadow)
		{
			UiTextStyleSpan span;
			span.Format = UiTextFormat::Shadow;
			options.Styles.push_back(span);
		}

		options.Shadow.Offset = { 0.0f, 1.5f };
		options.Shadow.Color = { 0.0f, 0.0f, 0.0f, 0.85f };
		options.Shadow.MultiplyTextColor = false;
		return options;
	}

	Swim::UI::UiStyle Pin(float ax, float ay, float px, float py, float ox, float oy)
	{
		Swim::UI::UiStyle style;
		style.Absolute = true;
		style.AnchorMin = { ax, ay };
		style.AnchorMax = { ax, ay };
		style.Pivot = { px, py };
		style.Offset = { ox, oy };
		return style;
	}

	Swim::UI::UiNodeId Label(Swim::UI::UiDocument& document, Swim::UI::UiNodeId parent, const Fonts& fonts, const std::string& text, float size,
		std::uint32_t colour, const Swim::UI::UiStyle& base, float alpha)
	{
		Swim::UI::UiStyle style = base;
		style.TextColor = Swim::UI::UiSrgbHex(colour, alpha);
		const auto node = Swim::UI::CreateLabel(document, parent, fonts, text, size, style);
		document.SetText(node, fonts, text, size, TextOptions());
		return node;
	}

	void SetText(Swim::UI::UiDocument& document, Swim::UI::UiNodeId node, const Fonts& fonts, const std::string& text, float size)
	{
		if (!document.Contains(node) || !fonts || document.GetText(node) == text)
		{
			return;
		}

		document.SetText(node, fonts, text, size, TextOptions());
	}

	void SetColour(Swim::UI::UiDocument& document, Swim::UI::UiNodeId node, std::uint32_t colour, float alpha)
	{
		if (!document.Contains(node))
		{
			return;
		}

		auto style = document.GetStyle(node);
		style.TextColor = Swim::UI::UiSrgbHex(colour, alpha);
		document.SetStyle(node, style);
	}

	Swim::UI::UiNodeId Rule(Swim::UI::UiDocument& document, Swim::UI::UiNodeId parent, float width, std::uint32_t colour, float alpha)
	{
		using namespace Swim::UI;
		UiStyle line;
		line.Width = UiLength::Pixels(width);
		line.Height = UiLength::Pixels(1.5f);
		line.Background = UiSrgbHex(colour, 0.0f);
		line.BackgroundEnd = UiSrgbHex(colour, alpha);
		line.Gradient = UiGradient::Horizontal;
		const auto left = CreateStyledNode(document, parent, line);
		return left;
	}

} // namespace Game::ManCat::Ui

#include "Ui/ManCatUi.h"

#include "Engine/Runtime/UiRuntime.h"
#include "Engine/Systems/Reflection/TypeRegistry.h"
#include "Engine/Systems/Text/FontCollection.h"
#include "Engine/Systems/Text/FontFace.h"

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <span>
#include <vector>

namespace ManCat::Ui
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

	void RegisterFonts(Engine::TypeRegistry& types)
	{
		types.Font("Man Cat", [](const Engine::UiRuntime& ui) { return GetFonts(ui).Label; });
		types.Font("Man Cat Small", [](const Engine::UiRuntime& ui) { return GetFonts(ui).Small; });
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

} // namespace ManCat::Ui

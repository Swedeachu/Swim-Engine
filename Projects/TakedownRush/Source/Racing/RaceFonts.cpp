#include "Racing/RaceFonts.h"

#include "Engine/Runtime/UiRuntime.h"
#include "Engine/Systems/Reflection/TypeRegistry.h"
#include "Engine/Systems/Text/FontCollection.h"
#include "Engine/Systems/Text/FontFace.h"

#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <span>
#include <utility>
#include <vector>

namespace TakedownRush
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

	} // namespace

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

	void RegisterRaceLook(Engine::TypeRegistry& types)
	{
		types.Font("Race Display", [](const Engine::UiRuntime& ui) { return RaceFonts(ui).Display; });
		types.Font("Race Label", [](const Engine::UiRuntime& ui) { return RaceFonts(ui).Label; });
		types.Font("Race Small", [](const Engine::UiRuntime& ui) { return RaceFonts(ui).Small; });
	}

} // namespace TakedownRush

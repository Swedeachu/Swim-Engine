#include "Engine/Runtime/UiLibrary.h"
#include "Engine/Runtime/UiRuntime.h"
#include "Engine/Runtime/UiView.h"
#include "Engine/Systems/Project/ProjectFiles.h"
#include "Engine/Systems/Renderer/Runtime/RenderServices.h"
#include "Engine/Systems/SceneFile/EngineTypes.h"
#include "Racing/RaceFiles.h"
#include "Racing/RaceFonts.h"
#include "Racing/RaceHud.h"
#include "Tests/Framework/Test.h"

#include <cmath>
#include <memory>
#include <string>
#include <vector>

// The game writes into the interface files (Assets/Ui) by name: one renamed or taken out in the
// editor fails here instead of staying empty in the game.
namespace
{

	struct Page
	{
		const char* File;
		std::vector<const char*> Names;
	};

	const std::vector<Page> Pages = {
		{ "RaceHud", { "Gauges", "Lap/Number", "Lap/Caption", "Lap/Of", "Lap/Time", "Lap/Note", "Lap/Damage", "Place/Number", "Place/Of", "Event/Name", "Speed/Number",
						 "Speed/Unit", "Boost/Fire", "Boost/Times", "Map", "Callouts", "Callout", "Callout/Sign", "Callout/Word", "Callout/Stripe", "Callout/Under", "Countdown",
						 "Go", "Controls", "Markers", "Marker/Rival", "Marker/Revenge" } },
		{ "CrashBreaker", { "Fuse", "Ready", "Fired" } },
		{ "Song", { "Title" } },
		{ "Results", { "Headline", "Event", "Row/Own/Place", "Row/Own/Name", "Row/Own/Time", "Row/Own/Takedowns", "Row/Own/Points", "Row/Other/Place",
						 "Row/Other/Name", "Row/Other/Time", "Row/Other/Takedowns", "Row/Other/Points", "Finds", "Next" } },
		{ "CupStandings", { "Headline", "After", "Row/Own/Place", "Row/Own/Name", "Row/Own/Earned", "Row/Own/Points", "Row/Own/Wins", "Row/Other/Place",
							  "Row/Other/Name", "Row/Other/Earned", "Row/Other/Points", "Row/Other/Wins", "Next/Track", "Next/Grid", "Podium" } },
		{ "Pause", { "Heading/Title", "Heading/Event", "Tab/Quiet/Name", "Tab/Chosen/Name", "Row/Button/Label", "Row/Button chosen/Label", "Row/Slider/Track", "Row/Slider chosen/Track",
					   "Row/Slider/Less", "Row/Slider/More", "Row/Choice/Value", "Row/Choice chosen/Value", "Row/Info/Value", "Row/Info chosen/Value", "About/Title", "About/Text", "Keys" } },
		{ "Podium", { "Headline", "Event", "Winner/Place", "Winner/Name", "Winner/Result", "You/Place", "You/Takedowns" } },
		{ "Menu", { "Side", "Keys", "Song", "Row/Heading/Label", "Row/Fact/Label", "Row/Fact/Value", "Row/Choice/Label", "Row/Choice/Value", "Row/Choice chosen/Label",
					  "Row/Choice chosen/Value", "Row/Stat/Bar", "Row/Stat chosen/Bar", "Track/Name", "Track/Region", "Track/Map", "Facts/Length", "Facts/Road", "Facts/Weather",
					  "Facts/Finds", "Facts/Prize" } },
		{ "Title", { "Name", "Press" } },
		{ "MusicFolder", { "Field" } },
		{ "LoadingCard", { "Driver/Own/Place", "Driver/Own/Name", "Driver/Own/Points", "Driver/Other/Place", "Driver/Other/Name", "Driver/Other/Points" } },
	};

} // namespace

SWIM_TEST("RacingUi", "ThePagesHaveWhatTheGameWritesInto")
{
	Engine::TypeRegistry types;
	Engine::RegisterEngineTypes(types);
	Engine::UiLibrary library;
	library.SetProject(TakedownRush::GetRaceFiles(), &types, nullptr);
	const auto document = std::make_shared<Swim::UI::UiDocument>();
	std::string missing;

	for (const Page& page : Pages)
	{
		Engine::UiView view(document, document->GetRoot(), library);

		if (!view.Load(std::string("Assets/Ui/") + page.File + ".swimprefab"))
		{
			missing += std::string("\n    ") + page.File;
			continue;
		}

		for (const char* name : page.Names)
		{
			if (!view.Has(name))
			{
				missing += std::string("\n    ") + page.File + ": " + name;
			}
		}
	}

	SWIM_CHECK_MESSAGE(missing.empty(), missing);
}

// The interface laid out for real, with the game's fonts.
namespace
{

	struct Laid
	{
		Engine::TypeRegistry Types;
		Engine::UiRuntime Ui{ TakedownRush::GetRaceFiles()->GetFolder() / "../../Assets" };
		Engine::RenderServices Render;
		Engine::UiLibrary Library;
		std::shared_ptr<Swim::UI::UiDocument> Document = std::make_shared<Swim::UI::UiDocument>();
		Engine::UiView View{ Document, Document->GetRoot(), Library };

		Laid()
		{
			Engine::RegisterEngineTypes(Types);
			TakedownRush::RegisterRaceLook(Types);
			Render.Ui = &Ui;
			Library.SetRender(&Render);
			Library.SetProject(TakedownRush::GetRaceFiles(), &Types, nullptr);
		}

		Swim::UI::UiRect At(const char* name) { return Document->GetBounds(View.Find(name)); }
	};

} // namespace

SWIM_TEST("RacingUi", "ACalloutsBannerFitsItsText")
{
	const struct
	{
		const char* Word;
		const char* Under;
		float Size;
	} lines[] = { { "LAP 2", "", 56.0f }, { "TAKEDOWN!", "TORQUE  +BOOST", 76.0f }, { "BREAKER TAKEDOWN!", "TORQUE  +BOOST", 76.0f }, { "ONCOMING NEAR MISS", "+BOOST", 46.0f },
		{ "SHIELDED", "TORQUE WRECKED YOU: NO REVENGE", 46.0f }, { "BOOST READY", "", 36.0f }, { "CRASH BREAKER!", "3 RIVALS  +12 TRAFFIC  +BOOST", 84.0f }, { "TOTALLED", "", 90.0f } };

	for (const auto& line : lines)
	{
		Laid laid;
		SWIM_REQUIRE(laid.View.Load("Assets/Ui/RaceHud.swimprefab"));
		Engine::UiParts parts;

		for (const Engine::UiPart& part : laid.View.GetParts().Items)
		{
			if (part.Name == "Callout")
			{
				parts = laid.View.GetParts().Take(part.Id);
			}
		}

		SWIM_REQUIRE(!parts.Items.empty());
		TakedownRush::RaceHud::ScaleCallout(parts, line.Size);
		laid.View.SetParts(std::move(parts));
		laid.View.SetText("Word", line.Word);
		laid.View.SetText("Under", line.Under);
		laid.View.SetVisible("Under", line.Under[0] != 0);

		for (const Swim::UI::UiPoint window : { Swim::UI::UiPoint{ 800, 660 }, Swim::UI::UiPoint{ 1280, 720 }, Swim::UI::UiPoint{ 2560, 1080 } })
		{
			laid.Document->Layout(window);
			const auto band = laid.At("Band");
			const auto sign = laid.At("Sign");
			const auto word = laid.At("Word");
			const float least = 0.3f * line.Size;
			const float left = sign.X - band.X;
			const float right = band.X + band.Width - word.X - word.Width;
			const std::string what = std::string(line.Word) + ": " + std::to_string(left) + " left, " + std::to_string(right) + " right";

			if (line.Under[0] == 0)
			{
				SWIM_CHECK_MESSAGE(left > least && std::abs(left - right) < 1.0f, what);
			}
			else
			{
				const auto under = laid.At("Under");
				SWIM_CHECK_MESSAGE(left > least && right > least, what);
				SWIM_CHECK_MESSAGE(under.X - band.X > least && band.X + band.Width - under.X - under.Width > least, what);
				SWIM_CHECK_MESSAGE(under.Y + under.Height <= laid.At("Stripe").Y, what);
			}
		}
	}
}

SWIM_TEST("RacingUi", "TheChosenRowIsOneSolidBar")
{
	for (const auto& [file, kinds] : { std::pair{ "Menu", std::vector<std::string>{ "Choice", "Stat" } }, std::pair{ "Pause", std::vector<std::string>{ "Button", "Slider", "Choice", "Info" } } })
	{
		for (const std::string& kind : kinds)
		{
			Laid laid;
			SWIM_REQUIRE(laid.View.Load(std::string("Assets/Ui/") + file + ".swimprefab"));
			const std::string row = "Row/" + kind + " chosen";
			laid.View.SetVisible(row, true);
			laid.View.SetText(row + "/Label", "TRAFFIC");
			laid.View.SetText(row + "/Value", "<  SUNSET BOULEVARD - CLASSIC  >");
			laid.Document->Layout({ 1600, 1080 });
			const auto bar = laid.At(row.c_str());
			const auto chip = laid.At((row + "/Chip").c_str());
			const std::string what = std::string(file) + ", " + kind;
			SWIM_CHECK_MESSAGE(std::abs(chip.X + chip.Width - bar.X - bar.Width) < 0.5f && std::abs(chip.Height - bar.Height) < 0.5f, what);

			if (std::string(file) == "Menu")
			{
				const auto value = laid.At((row + "/Value").c_str());
				SWIM_CHECK_MESSAGE(value.X + value.Width < chip.X, what);
			}

			for (const Engine::UiPart& part : laid.View.GetParts().Items)
			{
				if (part.Name == kind + " chosen")
				{
					SWIM_CHECK_MESSAGE(part.Element.Background.a == 1.0f && part.Element.BackgroundEnd.a == 1.0f, what);
				}
			}
		}
	}
}

#include "Game/ManCat/ManCatPause.h"

#include "Game/ManCat/ManCatUi.h"

#include "Engine/Runtime/UiRuntime.h"

#include <cmath>
#include <cstdio>

namespace Game::ManCat
{

	Settings& GetSettings()
	{
		static Settings settings;
		return settings;
	}

	PauseTheme MakePauseTheme(const Engine::UiRuntime& ui, std::string title, std::string subtitle)
	{
		const auto& fonts = Ui::GetFonts(ui);
		PauseTheme theme;
		theme.Display = fonts.Display;
		theme.Label = fonts.Label;
		theme.Small = fonts.Small;
		theme.Text = Ui::TextOptions();
		theme.Backdrop = 0x020407;
		theme.BackdropAlpha = 0.5f;
		theme.Panel = Ui::Ink;
		theme.Accent = Ui::Cyan;
		theme.Accent2 = Ui::Ice;
		theme.Highlight = Ui::White;
		theme.Body = 0xc4ccd3;
		theme.Muted = Ui::Grey;
		theme.Kicker = "CASE FILE  //  PAUSED";
		theme.Title = std::move(title);
		theme.Subtitle = std::move(subtitle);
		theme.TitleSize = 96.0f;
		theme.Spaced = true;
		return theme;
	}

	std::vector<PausePage> MakeSettingsPages(Engine::Scene& scene)
	{
		std::vector<PausePage> pages;

		PausePage controls;
		controls.Name = "CONTROLS";
		const auto info = [&](const char* action, const char* keys)
		{
			PauseRow row;
			row.Type = PauseRow::Kind::Info;
			row.Label = action;
			row.Detail = keys;
			controls.Rows.push_back(std::move(row));
		};
		info("Move  /  run  /  jump", "WASD   hold Space   tap Space");
		info("Glide", "Space in the air   W dive   S pull up");
		info("Grapple  /  boost", "F   hold F or tap Space to launch");
		info("Strike  /  critical", "Left mouse   in rhythm for a critical");
		info("Counter  /  riposte", "Right mouse or V   then left mouse");
		info("Cape stun  /  ultra", "Middle mouse, X, or Shift   three quickly");
		info("Hurdle  /  stun slam", "Double-tap Space at a thug / a stunned one");
		info("Beatdown", "Mash strike on a stunned thug");
		info("Evade", "Double-tap Space in a fight");
		info("Gadgets", "1-5 aim, left mouse fire   double-tap: quickfire");
		info("Explosive gel", "3 to stick it   look at it, double-tap 3");
		info("Specials  /  Cat Vision", "E Q R T   C");
		info("Gamepad", "A jump   X strike   Y counter   B stun   RB grapple");
		pages.push_back(std::move(controls));

		pages.push_back(MakeGraphicsPage(Graphics::Game::ManCat));
		pages.push_back(MakeAudioPage(scene));

		PausePage gameplay;
		gameplay.Name = "GAMEPLAY";
		Settings* settings = &GetSettings();
		const auto slider = [&](const char* label, const char* detail, float Settings::*field, auto format)
		{
			PauseRow row;
			row.Type = PauseRow::Kind::Slider;
			row.Label = label;
			row.Detail = detail;
			row.Get = [settings, field] { return settings->*field; };
			row.Set = [settings, field](float value) { settings->*field = value; };
			row.Format = format;
			gameplay.Rows.push_back(std::move(row));
		};
		const auto toggle = [&](const char* label, const char* detail, bool Settings::*field)
		{
			PauseRow row;
			row.Type = PauseRow::Kind::Toggle;
			row.Label = label;
			row.Detail = detail;
			row.Get = [settings, field] { return settings->*field ? 1.0f : 0.0f; };
			row.Set = [settings, field](float value) { settings->*field = value > 0.5f; };
			gameplay.Rows.push_back(std::move(row));
		};
		slider("Look sensitivity", "How fast the mouse and the right stick turn the camera.", &Settings::Look,
			[](float value)
			{
				char text[16];
				std::snprintf(text, sizeof(text), "%.2fx", 0.3f + value * 1.4f);
				return std::string(text);
			});
		toggle("Invert look", "Mouse and stick up look down.", &Settings::InvertY);
		const auto percent = [](float value)
		{
			char text[16];
			std::snprintf(text, sizeof(text), "%d%%", static_cast<int>(std::lround(value * 100.0f)));
			return std::string(text);
		};
		slider("Camera shake", "How hard the camera shakes on hits, landings and explosions.", &Settings::Shake, percent);
		slider("Screen effects", "Impact zooms, flashes and lens kicks. Turn down for a calmer screen.", &Settings::Effects, percent);
		toggle("Slow motion", "Last blows, counters and gel blasts slow time for a moment.", &Settings::SlowMotion);
		pages.push_back(std::move(gameplay));
		return pages;
	}

} // namespace Game::ManCat

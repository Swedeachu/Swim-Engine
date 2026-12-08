#pragma once

#include "Engine/Systems/UI/UiDocument.h"

#include <cstdint>
#include <memory>
#include <string>

namespace Swim::Text
{
	class FontCollection;
} // namespace Swim::Text

namespace Engine
{
	class UiRuntime;
} // namespace Engine

// Man Cat's interface style, shared by the HUD, the title screen and the loading screen: a
// clean, condensed sans in tracked capitals over near-black glass, thin rules, an electric
// cyan for anything the hero can act on, amber for danger and a warm gold for rewards. Upright
// (not leaning like Takedown Rush's), with a soft shadow so it reads over the rain.
namespace Game::ManCat::Ui
{

	using Fonts = std::shared_ptr<const Swim::Text::FontCollection>;

	struct FontSet
	{
		Fonts Display; // Big numbers and titles.
		Fonts Label;   // HUD labels, menu items.
		Fonts Small;   // Hints and small print.
	};

	const FontSet& GetFonts(const Engine::UiRuntime& ui);

	inline constexpr std::uint32_t Ink = 0x07090c;	 // Panels.
	inline constexpr std::uint32_t White = 0xeef2f5;
	inline constexpr std::uint32_t Grey = 0x8b96a0;
	inline constexpr std::uint32_t Dim = 0x4b5660;
	inline constexpr std::uint32_t Cyan = 0x3fd4ff;	 // Act on it: counters, ledges, freeflow.
	inline constexpr std::uint32_t Ice = 0xa9e8ff;
	inline constexpr std::uint32_t Gold = 0xf3c45a;	 // Rewards, criticals, specials ready.
	inline constexpr std::uint32_t Amber = 0xff9a2e; // Danger.
	inline constexpr std::uint32_t Red = 0xff3b2f;
	inline constexpr std::uint32_t Green = 0x6dff9a;

	// Spaced capitals: "COMBO" -> "C O M B O" style tracking with thin spaces.
	std::string Tracked(const std::string& text);

	Swim::UI::UiTextOptions TextOptions(bool shadow = true);

	Swim::UI::UiStyle Pin(float ax, float ay, float px, float py, float ox, float oy);

	Swim::UI::UiNodeId Label(Swim::UI::UiDocument& document, Swim::UI::UiNodeId parent, const Fonts& fonts, const std::string& text, float size,
		std::uint32_t colour, const Swim::UI::UiStyle& style = {}, float alpha = 1.0f);

	// Sets the text only when it changed (no relayout otherwise).
	void SetText(Swim::UI::UiDocument& document, Swim::UI::UiNodeId node, const Fonts& fonts, const std::string& text, float size);

	void SetColour(Swim::UI::UiDocument& document, Swim::UI::UiNodeId node, std::uint32_t colour, float alpha = 1.0f);

	// A thin horizontal rule fading out at both ends.
	Swim::UI::UiNodeId Rule(Swim::UI::UiDocument& document, Swim::UI::UiNodeId parent, float width, std::uint32_t colour, float alpha = 0.9f);

} // namespace Game::ManCat::Ui

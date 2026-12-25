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
	class TypeRegistry;
	class UiRuntime;
} // namespace Engine

// Man Cat's interface style, shared by the HUD, the title screen and the loading screen: a
// clean, condensed sans in tracked capitals over near-black glass, thin rules, an electric
// cyan for anything the hero can act on, amber for danger and a warm gold for rewards. Upright
// (not leaning like Takedown Rush's), with a soft shadow so it reads over the rain.
namespace ManCat::Ui
{

	using Fonts = std::shared_ptr<const Swim::Text::FontCollection>;

	struct FontSet
	{
		Fonts Display; // Big numbers and titles.
		Fonts Label;   // HUD labels, menu items.
		Fonts Small;   // Hints and small print.
	};

	const FontSet& GetFonts(const Engine::UiRuntime& ui);

	// For UI prefabs: the fonts "Man Cat" and "Man Cat Small".
	void RegisterFonts(Engine::TypeRegistry& types);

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

} // namespace ManCat::Ui

#pragma once

#include <memory>

namespace Swim::Text
{
	class FontCollection;
} // namespace Swim::Text

namespace Engine
{
	class UiRuntime;
	class TypeRegistry;
} // namespace Engine

// The racing game's type: a heavy display face for the big slammed-in numbers and callouts,
// a condensed bold italic for labels and menus (the leaning, fast look of the PS2-era arcade
// racers) and a condensed bold for small print. Loaded once from the system font folder;
// any face that is missing falls back to the engine's own fonts.
namespace TakedownRush
{

	struct RaceFontSet
	{
		std::shared_ptr<const Swim::Text::FontCollection> Display; // Huge numbers, callouts, logo.
		std::shared_ptr<const Swim::Text::FontCollection> Label;   // Menus, HUD labels (italic).
		std::shared_ptr<const Swim::Text::FontCollection> Small;   // Hints, small print.
	};

	const RaceFontSet& RaceFonts(const Engine::UiRuntime& ui);

	// For UI prefabs: the fonts "Race Display", "Race Label" and "Race Small".
	void RegisterRaceLook(Engine::TypeRegistry& types);

} // namespace TakedownRush

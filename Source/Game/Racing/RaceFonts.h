#pragma once

#include "Engine/Systems/UI/UiDocument.h"

#include <memory>
#include <string>

namespace Swim::Text
{
	class FontCollection;
} // namespace Swim::Text

namespace Engine
{
	class UiRuntime;
	class MeshLibrary;
} // namespace Engine

// The racing game's type: a heavy display face for the big slammed-in numbers and callouts,
// a condensed bold italic for labels and menus (the leaning, fast look of the PS2-era arcade
// racers) and a condensed bold for small print. Loaded once from the system font folder;
// any face that is missing falls back to the engine's own fonts.
namespace Game::Racing
{

	struct RaceFontSet
	{
		std::shared_ptr<const Swim::Text::FontCollection> Display; // Huge numbers, callouts, logo.
		std::shared_ptr<const Swim::Text::FontCollection> Label;   // Menus, HUD labels (italic).
		std::shared_ptr<const Swim::Text::FontCollection> Small;   // Hints, small print.
	};

	const RaceFontSet& RaceFonts(const Engine::UiRuntime& ui);

	// The HUD and menu art, procedural textures registered once by name: a worn dark panel,
	// an 8-frame flame sheet (frames stacked top to bottom) and hazard stripes.
	inline constexpr const char* GrungeTextureName = "Racing/HudGrunge";
	inline constexpr const char* FlameTextureName = "Racing/HudFlame";
	inline constexpr const char* HazardTextureName = "Racing/Hazard";
	inline constexpr const char* MarkerTextureName = "Racing/RivalMarker"; // Blue down-pointing triangle over rivals.
	inline constexpr const char* SignTextureName = "Racing/CalloutSign";	   // Yellow diamond crash sign beside callouts.
	inline constexpr int FlameFrameCount = 8;

	void EnsureRaceArt(Engine::MeshLibrary& meshes);

	// Leaning (italic) text with a hard drop shadow: the arcade look.
	Swim::UI::UiTextOptions ArcadeTextOptions(bool italic = true, bool shadow = true);

	// A label with arcade text (CreateLabel, then the italic/shadow options).
	Swim::UI::UiNodeId ArcadeLabel(Swim::UI::UiDocument& document, Swim::UI::UiNodeId parent, const std::shared_ptr<const Swim::Text::FontCollection>& fonts,
		const std::string& text, float size, const Swim::UI::UiStyle& style = {}, bool italic = true, bool shadow = true);

	// Sets arcade text only when it changed.
	void SetArcadeText(Swim::UI::UiDocument& document, Swim::UI::UiNodeId node, const std::string& text,
		const std::shared_ptr<const Swim::Text::FontCollection>& fonts, float size, bool italic = true, bool shadow = true);

} // namespace Game::Racing

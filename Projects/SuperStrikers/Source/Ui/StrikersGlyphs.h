#pragma once

#include "StrikersInput.h"
#include "Ui/StrikersKit.h"

#include <functional>
#include <string>
#include <vector>

namespace Engine
{
	class UiPage;
} // namespace Engine

// What to press, as it looks on the thing in the player's hands: round coloured buttons, bumpers,
// triggers, sticks and the d-pad of a gamepad, or key caps. A glyph is one node; Set changes it in
// place when the player picks up the other device.
namespace SuperStrikers
{

	// One key, mouse button or button of a gamepad, `size` high (reference pixels).
	Kit::Node MakePressGlyph(Kit::Sheet& sheet, Kit::Node parent, const Press& press, float size);

	// What a prompt stands for, as it is bound now.
	Kit::Node MakeGlyph(Kit::Sheet& sheet, Kit::Node parent, Button button, bool gamepad, float size);

	// Glyphs with a word after each, in one row, which follow the device: a legend, a hint.
	class PromptRow
	{

	  public:

		struct Item
		{
			Button What = Button::Confirm;
			std::string Text;
			bool Pair = false; // Both bumpers, or Q and E: PageLeft with PageRight behind it.

			bool operator==(const Item&) const = default;
		};

		// In an element of a prefab. The page stays as long as this.
		void Build(Engine::Scene& scene, Engine::UiPage& page, std::string element, float size);

		// Cheap when nothing changed.
		void Set(std::vector<Item> items, bool gamepad);

		// With the mouse: set it before Set. Only note it: the document is busy.
		std::function<void(Button)> OnClick;

	  private:

		Kit::Sheet drawn;
		Engine::UiPage* page = nullptr;
		std::string element;
		Kit::Node root{};
		Kit::Node holder{};
		std::vector<Item> shown;
		int shownStamp = -1; // PromptStamp: a key may have been changed since.
		bool shownPad = false;
		float size = 30.0f;

	};

} // namespace SuperStrikers

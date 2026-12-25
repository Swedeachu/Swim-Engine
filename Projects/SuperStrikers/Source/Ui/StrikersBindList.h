#pragma once

#include "StrikersInput.h"
#include "Ui/StrikersGlyphs.h"
#include "Ui/StrikersKit.h"

#include <array>
#include <string>
#include <utility>
#include <vector>

namespace Engine
{
	class Scene;
	class UiPage;
	struct RenderServices;
} // namespace Engine

// The keys and buttons, to be changed: a row for each thing to do, two places for the keyboard and
// the mouse, two for a gamepad. A place is pressed, then whatever shall be there. In the menu's
// settings and over the pause screen.
namespace SuperStrikers
{

	class BindList
	{

	  public:

		enum class Did
		{
			Nothing,
			Moved,
			Changed,
			Pressed, // It waits for a key now.
			Refused,
		};

		// An element ("Keys") with a "List" of one "Row" to repeat, and a "Message". The page stays as
		// long as this is used.
		void Build(Engine::Scene& scene, Engine::UiPage& page);

		Did Update(Engine::Scene& scene, const StrikersInput& input, float realDt);

		// Waiting for a key, or for it to be let go: nothing else may listen meanwhile.
		bool Busy() const { return listening || quiet > 0; }

		// A prompt of the legend was clicked: Confirm, Extra or More.
		void Ask(Button what) { asked = what; }

		// The prompts for the foot of the page, but for the way back.
		static std::vector<std::pair<Button, const char*>> Prompts();

	  private:

		struct Row
		{
			Act What = Act::Count; // Count: a heading, or everything as usual.
			std::string Head;
		};

		// The key that is drawn in a place.
		struct Cell
		{
			Kit::Node In, Glyph;
			Press Shown;
		};

		struct Slot
		{
			Kit::Node Box;
			std::array<Cell, Bindings::Slots> Cells;
		};

		void Draw();
		void Attach(int slot);
		void Move(int rows, int columns);
		void Follow(); // The picked row stays in view.
		void Say(std::string text);
		void Tell(Act act, const std::vector<Bindings::Moved>& moved);
		Did Listen(Engine::Scene& scene);
		Did Changed();

		Act Picked() const { return rows[static_cast<std::size_t>(row)].What; }

		bool OnReset() const { return row == 0; }

		std::vector<Row> rows;
		std::vector<Slot> slots;
		Engine::UiPage* page = nullptr;
		Kit::Sheet drawn; // The keys, which look like what is bound.
		std::string said;
		int row = 1;
		int column = 0;
		int top = 0;
		int hoverRow = -1; // From the pointer: noted, handled in Update.
		int hoverColumn = -1;
		int clickRow = -1;
		int clickColumn = -1;
		Button asked = Button::Count;
		bool listening = false;
		bool armed = false; // What was held when it began has been let go.
		float waited = 0.0f;
		int quiet = 0; // Frames without anything held that are still to come.
		bool sure = false; // Everything as usual: asked twice.
		bool dirty = true;
	};

} // namespace SuperStrikers

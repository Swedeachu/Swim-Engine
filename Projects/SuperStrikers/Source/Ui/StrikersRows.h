#pragma once

#include "Engine/Systems/UI/UiDocument.h"
#include "StrikersInput.h"

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace Engine
{
	class UiPage;
	class UiView;
} // namespace Engine

// The menus' list: rows to pick from with a pad, the keys or the mouse. A row is pressed, or has a
// value that goes up and down, on a bar if it has a range. Long lists scroll. How a row looks is in
// the prefab: an element ("List") with one "Row" in it, which is repeated.
namespace SuperStrikers
{

	class RowList
	{

	  public:

		struct Row
		{
			std::string Label;
			std::string Detail;					 // What it means; for whoever shows it.
			std::function<std::string()> Value;	 // On the right.
			std::function<void(int step)> Adjust; // Left and right.
			std::function<float()> Share;		 // 0..1: a bar in front of the value.
			std::function<void(float)> SetShare; // The mouse on the bar.
			std::function<void()> Press;
			std::function<void()> Reset;   // Extra: back to the usual.
			std::function<bool()> Changed; // Not as usual: marked.
			bool Header = false;
			bool Big = false; // What the page is for: PLAY.
			bool Info = false; // Only to be read.
			std::function<bool()> Off; // Has no effect as things are: dimmed, but it can be changed.
		};

		// Colours that change with the row, sRGB.
		struct Inks
		{
			std::uint32_t Text, Picked, Off, Big, BigPicked;
			std::uint32_t Value, ValuePicked, Note, NotePicked;
			std::uint32_t Bar, BarPicked;
			std::uint32_t Arrow, ArrowPicked;
			float ArrowAlpha; // Of the rows that are not picked.
		};

		static const Inks Menu;

		// What an Update did.
		enum class Did
		{
			Nothing,
			Moved,
			Changed,
			Pressed,
		};

		// The page stays as long as this is used.
		void Build(Engine::UiPage& page, std::string element = "List", const Inks& inks = Menu);

		// keep: the same page again (its rows changed): stay where we were.
		void Set(std::vector<Row> rows, int selected, bool keep = false);

		Did Update(const StrikersInput& input, float wheel);

		// Picks a row, as if it had been moved to.
		void Select(int index)
		{
			if (index >= 0 && index < static_cast<int>(rows.size()) && !rows[static_cast<std::size_t>(index)].Header)
			{
				Select(index, false);
			}
		}

		// The picked row's value, and nothing else, moves a little: -1 or 1 the way it went, 0 on the spot.
		void Nudge(int step);

		// Values may have changed from elsewhere.
		void Refresh();

		int Selected() const { return selected; }

		const Row* Current() const { return selected >= 0 && selected < static_cast<int>(rows.size()) ? &rows[static_cast<std::size_t>(selected)] : nullptr; }

	  private:

		void Select(int index, bool animate);
		void Draw(Engine::UiView& view, const Row& row, bool picked) const;
		void Attach(int slot);
		int Next(int from, int direction) const;

		int Shown() const { return static_cast<int>(slots.size()); }

		Engine::UiPage* page = nullptr;
		std::string list;	 // The element.
		std::string pattern; // The row in it.
		Inks inks{};
		std::vector<Swim::UI::UiNodeId> slots; // What the mouse is heard on, by slot.
		std::vector<Row> rows;
		int selected = -1;
		int top = 0;	// The row in the first slot.
		int hover = -1; // Slots, from the mouse: handled in Update.
		int click = -1;
		int clickStep = 0;
		float clickShare = -1.0f;
		float wheelLeft = 0.0f;

	};

} // namespace SuperStrikers

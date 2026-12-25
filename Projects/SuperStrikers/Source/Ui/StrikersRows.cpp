#include "Ui/StrikersRows.h"

#include "Engine/Runtime/UiPage.h"
#include "Ui/StrikersKit.h"
#include "Ui/StrikersLook.h"

#include <algorithm>
#include <utility>

namespace SuperStrikers
{

	using namespace Swim::UI;

	const RowList::Inks RowList::Menu{ Kit::Paper, Kit::Ink, Kit::Dust, Kit::Red, Kit::Paper, Kit::Chalk, Kit::Ink, Kit::Chalk, Kit::Ink, Kit::Chalk, Kit::Ink, Kit::Dust, Kit::Ink, 0.0f };

	void RowList::Build(Engine::UiPage& on, std::string element, const Inks& colours)
	{
		*this = {};
		page = &on;
		list = std::move(element);
		pattern = list + "/Row";
		inks = colours;
	}

	void RowList::Attach(int slot)
	{
		Engine::UiView& row = page->GetView().GetRow(pattern, static_cast<std::size_t>(slot));
		const UiNodeId node = row.Find("");
		auto& heard = slots[static_cast<std::size_t>(slot)];

		if (heard == node)
		{
			return;
		}

		heard = node;
		Listen(*page, node, UiEventKind::Enter, [this, slot](const UiEvent&) { hover = slot; });
		Listen(*page, node, UiEventKind::Click,
			[this, slot](const UiEvent&)
			{
				// A click on an arrow or the bar has said more than this already.
				click = click < 0 ? slot : click;
			});
		Listen(*page, row.Find("Values/Less"), UiEventKind::Click, [this, slot](const UiEvent&) { click = slot, clickStep = -1; });
		Listen(*page, row.Find("Values/More"), UiEventKind::Click, [this, slot](const UiEvent&) { click = slot, clickStep = 1; });
		Listen(*page, row.Find("Track"), UiEventKind::Click,
			[this, slot, track = row.Find("Track")](const UiEvent& event)
			{
				if (const UiRect bounds = page->GetDocument()->GetBounds(track); bounds.Width > 0.0f)
				{
					click = slot;
					clickShare = std::clamp((event.Position.X - bounds.X) / bounds.Width, 0.0f, 1.0f);
				}
			});
	}

	int RowList::Next(int from, int direction) const
	{
		const int count = static_cast<int>(rows.size());
		int at = from;

		for (int tries = 0; tries < count; ++tries)
		{
			at = ((at + direction) % count + count) % count;

			if (!rows[static_cast<std::size_t>(at)].Header)
			{
				return at;
			}
		}

		return from;
	}

	void RowList::Set(std::vector<Row> given, int wanted, bool keep)
	{
		rows = std::move(given);
		const int count = static_cast<int>(rows.size());
		const int before = selected;
		hover = click = -1;
		clickStep = 0;
		clickShare = -1.0f;
		const std::size_t shown = std::min(rows.size(), RoomFor(page->GetView(), list, "Row"));
		page->GetView().Repeat(pattern, shown);
		slots.resize(shown);
		top = keep ? std::clamp(top, 0, std::max(0, count - Shown())) : 0;
		selected = -1;

		if (count > 0 && shown > 0)
		{
			wanted = std::clamp(keep ? before : wanted, 0, count - 1);
			Select(rows[static_cast<std::size_t>(wanted)].Header ? Next(wanted, 1) : wanted, false);
		}
	}

	void RowList::Select(int index, bool animate)
	{
		selected = index;
		const int count = static_cast<int>(rows.size());
		const int shown = Shown();
		// One more row in view than the picked one, and the heading over the first of a group.
		const int above = index > 0 && rows[static_cast<std::size_t>(index - 1)].Header ? index - 1 : std::max(0, index - 1);
		top = std::min(top, above);
		top = std::max(top, std::min(index + 1, count - 1) - shown + 1);
		top = std::clamp(top, 0, std::max(0, count - shown));
		Refresh();

		if (animate && selected >= top && selected < top + shown)
		{
			page->GetView().GetRow(pattern, static_cast<std::size_t>(selected - top)).Play("Picked");
		}
	}

	void RowList::Draw(Engine::UiView& view, const Row& row, bool picked) const
	{
		const bool off = row.Off && row.Off();
		const bool line = !row.Header;
		view.SetVisible("Picked", picked && !row.Big && !row.Info);
		view.SetVisible("Picked big", picked && row.Big);
		view.SetVisible("Pointed", picked && row.Info);
		view.SetVisible("Header", row.Header);
		view.SetVisible("Rule", row.Header);
		view.SetVisible("Label", line && !row.Info);
		view.SetVisible("Info", line && row.Info);
		view.SetVisible("Mark", line && row.Changed && row.Changed());
		view.SetVisible("Values", line);

		if (row.Header)
		{
			view.SetText("Header", row.Label);
			return;
		}

		const std::uint32_t text = picked ? inks.Picked : off ? inks.Off : inks.Text;
		view.SetText(row.Info ? "Info" : "Label", row.Label);
		view.SetTextColor("Label", Rgb(!row.Big ? text : picked ? inks.BigPicked : inks.Big));

		// Beside a bar all values are as wide, so that the bars stand in line. What only informs is set small.
		const std::string value = row.Value ? row.Value() : std::string();
		const bool figure = static_cast<bool>(row.Share);
		const bool note = !figure && row.Value && view.Has("Note") && !row.Adjust && (row.Info || value != Kit::Upper(value));
		view.SetVisible("Track", figure);
		view.SetVisible("Figure", figure);
		view.SetVisible("Value", row.Value && !figure && !note);
		view.SetVisible("Note", note);
		view.SetVisible("Room", row.Adjust && !figure); // As wide as a figure, where arrows stand in line.
		const char* shown = figure ? "Figure" : note ? "Note" : "Value";
		view.SetText(shown, value);
		view.SetTextColor(shown, Rgb(note ? (picked ? inks.NotePicked : inks.Note) : picked ? inks.ValuePicked : off ? inks.Off : inks.Value));

		// Without one, its room: values stay in line.
		view.SetVisible("Values/Less", static_cast<bool>(row.Adjust));
		view.SetVisible("Values/More", row.Adjust || (row.Value && !note));

		for (const char* arrow : { "Values/Less", "Values/More" })
		{
			view.SetTextColor(arrow, Rgb(picked ? inks.ArrowPicked : inks.Arrow, !row.Adjust ? 0.0f : picked ? 1.0f : inks.ArrowAlpha));
		}

		if (figure)
		{
			view.SetValue("Bar", row.Share());
			view.SetBackground("Bar/Fill", Rgb(picked ? inks.BarPicked : off ? inks.Off : inks.Bar));
		}
	}

	void RowList::Refresh()
	{
		const int count = static_cast<int>(rows.size());

		for (int i = 0; i < Shown() && top + i < count; ++i)
		{
			Draw(page->GetView().GetRow(pattern, static_cast<std::size_t>(i)), rows[static_cast<std::size_t>(top + i)], top + i == selected);
			Attach(i);
		}

		if (count > 0)
		{
			SetRail(*page, list, static_cast<float>(top) / static_cast<float>(count), static_cast<float>(Shown()) / static_cast<float>(count));
		}
	}

	void RowList::Nudge(int step)
	{
		if (selected >= top && selected < top + Shown() && Current()->Value)
		{
			page->GetView().GetRow(pattern, static_cast<std::size_t>(selected - top)).Play(step < 0 ? "Less" : step > 0 ? "More" : "Usual");
		}
	}

	RowList::Did RowList::Update(const StrikersInput& input, float wheel)
	{
		const int count = static_cast<int>(rows.size());
		const int shown = Shown();

		if (count == 0 || shown == 0)
		{
			return Did::Nothing;
		}

		for (int i = 0; i < shown; ++i)
		{
			Attach(i); // The prefab may have been changed.
		}

		const int pointed = std::exchange(hover, -1);
		const int clicked = std::exchange(click, -1);
		const int step = std::exchange(clickStep, 0);
		const float share = std::exchange(clickShare, -1.0f);

		const auto change = [&](const Row& row, int by)
		{
			const auto adjust = row.Adjust; // It may set other rows.
			adjust(by);
			Refresh();
			Nudge(by);
			return Did::Changed;
		};

		// The wheel moves the list under the pointer, and what is picked with it once it would leave.
		if (wheel != 0.0f && count > shown)
		{
			wheelLeft += wheel;
			const int by = static_cast<int>(wheelLeft);
			wheelLeft -= static_cast<float>(by);

			if (by != 0)
			{
				const int before = top;
				top = std::clamp(top - by * 2, 0, count - shown);

				if (top != before)
				{
					int to = std::clamp(selected, top + 1, std::max(top + 1, top + shown - 2));
					to = rows[static_cast<std::size_t>(to)].Header ? Next(to, 1) : to;
					Select(to, false);
					return Did::Moved;
				}
			}
		}

		if (clicked >= 0 && top + clicked < count && !rows[static_cast<std::size_t>(top + clicked)].Header)
		{
			const int index = top + clicked;

			if (index != selected)
			{
				Select(index, true);
			}

			const Row& row = rows[static_cast<std::size_t>(index)];

			if (share >= 0.0f && row.SetShare)
			{
				row.SetShare(share);
				Refresh();
				Nudge(0);
				return Did::Changed;
			}

			if (step != 0 && row.Adjust)
			{
				return change(row, step);
			}

			if (row.Press)
			{
				const auto press = row.Press;
				press();
				return Did::Pressed;
			}

			return row.Adjust && !row.Share ? change(row, 1) : Did::Moved;
		}

		if (pointed >= 0 && input.PointerMoved() && top + pointed < count && top + pointed != selected && !rows[static_cast<std::size_t>(top + pointed)].Header)
		{
			// Without scrolling: the list would run away from under the pointer.
			selected = top + pointed;
			Refresh();
			return Did::Moved;
		}

		if (input.Pressed(Pad::Up) || input.Pressed(Pad::Down))
		{
			const int to = Next(selected, input.Pressed(Pad::Up) ? -1 : 1);

			if (to != selected)
			{
				Select(to, true);
				return Did::Moved;
			}

			return Did::Nothing;
		}

		const Row& row = rows[static_cast<std::size_t>(selected)];

		if ((input.Pressed(Pad::Left) || input.Pressed(Pad::Right)) && row.Adjust)
		{
			return change(row, input.Pressed(Pad::Left) ? -1 : 1);
		}

		if (input.Pressed(Pad::Extra) && row.Reset)
		{
			row.Reset();
			Refresh();
			Nudge(0);
			return Did::Changed;
		}

		if (input.Pressed(Pad::Confirm))
		{
			if (row.Press)
			{
				const auto press = row.Press;
				press();
				return Did::Pressed;
			}

			if (row.Adjust && !row.Share)
			{
				return change(row, 1);
			}
		}

		return Did::Nothing;
	}

} // namespace SuperStrikers

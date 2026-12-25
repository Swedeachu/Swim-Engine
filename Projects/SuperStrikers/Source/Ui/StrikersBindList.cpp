#include "Ui/StrikersBindList.h"

#include "Engine/Input/InputSystem.h"
#include "Engine/Runtime/UiPage.h"
#include "Engine/Systems/Renderer/Runtime/RenderServices.h"
#include "Engine/Systems/Scene/Scene.h"
#include "StrikersSession.h"
#include "Ui/StrikersLook.h"

#include <algorithm>
#include <array>
#include <string>
#include <utility>

namespace SuperStrikers
{

	using namespace Swim::UI;

	namespace
	{

		constexpr const char* Rows = "Keys/List/Row";
		constexpr std::array<const char*, Bindings::Slots> Places = { "First key", "Second key", "First button", "Second button" };
		constexpr float KeySize = 32.0f;
		constexpr float WaitSeconds = 8.0f;
		constexpr int QuietFrames = 3; // The click that ends a press comes a frame or so after it.
		constexpr const char* AsUsual = "EVERYTHING AS USUAL";

	} // namespace

	std::vector<std::pair<Button, const char*>> BindList::Prompts() { return { { Button::Confirm, "CHANGE" }, { Button::More, "EMPTY" }, { Button::Extra, "AS USUAL" } }; }

	void BindList::Build(Engine::Scene& scene, Engine::UiPage& on)
	{
		*this = {};
		page = &on;
		auto* render = scene.GetRenderServices();

		if (render && render->Ui)
		{
			drawn.Use(*render->Ui, page->GetDocument());
		}

		rows.push_back({ Act::Count, AsUsual });
		When context = When::Without; // Not that of the first.

		for (std::size_t i = 0; i < ActCount; ++i)
		{
			const Act act = static_cast<Act>(i);

			if (i == 0 || InfoOf(act).Context != context)
			{
				context = InfoOf(act).Context;
				rows.push_back({ Act::Count, GroupName(context) });
			}

			rows.push_back({ act, "" });
		}

		row = 2;
		slots.resize(std::min(rows.size(), RoomFor(page->GetView(), "List", "Row")));
		page->GetView().Repeat(Rows, slots.size());
		Say(InfoOf(Picked()).Detail);
		Draw();
	}

	void BindList::Attach(int i)
	{
		Engine::UiView& line = page->GetView().GetRow(Rows, static_cast<std::size_t>(i));
		Slot& slot = slots[static_cast<std::size_t>(i)];

		if (const auto node = line.Find(""); slot.Box != node)
		{
			slot.Box = node;
			// The pointer on the name of a row: its first place.
			SuperStrikers::Listen(*page, node, UiEventKind::Enter, [this, i](const UiEvent&) { hoverRow = i; });
			SuperStrikers::Listen(*page, node, UiEventKind::Click,
				[this, i](const UiEvent&)
				{
					if (clickRow < 0) // A place has said more than this already.
					{
						clickRow = i;
					}
				});

			for (int c = 0; c < Bindings::Slots; ++c)
			{
				const auto place = line.Find(Places[static_cast<std::size_t>(c)]);
				SuperStrikers::Listen(*page, place, UiEventKind::Enter, [this, i, c](const UiEvent&) { hoverRow = i, hoverColumn = c; });
				SuperStrikers::Listen(*page, place, UiEventKind::Click, [this, i, c](const UiEvent&) { clickRow = i, clickColumn = c; });
			}
		}
	}

	void BindList::Say(std::string text)
	{
		said = std::move(text);
		dirty = true;
	}

	void BindList::Follow()
	{
		const int count = static_cast<int>(rows.size());
		const int shown = static_cast<int>(slots.size());
		// The heading of the first of a group with it.
		top = std::min(top, std::max(0, row - 1));
		top = std::clamp(std::max(top, std::min(row + 1, count - 1) - shown + 1), 0, std::max(0, count - shown));
	}

	void BindList::Move(int by, int across)
	{
		const int count = static_cast<int>(rows.size());

		if (by != 0)
		{
			do
			{
				row = ((row + by) % count + count) % count;
			} while (Picked() == Act::Count && !OnReset());
		}

		column = ((column + across) % Bindings::Slots + Bindings::Slots) % Bindings::Slots;
		sure = false;
		Follow();
		Say(OnReset() ? "Puts every key and button back." : InfoOf(Picked()).Detail);
	}

	BindList::Did BindList::Changed()
	{
		SaveSession();
		dirty = true;
		return Did::Changed;
	}

	// Who had it before, and what they have now.
	void BindList::Tell(Act act, const std::vector<Bindings::Moved>& moved)
	{
		std::string text;

		for (const Bindings::Moved& one : moved)
		{
			if (one.Which != act)
			{
				text += (text.empty() ? "It was in use: " : "; ") + std::string(InfoOf(one.Which).Label) + (one.Now ? " has " + PressLabel(one.Now) + " now" : " has nothing there now");
			}
		}

		Say(text.empty() ? InfoOf(act).Detail : text + ".");
	}

	BindList::Did BindList::Listen(Engine::Scene& scene)
	{
		using Swim::Platform::KeyCode;
		const auto* input = scene.GetInputSystem();
		const bool onPad = column >= Bindings::KeySlots;
		const auto end = [this]
		{
			listening = false;
			quiet = QuietFrames;
			dirty = true;
		};

		if (!input || waited > WaitSeconds || input->IsKeyTriggered(KeyCode::Escape))
		{
			end();
			Say("Nothing has changed.");
			return Did::Moved;
		}

		if (!armed)
		{
			armed = !StrikersInput::AnythingDown(scene);
			return Did::Nothing;
		}

		if (input->IsKeyDown(KeyCode::Backspace) || input->IsKeyDown(KeyCode::Delete))
		{
			end();
			CurrentBindings().Clear(Picked(), column);
			Say("Nothing there now.");
			return Changed();
		}

		const Press press = StrikersInput::DownNow(scene, onPad);

		if (!press)
		{
			if (StrikersInput::DownNow(scene, !onPad)) // The other device: a change of mind.
			{
				end();
				Say("Nothing has changed.");
				return Did::Moved;
			}

			return Did::Nothing;
		}

		if (const char* why = Bindings::Refusal(Picked(), column, press))
		{
			armed = false;
			waited = 0.0f;
			Say(why);
			return Did::Refused;
		}

		end();
		Tell(Picked(), CurrentBindings().Assign(Picked(), column, press));
		return Changed();
	}

	BindList::Did BindList::Update(Engine::Scene& scene, const StrikersInput& input, float realDt)
	{
		if (slots.empty())
		{
			return Did::Nothing;
		}

		const int overRow = std::exchange(hoverRow, -1);
		const int overColumn = std::exchange(hoverColumn, -1);
		const int hitRow = std::exchange(clickRow, -1);
		const int hitColumn = std::exchange(clickColumn, -1);
		Button prompt = std::exchange(asked, Button::Count);
		Did did = Did::Nothing;
		const auto* raw = scene.GetInputSystem();

		if (listening)
		{
			waited += realDt;
			did = Listen(scene);
		}
		else if (quiet > 0)
		{
			quiet = StrikersInput::AnythingDown(scene) ? QuietFrames : quiet - 1;
		}
		else
		{
			const auto rowAt = [this](int slot)
			{
				const int at = top + slot;
				return slot >= 0 && at < static_cast<int>(rows.size()) && (at == 0 || rows[static_cast<std::size_t>(at)].What != Act::Count) ? at : -1;
			};
			const auto pick = [this](int at, int across)
			{
				row = at;
				column = across >= 0 ? across : column;
				Move(0, 0);
			};

			if (const float wheel = raw ? raw->GetMouseScrollDelta() : 0.0f; wheel != 0.0f)
			{
				top = std::clamp(top - (wheel > 0.0f ? 2 : -2), 0, std::max(0, static_cast<int>(rows.size()) - static_cast<int>(slots.size())));
				dirty = true;
			}

			if (const int at = rowAt(hitRow); at >= 0)
			{
				const bool again = at == row; // Everything as usual: it may be sure already.
				const bool was = sure;
				pick(at, hitColumn);
				sure = again && was;
				prompt = hitColumn >= 0 || OnReset() ? Button::Confirm : prompt;
				did = Did::Moved;
			}
			else if (const int over = rowAt(overRow); over >= 0 && input.PointerMoved() && (over != row || (overColumn >= 0 && overColumn != column)))
			{
				const int kept = top;
				pick(over, overColumn);
				top = kept; // Or the list would run away from under the pointer.
				did = Did::Moved;
			}
			else if (input.Pressed(Pad::Up) || input.Pressed(Pad::Down))
			{
				Move(input.Pressed(Pad::Up) ? -1 : 1, 0);
				did = Did::Moved;
			}
			else if (!OnReset() && (input.Pressed(Pad::Left) || input.Pressed(Pad::Right)))
			{
				Move(0, input.Pressed(Pad::Left) ? -1 : 1);
				did = Did::Moved;
			}

			const bool empty = input.Pressed(Pad::More) || prompt == Button::More || (raw && raw->IsKeyTriggered(Swim::Platform::KeyCode::Delete));

			if (input.Pressed(Pad::Confirm) || prompt == Button::Confirm)
			{
				if (OnReset())
				{
					if (sure)
					{
						CurrentBindings().Reset();
						Say("Every key and button is as usual.");
						did = Changed();
					}
					else
					{
						Say("Press it once more: every change is lost.");
						did = Did::Pressed;
					}

					sure = !sure;
				}
				else if (Bindings::Locked(Picked(), column))
				{
					Say(Bindings::Refusal(Picked(), column, {}));
					did = Did::Refused;
				}
				else
				{
					listening = true;
					armed = false;
					waited = 0.0f;
					Say(column < Bindings::KeySlots ? "Press a key, a mouse button or turn the wheel. Escape: leave it. Delete: nothing there."
													: "Press a button or a trigger. Escape or Start: leave it. Delete: nothing there.");
					did = Did::Pressed;
				}
			}
			else if (!OnReset() && empty)
			{
				if (Bindings::Locked(Picked(), column))
				{
					Say(Bindings::Refusal(Picked(), column, {}));
					did = Did::Refused;
				}
				else
				{
					CurrentBindings().Clear(Picked(), column);
					Say("Nothing there now.");
					did = Changed();
				}
			}
			else if (!OnReset() && (input.Pressed(Pad::Extra) || prompt == Button::Extra))
			{
				Tell(Picked(), CurrentBindings().Reset(Picked()));
				did = Changed();
			}
		}

		drawn.Update();

		if (std::exchange(dirty, false))
		{
			Draw();
		}

		return did;
	}

	void BindList::Draw()
	{
		if (!drawn)
		{
			return;
		}

		Engine::UiView& view = page->GetView();
		const int count = static_cast<int>(rows.size());
		const int shown = static_cast<int>(slots.size());

		for (int i = 0; i < shown && top + i < count; ++i)
		{
			Attach(i);
			Engine::UiView& line = view.GetRow(Rows, static_cast<std::size_t>(i));
			const int at = top + i;
			const Row& data = rows[static_cast<std::size_t>(at)];
			const bool act = data.What != Act::Count;
			const bool here = at == row;
			const bool head = !act && at != 0;
			line.SetVisible("Head", head);
			line.SetVisible("Label", !head);
			line.SetText(head ? "Head" : "Label", act ? InfoOf(data.What).Label : data.Head);
			line.SetVisible("Here", here && at != 0);
			line.SetVisible("Usual here", here && at == 0);
			line.SetTextColor("Label", Rgb(here ? (at == 0 ? Kit::Ink : Kit::Lime) : act && !CurrentBindings().IsUsual(data.What) ? Kit::Amber : Kit::Paper));

			for (int c = 0; c < Bindings::Slots; ++c)
			{
				const std::string place = Places[static_cast<std::size_t>(c)];
				line.SetVisible(place, act);

				if (!act)
				{
					continue;
				}

				const bool picked = here && c == column;
				const bool waits = picked && listening;
				const Press press = waits ? Press{} : CurrentBindings().Get(data.What, c);
				const char* stick = c == Bindings::KeySlots ? InfoOf(data.What).Stick : nullptr;
				line.SetVisible(place + "/Picked", picked);
				line.SetText(place + "/Text", press ? "" : waits ? (c < Bindings::KeySlots ? "PRESS A KEY..." : "PRESS A BUTTON...") : stick ? stick : "-");
				line.SetTextColor(place + "/Text", Rgb(picked ? Kit::Ink : Kit::Chalk));

				if (Cell& cell = slots[static_cast<std::size_t>(i)].Cells[static_cast<std::size_t>(c)]; cell.Shown != press || cell.In != line.Find(place + "/Key"))
				{
					drawn.Remove(cell.Glyph);
					cell.In = line.Find(place + "/Key");
					cell.Shown = press;
					cell.Glyph = press && cell.In ? MakePressGlyph(drawn, cell.In, press, KeySize) : Kit::Node{};
				}
			}
		}

		SetRail(*page, "Keys/List", static_cast<float>(top) / static_cast<float>(count), static_cast<float>(shown) / static_cast<float>(count));
		view.SetText("Message", said);
		view.SetTextColor("Message", Rgb(listening || sure ? Kit::Amber : Kit::Paper));
	}

} // namespace SuperStrikers

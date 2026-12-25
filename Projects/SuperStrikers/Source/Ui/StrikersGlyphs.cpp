#include "Ui/StrikersGlyphs.h"

#include "Engine/Runtime/UiPage.h"
#include "Engine/Systems/Renderer/Runtime/RenderServices.h"
#include "Engine/Systems/Scene/Scene.h"

#include <algorithm>
#include <string>
#include <utility>

namespace SuperStrikers
{

	using namespace Swim::UI;
	using Kit::Node;
	using Kit::Sheet;

	namespace
	{

		constexpr std::uint32_t Cap = 0x2b2730; // A dark button, bumper or key.
		constexpr std::uint32_t Rim = 0x8f8790;

		// A plate with a rounded rim, for bumpers, keys and round buttons.
		Kit::Style Plate(float width, float height, float radius, std::uint32_t colour, std::uint32_t rim)
		{
			Kit::Style style;
			style.Width = UiLength::Pixels(width);
			style.Height = UiLength::Pixels(height);
			style.CornerRadius = radius;
			style.BorderWidth = std::max(1.5f, height * 0.06f);
			style.Background = UiSrgbHex(colour);
			style.BorderColor = UiSrgbHex(rim);
			style.Flow = UiFlow::Column;
			style.Justify = UiJustify::Center;
			style.AlignItems = UiAlign::Center;
			return style;
		}

		void Letter(Sheet& sheet, Node on, const std::string& text, float size, std::uint32_t colour) { sheet.Text(on, text, size, colour); }

		Node Stick(Sheet& sheet, Node parent, float size, const char* side, bool in)
		{
			Kit::Style ring = Plate(size, size, size * 0.5f, 0x17141a, Rim);
			const Node well = sheet.Box(parent, ring);
			const Node cap = sheet.Box(well, Plate(size * 0.66f, size * 0.66f, size * 0.33f, in ? Kit::Lime : Cap, in ? Kit::Lime : Rim));
			Letter(sheet, cap, side, size * 0.46f, in ? Kit::Ink : Kit::Paper);
			return well;
		}

		Node Cross(Sheet& sheet, Node parent, float size, Art::Icon arm)
		{
			const Node pad = sheet.Icon(parent, Art::Icon::Pad, size, Cap);
			sheet.Icon(pad, arm, size, Kit::Lime, Kit::Fill());
			return pad;
		}

		// A light cap, a shade deeper at the bottom, as wide as what is on it.
		Node KeyCap(Sheet& sheet, Node parent, const std::string& label, float size)
		{
			const float width = label.size() <= 1 ? size : size * (0.62f + 0.31f * static_cast<float>(label.size()));
			Kit::Style key = Plate(width, size * 0.94f, size * 0.18f, 0xe9e1d2, 0x8c8478);
			key.Padding = { 0, 0, 0, size * 0.06f };
			const Node cap = sheet.Box(parent, key);
			Letter(sheet, cap, label, size * (label.size() <= 1 ? 0.62f : 0.5f), Kit::Ink);
			return cap;
		}

		// A mouse from above with the part to press lit; the side buttons and the wheel's two ways in letters.
		Node Mouse(Sheet& sheet, Node parent, const Press& press, float size)
		{
			using Swim::Platform::MouseButton;
			const bool wheel = press.Of == Press::Kind::Wheel;
			const auto button = wheel ? MouseButton::Unknown : static_cast<MouseButton>(press.Code);
			const Node row = sheet.Box(parent, Kit::RowOf(size * 0.12f));
			const float width = size * 0.72f;
			const float edge = std::max(1.5f, size * 0.05f);
			Kit::Style shape;
			shape.Width = UiLength::Pixels(width);
			shape.Height = UiLength::Pixels(size);
			shape.CornerRadius = width * 0.46f;
			shape.Background = UiSrgbHex(0xe9e1d2);
			shape.BorderWidth = edge;
			shape.BorderColor = UiSrgbHex(0x8c8478);
			shape.Flow = UiFlow::Overlay;
			const Node body = sheet.Box(row, shape);
			const float half = width * 0.5f - edge;
			const auto part = [&](float x, float y, float w, float h, float radius, std::uint32_t colour)
			{
				Kit::Style style = Kit::At(x, y, w, h);
				style.CornerRadius = radius;
				style.Background = UiSrgbHex(colour);
				sheet.Box(body, style);
			};

			if (button == MouseButton::Left || button == MouseButton::Right)
			{
				part(button == MouseButton::Left ? 0.0f : half, 0.0f, half, size * 0.44f, half * 0.7f, Kit::Red);
			}

			part(half - edge * 0.5f, 0.0f, edge, size * 0.44f, 0.0f, 0x8c8478);
			part(0.0f, size * 0.44f, half * 2.0f, edge, 0.0f, 0x8c8478);
			part(half - size * 0.07f, size * 0.12f, size * 0.14f, size * 0.24f, size * 0.07f, wheel || button == MouseButton::Middle ? Kit::Red : Cap);
			const char* beside = wheel ? (press == WheelUp ? "UP" : "DOWN") : button == MouseButton::X1 ? "4" : button == MouseButton::X2 ? "5" : nullptr;

			if (beside)
			{
				KeyCap(sheet, row, beside, size * 0.7f);
			}

			return row;
		}

	} // namespace

	Node MakePressGlyph(Sheet& sheet, Node parent, const Press& press, float size)
	{
		const std::string label = PressLabel(press);

		if (press.Of == Press::Kind::Mouse || press.Of == Press::Kind::Wheel)
		{
			return Mouse(sheet, parent, press, size);
		}

		if (press.Of == Press::Kind::Trigger)
		{
			const Node trigger = sheet.Icon(parent, Art::Icon::Trigger, size * 1.1f, 0x4a4450);
			Kit::Style middle = Kit::Fill();
			middle.Justify = UiJustify::Center;
			middle.AlignItems = UiAlign::Center;
			Letter(sheet, sheet.Box(trigger, middle), label, size * 0.46f, Kit::Paper);
			return trigger;
		}

		if (press.Of == Press::Kind::Button)
		{
			using Swim::Platform::GamepadButton;

			switch (static_cast<GamepadButton>(press.Code))
			{
			case GamepadButton::LeftStick:
				return Stick(sheet, parent, size, "L", true);
			case GamepadButton::RightStick:
				return Stick(sheet, parent, size, "R", true);
			case GamepadButton::DpadUp:
				return Cross(sheet, parent, size, Art::Icon::PadUp);
			case GamepadButton::DpadDown:
				return Cross(sheet, parent, size, Art::Icon::PadDown);
			case GamepadButton::DpadLeft:
				return Cross(sheet, parent, size, Art::Icon::PadLeft);
			case GamepadButton::DpadRight:
				return Cross(sheet, parent, size, Art::Icon::PadRight);
			default:
				break;
			}

			// The four round ones, each its own colour.
			constexpr struct
			{
				char Name;
				std::uint32_t Colour;
			} rounds[] = { { 'A', 0x4fc64a }, { 'B', 0xe8423c }, { 'X', 0x3b86ee }, { 'Y', 0xf2b61e } };

			for (const auto& round : rounds)
			{
				if (label.size() == 1 && label[0] == round.Name)
				{
					const Node disc = sheet.Box(parent, Plate(size, size, size * 0.5f, round.Colour, Kit::Mix(round.Colour, 0x000000, 0.45f)));
					Letter(sheet, disc, label, size * 0.66f, 0x111111);
					return disc;
				}
			}

			const Node plate = sheet.Box(parent, Plate(size * (label.size() > 2 ? 0.55f + 0.32f * static_cast<float>(label.size()) : 1.35f), size * 0.76f, size * 0.26f, 0x4a4450, Rim));
			Letter(sheet, plate, label, size * 0.48f, Kit::Paper);
			return plate;
		}

		return KeyCap(sheet, parent, label, size);
	}

	Node MakeGlyph(Sheet& sheet, Node parent, Button button, bool gamepad, float size)
	{
		if (const Press press = PromptPress(button, gamepad))
		{
			return MakePressGlyph(sheet, parent, press, size);
		}

		if (gamepad && (button == Button::Move || button == Button::Skill))
		{
			return Stick(sheet, parent, size, button == Button::Move ? "L" : "R", false);
		}

		return KeyCap(sheet, parent, ButtonLabel(button, gamepad), size);
	}

	void PromptRow::Build(Engine::Scene& scene, Engine::UiPage& on, std::string name, float height)
	{
		page = &on;
		element = std::move(name);
		size = height;
		shown.clear();
		root = holder = {};
		auto* render = scene.GetRenderServices();

		if (render && render->Ui)
		{
			drawn.Use(*render->Ui, page->GetDocument());
		}
	}

	void PromptRow::Set(std::vector<Item> items, bool gamepad)
	{
		if (!drawn)
		{
			return;
		}

		// The prefab may have been changed under it.
		if (const Node in = page->GetView().Find(element); in && !drawn.Doc().Contains(root))
		{
			root = drawn.Box(in, {});
			holder = {};
		}

		if (!root || (holder && shown == items && shownPad == gamepad && shownStamp == PromptStamp()))
		{
			drawn.Update();
			return;
		}

		drawn.Remove(holder);
		holder = drawn.Box(root, Kit::RowOf(size * 0.85f));
		shown = std::move(items);
		shownPad = gamepad;
		shownStamp = PromptStamp();

		for (const Item& item : shown)
		{
			Kit::Style row = Kit::RowOf(size * 0.28f);
			row.HitTest = static_cast<bool>(OnClick);
			const Node one = drawn.Box(holder, row);

			if (OnClick)
			{
				drawn.Doc().OnClick(one, [this, what = item.What] { OnClick(what); });
			}

			MakeGlyph(drawn, one, item.What, gamepad, size);

			if (item.Pair)
			{
				MakeGlyph(drawn, one, Button::PageRight, gamepad, size);
			}

			if (!item.Text.empty())
			{
				drawn.Text(one, item.Text, size * 0.76f, Kit::Paper, true);
			}
		}

		drawn.Update();
	}

} // namespace SuperStrikers

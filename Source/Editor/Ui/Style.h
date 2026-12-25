#pragma once

#include "Engine/Systems/UI/UiDocument.h"

#include <cmath>
#include <cstdint>

namespace SwimEditor
{

	using Color = Swim::UI::UiColor; // Linear, straight alpha.

	inline Color Hex(std::uint32_t rgb, float alpha = 1.0f)
	{
		const auto part = [](std::uint32_t byte)
		{
			const float value = static_cast<float>(byte & 0xffu) / 255.0f;
			return value <= 0.04045f ? value / 12.92f : std::pow((value + 0.055f) / 1.055f, 2.4f);
		};
		return { part(rgb >> 16), part(rgb >> 8), part(rgb), alpha };
	}

	inline Color WithAlpha(Color color, float alpha)
	{
		color.A *= alpha;
		return color;
	}

	// The look of the editor, in one place: black, greys with a little blue in them, and one
	// electric blue that always means "this is selected, on, or where a drop will go".
	namespace Style
	{

		inline const Color Window = Hex(0x000000);
		inline const Color Bar = Hex(0x050608);	   // Menu, tool and status bars.
		inline const Color Panel = Hex(0x090a0d);  // Panel contents.
		inline const Color Header = Hex(0x0f1115); // Section headers, tab strips.
		inline const Color Field = Hex(0x030406);  // Text and number fields.
		inline const Color Raised = Hex(0x171a20); // Buttons.
		inline const Color Hover = Hex(0x222732);
		inline const Color Popup = Hex(0x0d0f13);
		inline const Color Border = Hex(0x1d212a);
		inline const Color BorderStrong = Hex(0x2f3644);
		inline const Color Text = Hex(0xd5dbe6);
		inline const Color TextStrong = Hex(0xffffff);
		inline const Color TextDim = Hex(0x858e9f);
		inline const Color TextFaint = Hex(0x4f5768);
		inline const Color Accent = Hex(0x0a8cff);
		inline const Color AccentBright = Hex(0x4db5ff);
		inline const Color AccentDeep = Hex(0x0657a8);
		inline const Color Selection = Hex(0x0a4a86);
		inline const Color SelectionQuiet = Hex(0x14283d); // The panel is not the active one.
		inline const Color Danger = Hex(0xff4a5a);
		inline const Color Warning = Hex(0xffb22e);
		inline const Color Good = Hex(0x36d17c);
		inline const Color AxisX = Hex(0xff4b55);
		inline const Color AxisY = Hex(0x7ddb3c);
		inline const Color AxisZ = Hex(0x3c86ff);

		inline constexpr float FontSize = 12.0f;
		inline constexpr float SmallSize = 11.0f;
		inline constexpr float RowHeight = 21.0f;
		inline constexpr float ControlHeight = 20.0f;
		inline constexpr float Gap = 6.0f;
		inline constexpr float Radius = 3.0f;

	} // namespace Style

} // namespace SwimEditor

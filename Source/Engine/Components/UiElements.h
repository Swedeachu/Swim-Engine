#pragma once

#include "Engine/Systems/Reflection/TypeRegistry.h"
#include "Engine/Systems/Text/TextLayout.h"
#include "Engine/Systems/UI/UiDocument.h"

#include <glm/glm.hpp>

#include <cstdint>
#include <string>

// Interface made of entities: what scenes and prefabs store of it. An entity with a UiScreen is a
// canvas; those under it with a UiElement are its boxes, and the other components here give a box
// text, a picture, a control or a movement. UiView (Runtime/UiView.h) turns them into a document.
//
// Lengths are the canvas's own units (pixels of a window as high as its Reference). Colours are
// linear, as everywhere.
namespace Engine
{

	enum class UiSpace : std::uint8_t
	{
		Screen,
		World,	   // A panel that stands where the entity stands.
		Billboard, // The same, turned to the camera.
	};

	struct UiScreen
	{
		UiSpace Space = UiSpace::Screen;
		// Screen: laid out as if it were this large at least, and scaled to fit.
		glm::vec2 Reference{ 1600.0f, 1080.0f };
		glm::vec2 Size{ 800.0f, 600.0f }; // In the world.
		float UnitsPerPixel = 0.0025f;
		bool DepthTest = true;
		std::int32_t Order = 0; // Higher ones on top.
		bool Interactive = true;
		bool Visible = true;

		bool operator==(const UiScreen&) const = default;
	};

	enum class UiFit : std::uint8_t
	{
		Content, // As large as what is in it.
		Pixels,
		Share, // Of the parent, in percent.
	};

	enum class UiPlacement : std::uint8_t
	{
		Anchored, // At a point of the parent, or stretched between two.
		InLine,	  // Where the parent's row or column puts it.
	};

	struct UiElement
	{
		UiPlacement Placement = UiPlacement::Anchored;
		glm::vec2 AnchorMin{ 0.0f }; // Fractions of the parent; the same as AnchorMax: a point.
		glm::vec2 AnchorMax{ 0.0f };
		glm::vec2 Pivot{ 0.0f }; // The part of the element that is put there.
		glm::vec2 Offset{ 0.0f };
		UiFit WidthFit = UiFit::Content;
		float Width = 100.0f;
		UiFit HeightFit = UiFit::Content;
		float Height = 100.0f;
		glm::vec2 MinSize{ 0.0f };
		glm::vec2 MaxSize{ 0.0f }; // 0: no limit.
		glm::vec4 Margin{ 0.0f };  // Left, top, right, bottom.
		glm::vec4 Padding{ 0.0f };
		Swim::UI::UiFlow Flow = Swim::UI::UiFlow::Overlay;
		float Gap = 0.0f;
		Swim::UI::UiJustify Justify = Swim::UI::UiJustify::Start;
		Swim::UI::UiAlign AlignItems = Swim::UI::UiAlign::Auto;
		Swim::UI::UiAlign AlignSelf = Swim::UI::UiAlign::Auto;
		float Grow = 0.0f;
		float Shrink = 0.0f;
		glm::vec4 Background{ 0.0f };
		Swim::UI::UiGradient Gradient = Swim::UI::UiGradient::None;
		glm::vec4 BackgroundEnd{ 0.0f };
		float CornerRadius = 0.0f;
		float BorderWidth = 0.0f;
		glm::vec4 BorderColor{ 0.0f };
		float Opacity = 1.0f;
		float Scale = 1.0f;
		bool Clip = false;
		bool Visible = true;
		bool TakesPointer = false;
		std::int32_t Layer = 0;

		bool operator==(const UiElement&) const = default;
	};

	struct UiLabel
	{
		std::string Text;
		std::string Font; // "" Regular, "Bold", "Mono", or one the game's code registered (TypeRegistry::Font).
		float Size = 24.0f;
		glm::vec4 Color{ 1.0f };
		Swim::Text::TextAlign Align = Swim::Text::TextAlign::Start;
		bool Wrap = false;
		float LineSpacing = 1.0f;
		bool Italic = false;
		bool Shadow = false;
		glm::vec2 ShadowOffset{ 1.1f };
		glm::vec4 ShadowColor{ 0.0f, 0.0f, 0.0f, 0.9f };

		bool operator==(const UiLabel&) const = default;
	};

	struct UiPicture
	{
		AssetPath Image;
		std::string Made; // Instead of a file: one the game's code paints (TypeRegistry::Picture).
		glm::vec4 Tint{ 1.0f };
		Swim::UI::UiImageFit Fit = Swim::UI::UiImageFit::Stretch;
		glm::vec4 Part{ 0.0f, 0.0f, 1.0f, 1.0f }; // Of the picture: left, top, width, height.
		glm::vec4 Slice{ 0.0f };				  // Nine-slice borders, as fractions of the picture.
		glm::vec4 SliceSize{ 0.0f };			  // Their widths on the canvas.
		glm::vec2 Tile{ 0.0f };					  // Repeats at this size; 0: stretched.
		glm::vec2 Scroll{ 0.0f };				  // Tiles per second.

		bool operator==(const UiPicture&) const = default;
	};

	enum class UiButtonKind : std::uint8_t
	{
		Button,
		Checkbox, // Its child "Mark" shows while it is on.
		Slider,	  // Children "Track", "Fill" and "Thumb".
		Bar,	  // Shows a value and takes no input: its child "Fill" is as long as the value.
	};

	struct UiButton
	{
		UiButtonKind Kind = UiButtonKind::Button;
		float Value = 0.0f;
		float Min = 0.0f;
		float Max = 1.0f;
		float Step = 0.0f;
		bool Vertical = false;
		bool Enabled = true;
		std::string Command; // Run when it is pressed: a line for the engine's console.

		bool operator==(const UiButton&) const = default;
	};

	// How an element looks while the button it is or lies in is pointed at, pressed...
	struct UiLooks
	{
		bool Hover = true;
		glm::vec4 HoverBackground{ 0.0f };
		glm::vec4 HoverText{ 0.0f }; // Clear colours change nothing.
		glm::vec4 HoverBorder{ 0.0f };
		bool Press = false;
		glm::vec4 PressBackground{ 0.0f };
		glm::vec4 PressText{ 0.0f };
		bool Focus = false;
		glm::vec4 FocusBackground{ 0.0f };
		glm::vec4 FocusText{ 0.0f };
		glm::vec4 FocusBorder{ 0.0f };
		bool Disabled = false;
		float DisabledOpacity = 0.4f;
		float Seconds = 0.12f; // From one look to the other.

		bool operator==(const UiLooks&) const = default;
	};

	// A movement between how the element is and another place, size and opacity.
	struct UiMotion
	{
		glm::vec2 Offset{ 0.0f };
		float Scale = 1.0f; // Of its own.
		float Opacity = 1.0f; // The same.
		float Seconds = 0.35f;
		float Delay = 0.0f;
		float Stagger = 0.0f; // More delay for each element before it beside it.
		Swim::UI::UiEase Ease = Swim::UI::UiEase::OutCubic;

		bool operator==(const UiMotion&) const = default;
	};

	struct UiEnterMotion : UiMotion // From there, when it is shown.
	{
		bool operator==(const UiEnterMotion&) const = default;
	};

	struct UiExitMotion : UiMotion // To there, when it is hidden.
	{
		bool operator==(const UiExitMotion&) const = default;
	};

	struct UiCueMotion : UiMotion // From there, when the game asks for it by name.
	{
		std::string Cue = "Punch";

		bool operator==(const UiCueMotion&) const = default;
	};

	enum class UiWave : std::uint8_t
	{
		Swing, // There and back, softly.
		Blink, // There, back, at once.
		Run,   // There, and from the start again.
	};

	struct UiLoopMotion : UiMotion // All the time.
	{
		UiWave Wave = UiWave::Swing;

		bool operator==(const UiLoopMotion&) const = default;
	};

} // namespace Engine

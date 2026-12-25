#pragma once

#include "Engine/Systems/Text/GlyphAtlas.h"
#include "Engine/Systems/Text/TextLayout.h"

#include <cmath>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace Swim::UI
{

	struct UiPoint
	{
		float X = 0.0f;
		float Y = 0.0f;

		bool operator==(const UiPoint&) const = default;
	};

	struct UiRect
	{
		float X = 0.0f;
		float Y = 0.0f;
		float Width = 0.0f;
		float Height = 0.0f;
		bool Contains(UiPoint point) const;
		bool operator==(const UiRect&) const = default;
	};

	struct UiColor
	{
		float R = 0.0f;
		float G = 0.0f;
		float B = 0.0f;
		float A = 0.0f; // Input is straight alpha, linear RGB. Paint output is premultiplied.

		bool operator==(const UiColor&) const = default;
	};

	// A UiColor from display (sRGB-encoded) values, as colour pickers and design tools
	// give them: UI colours are linear, so a dark 0.05 written directly is displayed as
	// 0.25 (grey). Use this (or UiSrgbHex) for authored colours.
	inline float UiSrgbToLinear(float value)
	{
		return value <= 0.04045f ? value / 12.92f : std::pow((value + 0.055f) / 1.055f, 2.4f);
	}

	// Linear to display (sRGB-encoded); the inverse of UiSrgbToLinear. No clamping.
	inline float UiLinearToSrgb(float value)
	{
		return value <= 0.0031308f ? value * 12.92f : 1.055f * std::pow(value, 1.0f / 2.4f) - 0.055f;
	}

	inline UiColor UiSrgb(float r, float g, float b, float a = 1.0f)
	{
		return { UiSrgbToLinear(r), UiSrgbToLinear(g), UiSrgbToLinear(b), a };
	}

	// 0xRRGGBB (sRGB) with straight alpha.
	inline UiColor UiSrgbHex(std::uint32_t rgb, float a = 1.0f)
	{
		return UiSrgb(float((rgb >> 16) & 0xffu) / 255.0f, float((rgb >> 8) & 0xffu) / 255.0f, float(rgb & 0xffu) / 255.0f, a);
	}

	struct UiEdges
	{
		float Left = 0.0f;
		float Top = 0.0f;
		float Right = 0.0f;
		float Bottom = 0.0f;
	};

	enum class UiUnit : std::uint8_t
	{
		Auto,
		Logical,
		Percent
	};

	struct UiLength
	{
		UiUnit Unit = UiUnit::Auto;
		float Value = 0.0f;

		static UiLength Pixels(float value) { return { UiUnit::Logical, value }; }

		static UiLength Percent(float value) { return { UiUnit::Percent, value }; } // 0..1 of parent's content size.
	};

	enum class UiFlow : std::uint8_t
	{
		Overlay,
		Row,
		Column
	};

	// Cross-axis placement of Row/Column children. Auto (AlignSelf) defers to the
	// parent's AlignItems, where Auto means Start. Stretch fills the parent's cross
	// size when the child's cross length is Auto.
	enum class UiAlign : std::uint8_t
	{
		Auto,
		Start,
		Center,
		End,
		Stretch
	};

	// Main-axis distribution of the free space left after Grow/Shrink.
	enum class UiJustify : std::uint8_t
	{
		Start,
		Center,
		End,
		SpaceBetween,
		SpaceAround,
		SpaceEvenly
	};

	// A background fading from Background to BackgroundEnd across the node.
	enum class UiGradient : std::uint8_t
	{
		None,
		Horizontal, // Left to right.
		Vertical,	// Top to bottom.
	};

	struct UiStyle
	{
		UiLength Width;
		UiLength Height;
		UiPoint MinSize;
		UiPoint MaxSize{ 1000000.0f, 1000000.0f };
		UiEdges Margin;
		UiEdges Padding;
		UiFlow Flow = UiFlow::Column;
		float Gap = 0.0f;
		// Row/Column flex (the defaults keep children at their preferred sizes).
		float Grow = 0.0f;	 // Share of the parent's positive free space along its flow.
		float Shrink = 0.0f; // Share (weighted by preferred size) of an overflow to absorb.
		UiJustify Justify = UiJustify::Start;
		UiAlign AlignItems = UiAlign::Auto;
		UiAlign AlignSelf = UiAlign::Auto;
		// Width / height; 0 disables. An Auto axis follows the other one.
		float AspectRatio = 0.0f;
		// Absolute children: the anchor points are fractions of the parent's content box.
		// Equal anchors pin Pivot (a fraction of the node's own size) at AnchorMin + Offset;
		// different anchors on an axis stretch the node between them (minus margins).
		bool Absolute = false;
		UiPoint Offset;
		UiPoint AnchorMin;
		UiPoint AnchorMax;
		UiPoint Pivot;
		bool Clip = false;
		bool Visible = true;
		bool Enabled = true;
		bool HitTest = false;
		bool Focusable = false;
		UiColor Background;
		// Paint-only: with a Gradient the background fades to BackgroundEnd (straight alpha,
		// linear; interpolated premultiplied). Not eased by transitions or state rules.
		UiGradient Gradient = UiGradient::None;
		UiColor BackgroundEnd;
		// Rounded background and an inner border; paint-only (no layout change).
		float CornerRadius = 0.0f;
		float BorderWidth = 0.0f;
		UiColor BorderColor;
		UiColor TextColor{ 1.0f, 1.0f, 1.0f, 1.0f };
		Text::TextAlign TextAlign = Text::TextAlign::Start;
		Text::TextWrap TextWrap = Text::TextWrap::None;
		float LineSpacing = 1.0f;
		// Editable text only.
		UiColor SelectionColor{ 0.25f, 0.45f, 0.95f, 0.45f };
		UiColor CaretColor{ 1.0f, 1.0f, 1.0f, 1.0f };
		// Paint-only: multiplies the paint of this node and its descendants (0 .. 1).
		float Opacity = 1.0f;
		// Paint-only transform of this node and its descendants, applied after layout: scaled by
		// Scale about TransformOrigin (a fraction of the node's own size), then moved by
		// Translate (logical units). Layout, GetBounds and hit testing keep the untransformed
		// boxes, and ancestors' clips stay where they are. Meant for motion (UiDocument::Tween).
		UiPoint Translate;
		float Scale = 1.0f; // 0 .. 1000.
		UiPoint TransformOrigin{ 0.5f, 0.5f };
		// Paint-only: state changes (hover, press, focus, ...) ease the resolved paint
		// (colors, border, radius, opacity) over this many seconds through Update(); 0 snaps.
		float TransitionSeconds = 0.0f;
		// Keyboard/gamepad order: nodes with TabIndex > 0 come first in ascending order,
		// then TabIndex 0 in document order; negative values are skipped by Tab and
		// directional navigation (still focusable by pointer or Focus()).
		std::int32_t TabIndex = 0;
		// Paint-only: the render layer of this node and its descendants (0 = the parent's).
		// A node's layer is its nearest ancestor-or-self with a nonzero Layer; a popup or
		// tooltip without one takes its anchor's (else its tooltip target's, else the node
		// focused when it opened). The renderer draws layers in ascending order, so one
		// document can be split around a pass between layers (e.g. a blur under menus);
		// UiPaintQuad::Layer carries it, clips still apply.
		std::int32_t Layer = 0;
	};

	// Clamp every value into its valid range; non-finite values and unknown enums take the
	// default. True when anything changed. SetStyle and SetImage apply these, so data-driven
	// UI never fails at run time; themes still reject invalid values when they load.
	bool SanitizeUiStyle(UiStyle& style, std::string* fields = nullptr); // `fields`: the names of what was wrong.

	struct UiNodeId
	{
		std::uint64_t Value = 0; // Process-unique, never reused after removal.

		explicit operator bool() const { return Value != 0; }

		bool operator==(const UiNodeId&) const = default;
	};

	enum class UiImageFit : std::uint8_t
	{
		Stretch, // Fill the content box.
		Contain	 // Largest centered rectangle with the image's aspect ratio.
	};

	// How an image quad combines with what is under it. Invert: color = src x (1 - dst) +
	// dst x (1 - src) on the premultiplied source, so transparent texels leave the target
	// unchanged and opaque white shows the target's inverse (a crosshair readable over
	// light and dark scenes). Meant for display-referred (Srgb, Linear SDR) targets.
	enum class UiBlend : std::uint8_t
	{
		Normal, // Premultiplied over.
		Invert
	};

	// An image resource the renderer resolves; the UI only passes the handles through
	// (for example BindlessResourceTable indices). Colors are sampled as premultiplied.
	struct UiImage
	{
		std::uint32_t Texture = 0;
		std::uint32_t Sampler = 0;
		UiPoint Size;				// Natural size in logical units (the node's intrinsic content size).
		UiRect Uv{ 0, 0, 1, 1 };	// Normalized source rectangle, top-down.
		UiEdges Slice;				// Nine-slice border widths on screen, logical units (all 0: one quad).
		UiEdges SliceUv;			// The same borders in the source, as fractions of the full texture.
		UiColor Tint{ 1, 1, 1, 1 }; // Straight alpha, linear.
		UiImageFit Fit = UiImageFit::Stretch;
		UiBlend Blend = UiBlend::Normal;
		// Enchanted-style sheen over the opaque texels (0 none, 1 full), animated by the
		// renderer (RenderSettings::Glint).
		float Glint = 0.0f;
	};

	bool SanitizeUiImage(UiImage& image);

	// Interaction state of a node, taken from its nearest interactive ancestor-or-self
	// (hit-testable, focusable, editable or a control), so a control's parts and a
	// button's label follow the control. Disabled comes from the node's own availability.
	enum class UiState : std::uint16_t
	{
		None = 0,
		Hovered = 1u << 0,
		Pressed = 1u << 1,
		Focused = 1u << 2,
		Disabled = 1u << 3,
		Checked = 1u << 4,	// Checkbox/toggle on.
		Mixed = 1u << 5,	// Checkbox indeterminate.
		ReadOnly = 1u << 6, // Control with ReadOnly.
		Dragging = 1u << 7, // Slider/scroll bar thumb or toggle knob under a pointer drag.
	};

	constexpr UiState operator|(UiState a, UiState b)
	{
		return static_cast<UiState>(static_cast<std::uint16_t>(a) | static_cast<std::uint16_t>(b));
	}

	constexpr UiState operator&(UiState a, UiState b)
	{
		return static_cast<UiState>(static_cast<std::uint16_t>(a) & static_cast<std::uint16_t>(b));
	}

	constexpr bool HasState(UiState state, UiState flags)
	{
		return (state & flags) == flags;
	}

	// Paint properties a state rule overrides; unset fields keep the value below it.
	struct UiVisual
	{
		std::optional<UiColor> Background;
		std::optional<UiColor> BorderColor;
		std::optional<UiColor> TextColor;
		std::optional<UiColor> ImageTint;
		std::optional<float> BorderWidth;
		std::optional<float> CornerRadius;
		std::optional<float> Opacity;
		// A skin: this image is painted in the node's content box instead of (or without)
		// the node's own image. Skins never change layout (intrinsic size stays the node's).
		std::optional<UiImage> Image;
	};

	// Applies when the node's state has every When flag and none of the Unless flags.
	// Rules apply in order: the document theme's class rules first, then the node's own.
	struct UiStateRule
	{
		UiState When = UiState::None;
		UiState Unless = UiState::None;
		UiVisual Visual;
	};

	// The paint a node is drawn with: its style, then the matching rules, eased by
	// TransitionSeconds. Opacity is the node's own (not multiplied by ancestors).
	struct UiResolvedVisual
	{
		UiColor Background;
		UiColor BorderColor;
		UiColor TextColor{ 1.0f, 1.0f, 1.0f, 1.0f };
		UiColor ImageTint{ 1.0f, 1.0f, 1.0f, 1.0f };
		float BorderWidth = 0.0f;
		float CornerRadius = 0.0f;
		float Opacity = 1.0f;
		bool HasImage = false;
		UiImage Image;
	};

	// The built-in control types (UiControlRegistry names "Button", "Checkbox", ...). A
	// control's behaviour lives in its own class (Widgets/Ui<Name>.h, a UiControlBehavior)
	// registered by name; the document only routes generic interactions to it. Custom marks a
	// control attached by type name or instance (UiDocument::SetControl overloads).
	enum class UiControlKind : std::uint8_t
	{
		None,
		Button,	   // Click on release inside, Enter/Space.
		Checkbox,  // Unchecked/Checked/Mixed; click, Space or Enter.
		Toggle,	   // Off/on switch; click, knob drag or Space/Enter; the knob eases.
		Slider,	   // A value in [Min, Max]: thumb drag, track click, keys, wheel while focused.
		ScrollBar, // Shows and drives the scroll offset of ScrollTarget.
		// Selection owners: one selected index (Value, -1 for none) among Option nodes
		// registered with SetPartRole(option, owner, UiPartRole::Option, index).
		RadioGroup, // Arrows select the previous/next option (wrapping); a click selects.
		ListView,	// Up/Down/Page/Home/End select and scroll ScrollTarget to reveal; Enter submits.
		Dropdown,	// Activation opens Parts.Popup below it; Up/Down select while closed and
					// highlight while open; Enter commits the highlight; the Label shows the choice.
		Option,		// A choice of an owner (set by SetPartRole): hit-testable, not focusable.
		Custom,		// Any other registered or instance-attached control (GetControlBehavior).
	};

	// The registered type name of a built-in kind ("" for None and Custom).
	std::string_view UiControlTypeName(UiControlKind kind);

	enum class UiOrientation : std::uint8_t
	{
		Horizontal,
		Vertical // Sliders: Min at the bottom. Scroll bars: offset 0 at the top.
	};

	enum class UiCheckState : std::uint8_t
	{
		Unchecked,
		Checked,
		Mixed // Settable from code; a click turns it Checked.
	};

	enum class UiTrackClick : std::uint8_t
	{
		Jump, // The thumb jumps under the pointer and follows it.
		Page  // One PageStep towards the pointer.
	};

	enum class UiScrollBarVisibility : std::uint8_t
	{
		Always,
		Auto,	// Hidden (not painted, not hit) while the target does not overflow.
		Overlay // As Auto, and fades out after FadeDelaySeconds without scrolling or hover.
	};

	// The role of a control's part node; geometry roles are placed by the control.
	enum class UiPartRole : std::uint8_t
	{
		None,
		Track,	   // Slider: full length, centered across (placed). Toggle/checkbox: the box (flow).
		Fill,	   // Slider: from the value's start to the thumb center (placed).
		Thumb,	   // Slider/scroll bar: at the value (placed); toggle: the knob, inside the track.
		Mark,	   // Checkbox check mark (flow; shown by state rules).
		Mixed,	   // Checkbox indeterminate mark (flow; shown by state rules).
		Label,	   // Checkbox/toggle: text next to the control (flow). Slider: its value display.
		Decrement, // Scroll bar step button at the start (placed; press steps, holding repeats).
		Increment, // Scroll bar step button at the end.
		Tick,	   // Slider tick mark at a value (placed; UiDocument::SetPartRole).
		Option,	   // A choice of a radio group, list view or dropdown (UiDocument::SetPartRole).
	};

	// Part nodes must be descendants of the control, except a slider's value Label (any
	// node). Slider Track/Fill/Thumb and scroll bar Thumb/Decrement/Increment must be direct
	// children; a toggle's Thumb is a child of its Track.
	struct UiControlParts
	{
		UiNodeId Track;
		UiNodeId Fill;
		UiNodeId Thumb;
		UiNodeId Mark;
		UiNodeId Mixed;
		UiNodeId Label;
		UiNodeId Decrement;
		UiNodeId Increment;
		UiNodeId Popup; // Dropdown: its option list, a popup (a child of the root).
	};

	// The data every control shares (value, range, check state, parts, ...). Built-in
	// controls read the fields they document; custom controls may use Min/Max/Value/Step for
	// a value (UiDocument::SetValue/OnValue work for them) and keep anything else in their
	// own UiControlBehavior instance.
	struct UiControl
	{
		UiControlKind Kind = UiControlKind::None;
		UiOrientation Orientation = UiOrientation::Horizontal;
		// Slider range and value (scroll bars mirror their target: Min 0, Max the maximum
		// scroll offset, Value the offset). Step > 0 snaps values to Min + k * Step.
		float Min = 0.0f;
		float Max = 1.0f;
		float Value = 0.0f;
		float Step = 0.0f;	   // 0: continuous; keys move 1 % of the range.
		float PageStep = 0.0f; // 0: 10 % of the range (scroll bars: the viewport length).
		UiCheckState Check = UiCheckState::Unchecked;
		bool ReadOnly = false; // Focusable and hoverable, but the value never changes by input.
		UiTrackClick TrackClick = UiTrackClick::Jump;
		// Scroll bars.
		UiNodeId ScrollTarget; // A clipped node; its MaxScroll/Scroll on this axis drive the bar.
		UiScrollBarVisibility Visibility = UiScrollBarVisibility::Auto;
		float MinThumbLength = 16.0f; // Logical units.
		float FadeDelaySeconds = 1.0f;
		float FadeSeconds = 0.3f;
		// Sliders: >= 0 makes the document write the value, with this many decimals, into
		// the Label part's text whenever it changes (the label needs fonts).
		std::int32_t LabelDecimals = -1;
		// List views and dropdowns: options of index i occupy [i, i + 1) x ItemExtent of the
		// ScrollTarget's content (virtualized lists whose rows exist only while visible);
		// 0 reveals options by their laid-out bounds. ItemCount > 0 overrides the number of
		// registered options (virtualized lists).
		float ItemExtent = 0.0f;
		std::uint32_t ItemCount = 0;
		UiControlParts Parts;
	};

	enum class UiPopupSide : std::uint8_t
	{
		Below, // Under Anchor (flipped above when it does not fit).
		Above,
		Right, // Beside Anchor (flipped to the left when it does not fit).
		Left,
		AtPoint, // At Point (canvas logical units), flipped up/left when it does not fit.
		Center,	 // Centered in the canvas.
	};

	// How UiDocument::OpenPopup places and dismisses a popup.
	struct UiPopupDesc
	{
		UiNodeId Anchor; // Placement reference; focus returns to it (or the prior focus) on close.
		UiPoint Point;
		UiPopupSide Side = UiPopupSide::Below;
		UiPoint Offset;				   // Added after placement (a gap).
		bool MatchAnchorWidth = false; // At least as wide as the anchor (dropdown lists).
		bool Modal = false;			   // Only this popup and those above it take input; Tab stays inside.
		bool LightDismiss = true;	   // A press outside it (and its anchor) closes it.
		bool CloseOnEscape = true;
		bool CloseOnActivate = false; // Clicking or activating a node inside closes it (menus).
		bool FocusFirst = true;		  // Focus its first focusable node on open.
	};

	enum class UiThemeClass : std::uint32_t
	{
		None,
		Panel,
		Label,
		Button,
		TextField,
		ScrollView,
		ScrollBar,
		ScrollThumb,
		Checkbox,
		CheckBox, // The checkbox's box.
		CheckMark,
		CheckMixed,
		Toggle,
		ToggleTrack,
		ToggleKnob,
		Slider,
		SliderTrack,
		SliderFill,
		SliderThumb,
		SliderTick,
		SliderValue,
		ScrollButton,
		Popup,		   // Menus, dropdown lists: a raised panel.
		MenuItem,	   // Menu entries and dropdown/list options.
		MenuSeparator, // A thin rule between menu entries.
		ListView,
		Dropdown,
		DropdownArrow,
		RadioOption, // A radio button row: [circle [dot], label].
		RadioCircle,
		RadioDot,
		Tooltip,
		ModalScrim, // The full-canvas dimmer behind a modal dialog.
		Dialog,
		DialogTitle,
		Count
	};

	// Which parts of a theme class a themed node takes (UiDocument::SetThemeClass).
	enum class UiThemeApply : std::uint8_t
	{
		None = 0,
		Paint = 1u << 0,  // Paint fields (colors, border, radius, opacity, transition) and the class's state rules.
		Layout = 1u << 1, // Width, Height, MinSize, Padding and Gap (axes swapped for vertical controls).
		Text = 1u << 2,	  // The theme's fonts and the class's text size, for nodes with text.
		All = Paint | Layout | Text
	};

	constexpr UiThemeApply operator|(UiThemeApply a, UiThemeApply b)
	{
		return static_cast<UiThemeApply>(static_cast<std::uint8_t>(a) | static_cast<std::uint8_t>(b));
	}

	constexpr bool HasApply(UiThemeApply apply, UiThemeApply flag)
	{
		return (static_cast<std::uint8_t>(apply) & static_cast<std::uint8_t>(flag)) != 0;
	}

	class UiTheme;

	enum class UiNavDirection : std::uint8_t
	{
		Up,
		Down,
		Left,
		Right
	};

	enum class UiPaintKind : std::uint8_t
	{
		Solid,
		Glyph,		// MSDF glyph (Text::AtlasPageFormat::Distance page).
		Image,
		ColorGlyph, // Bitmap-font glyph (Text::AtlasPageFormat::Color page): straight sRGB texels, sampled nearest, times Color.
	};

	struct UiPaintQuad
	{
		UiNodeId Node;
		UiPaintKind Kind = UiPaintKind::Solid;
		UiRect Bounds; // Logical units, top left origin, positive down.
		UiRect Clip;
		UiColor Color; // Premultiplied linear RGBA (the tint for images).
		// Solid: a gradient from Color to ColorEnd (premultiplied) across Bounds.
		UiGradient Gradient = UiGradient::None;
		UiColor ColorEnd;
		std::uint32_t AtlasPage = Text::NoAtlasPage;
		UiRect Uv;					// Normalized, top-down atlas/texture coordinates.
		float DistanceRange = 0.0f; // Atlas texels; renderer uses derivatives for screen coverage.
		// Solid: rounded corners and an inner border ring (premultiplied), logical units.
		float CornerRadius = 0.0f;
		float BorderWidth = 0.0f;
		UiColor BorderColor;
		// Image: renderer-defined handles from UiImage.
		std::uint32_t Texture = 0;
		std::uint32_t Sampler = 0;
		// Glyphs and images: x is shifted by Shear x (ShearPivotY - y) (synthetic italics).
		float Shear = 0.0f;
		float ShearPivotY = 0.0f;
		UiBlend Blend = UiBlend::Normal; // Images only.
		float Glint = 0.0f;				 // Images only: UiImage::Glint.
		std::int32_t Layer = 0;			 // The node's effective UiStyle::Layer (set by Paint).

		bool operator==(const UiPaintQuad&) const = default;
	};

	enum class UiEventKind : std::uint8_t
	{
		Enter,
		Leave,
		Press,
		Release,
		Click,
		Focus,
		Blur,
		Cancel,
		TextChanged,	// An editable node's committed text changed.
		Submit,			// Enter in a single-line editable node.
		ValueChanged,	// A control's value or check state changed by input (Value: the new value).
		ValueCommitted, // The end of a value change: drag release, key, click (Value: the committed value).
		PopupOpened,	// Node: the popup.
		PopupClosed,	// Node: the popup (light dismiss, Escape, activation or ClosePopup).
		ContextMenu,	// Node: the target a context menu opened for (before PopupOpened).
		ButtonDown,		// Any pointer button pressed over Node (empty: over no hit-testable node); Button, Position, Modifiers.
		ButtonUp,		// Any pointer button released (Node: under the pointer).
		DoubleClick,	// After the second Click on the same node within the double-click time and distance (Count 2).
		KeyDown,		// UiDocument::KeyEvent: Node is the focused node (or the root); Key, Modifiers. Repeats repeat.
		KeyUp,
		DragStart,		// Node: the source (UiDocument::BeginDrag); Payload.
		DragOver,		// Node: under the pointer (may be empty) on every pointer move while dragging; Source, Payload, Position.
		Drop,			// Node: where the drag ended (may be empty); Source, Payload, Position, Button.
		DragEnd,		// Node: the source, after Drop or CancelDrag; Value 1 when dropped, 0 when cancelled.
	};

	enum class UiPointerButton : std::uint8_t
	{
		Left, // The primary button (PointerDown/PointerUp).
		Right,
		Middle,
		Back,
		Forward
	};

	struct UiKeyModifiers
	{
		bool Shift = false;
		bool Control = false; // The platform's shortcut modifier (Command on macOS).
		bool Alt = false;
	};

	struct UiEvent
	{
		UiEventKind Kind = UiEventKind::Enter;
		UiNodeId Node;
		// ValueChanged/ValueCommitted: the slider value, the scroll offset, or the check
		// state (0 unchecked, 1 checked, 0.5 mixed).
		float Value = 0.0f;
		// Pointer events (ButtonDown/Up, Click, DoubleClick, drag events): canvas logical units.
		UiPoint Position;
		UiPointerButton Button = UiPointerButton::Left;
		UiKeyModifiers Modifiers;
		std::uint32_t Count = 0; // Click/DoubleClick: consecutive clicks on the node (1, 2, 3, ...).
		std::uint32_t Key = 0;	 // KeyDown/KeyUp: the application's key code (UiDocument::KeyEvent).
		UiNodeId Source;		 // Drag events: the drag source.
		std::uint64_t Payload = 0;
	};

	// UiDocument::BeginDrag.
	struct UiDragDesc
	{
		std::uint64_t Payload = 0; // Application data carried by the drag events.
		// True: drops when the primary button is released (press-drag-release). False: the
		// drag follows the pointer with no button held and drops on the next press of any
		// button (click to pick up, click to place); that press is not delivered otherwise.
		bool EndOnRelease = true;
	};

	// Keys the document handles itself; the input adapter maps platform keys.
	enum class UiKey : std::uint8_t
	{
		Left,
		Right,
		Up,
		Down,
		Home,
		End,
		Backspace,
		Delete,
		Enter,
		Space,
		Tab,
		Escape,
		A,
		C,
		V,
		X,
		PageUp,
		PageDown
	};

	// Text from byte Begin up to the next span's Begin is drawn in Color (straight alpha,
	// multiplied by the node's text alpha). Text before the first span uses the text color.
	struct UiTextColorSpan
	{
		std::uint32_t Begin = 0;
		UiColor Color;

		bool operator==(const UiTextColorSpan&) const = default;
	};

	// Text formats a style span applies (rich text). Bold widens glyphs (layout includes
	// it); the others are paint-only.
	enum class UiTextFormat : std::uint8_t
	{
		None = 0,
		Bold = 1u << 0,			 // Drawn again FontStyleMetrics::BoldOffset to the right; advances grow by it.
		Italic = 1u << 1,		 // Sheared about the baseline (FontStyleMetrics::ItalicShear).
		Underline = 1u << 2,
		Strikethrough = 1u << 3,
		Obfuscated = 1u << 4, // A random glyph of the same advance, re-picked on every Paint.
		Shadow = 1u << 5,	  // A copy behind the text (UiTextOptions::Shadow).
	};

	constexpr UiTextFormat operator|(UiTextFormat a, UiTextFormat b)
	{
		return static_cast<UiTextFormat>(static_cast<std::uint8_t>(a) | static_cast<std::uint8_t>(b));
	}

	constexpr UiTextFormat operator&(UiTextFormat a, UiTextFormat b)
	{
		return static_cast<UiTextFormat>(static_cast<std::uint8_t>(a) & static_cast<std::uint8_t>(b));
	}

	constexpr bool HasFormat(UiTextFormat formats, UiTextFormat flag)
	{
		return (formats & flag) == flag && flag != UiTextFormat::None;
	}

	// Text from byte Begin up to the next span's Begin: Color (straight alpha, linear)
	// multiplies the text colour (and the Colors span there, if any) and Format applies.
	// A client maps its own markup (format codes, tags) onto spans; the engine parses none.
	struct UiTextStyleSpan
	{
		std::uint32_t Begin = 0;
		UiColor Color{ 1.0f, 1.0f, 1.0f, 1.0f };
		UiTextFormat Format = UiTextFormat::None;

		bool operator==(const UiTextStyleSpan&) const = default;
	};

	struct UiTextShadow
	{
		UiPoint Offset{ 1.0f, 1.0f }; // In font pixels (FontStyleMetrics::Pixel: a bitmap font's pixel, size / 16 otherwise).
		// Multiplies the glyph's linear colour (MultiplyTextColor) or replaces it; straight
		// alpha. The default is a quarter of the display (sRGB) value.
		UiColor Color{ 0.0508761f, 0.0508761f, 0.0508761f, 1.0f };
		bool MultiplyTextColor = true;

		bool operator==(const UiTextShadow&) const = default;
	};

	struct UiTextOptions
	{
		Text::TextDirection Direction = Text::TextDirection::Auto;
		std::string Language;				 // BCP 47.
		std::vector<UiTextColorSpan> Colors; // Sorted by Begin; recoloring does not relayout.
		// Sorted by Begin. Changing them relayouts only when the bold ranges change.
		std::vector<UiTextStyleSpan> Styles;
		UiTextShadow Shadow; // For spans with UiTextFormat::Shadow.
		// Snap every glyph's origin to whole framebuffer pixels (bitmap faces always snap).
		bool PixelSnap = false;
	};

	struct UiTextEditOptions
	{
		bool Multiline = false;			   // Enter inserts a line break instead of submitting.
		std::uint32_t MaxBytes = 1u << 16; // Committed UTF-8 bytes (insertions beyond are truncated at a grapheme).
		bool KeepsTab = false;			   // Tab stays with the application (text completion) instead of moving focus.
	};

	// A logical selection in byte offsets of GetText(); Anchor == Caret is a caret.
	struct UiTextSelection
	{
		std::uint32_t Anchor = 0;
		std::uint32_t Caret = 0;
	};

	struct UiClipboard
	{
		std::function<std::string()> Read;
		std::function<void(std::string_view)> Write;
	};

	// Easing curves for tweens: t (0 .. 1, clamped) to progress. Back and Elastic overshoot
	// past 1 (and Back's In side dips below 0); Smooth is smoothstep.
	enum class UiEase : std::uint8_t
	{
		Linear,
		InQuad,
		OutQuad,
		InOutQuad,
		InCubic,
		OutCubic,
		InOutCubic,
		InQuart,
		OutQuart,
		InOutQuart,
		InSine,
		OutSine,
		InOutSine,
		InExpo,
		OutExpo,
		InOutExpo,
		InBack,
		OutBack,
		InOutBack,
		OutElastic,
		OutBounce,
		Smooth,
	};

	float UiEaseValue(UiEase ease, float t);

	// Style properties a tween animates; unset ones are left alone. Width and Height are
	// logical units (the style's length becomes UiLength::Pixels); Offset is UiStyle::Offset
	// (absolute nodes); Translate, Scale and Opacity are the paint-only style fields.
	struct UiTweenValues
	{
		std::optional<float> Width;
		std::optional<float> Height;
		std::optional<UiPoint> Offset;
		std::optional<UiPoint> Translate;
		std::optional<float> Scale;
		std::optional<float> Opacity;
	};

	struct UiTweenDesc
	{
		float Seconds = 0.25f; // 0 .. 60; 0 jumps at the end of Delay.
		float Delay = 0.0f;	   // 0 .. 60.
		UiEase Ease = UiEase::OutCubic;
		// TweenChildren: child i starts Stagger x i seconds after Delay (counted from the last
		// child with ReverseStagger).
		float Stagger = 0.0f;
		bool ReverseStagger = false;
		// Runs once from Update when every property of the call reached its target. A
		// property taken over by a later tween, or stopped short, cancels it.
		std::function<void()> OnComplete;
	};

	class UiControlBehavior;
	class UiControlContext;

	// Retained document independent of Scene, Transform, SDL and any renderer.
	// Single-thread owner. The atlas passed to Paint must outlive its paint list.
	class UiDocument final
	{

	  public:

		UiDocument();

		~UiDocument();

		UiDocument(const UiDocument&) = delete;

		UiDocument& operator=(const UiDocument&) = delete;

		UiNodeId GetRoot() const;

		UiNodeId Create(UiNodeId parent);

		bool Remove(UiNodeId node); // Removes descendants; root removal returns false.

		bool Contains(UiNodeId node) const;

		void Reparent(UiNodeId node, UiNodeId parent); // Appends in paint/tab order; rejects cycles.

		void MoveToEnd(UiNodeId node); // Last of those beside it.

		// Paint-only changes (colors, corner radius, border) keep the cached layout.
		void SetStyle(UiNodeId node, const UiStyle& style);

		const UiStyle& GetStyle(UiNodeId node) const;

		// Paragraph text: bidi, script itemization, cluster fallback through the
		// collection, and the style's alignment/wrapping/line spacing. Invalid UTF-8 is
		// replaced with U+FFFD. A null collection clears the text.
		void SetText(UiNodeId node, std::shared_ptr<const Text::FontCollection> fonts, std::string text, float size,
			const UiTextOptions& options = {});

		// One face, no fallback (compatibility overload).
		void SetText(UiNodeId node, std::shared_ptr<const Text::FontFace> face, std::string text, float size,
			Text::TextDirection direction = Text::TextDirection::Auto);

		const std::string& GetText(UiNodeId node) const;

		// The node's current paragraph layout, in content-box coordinates (null without text).
		const Text::TextLayout* GetTextLayout(UiNodeId node) const;

		void SetImage(UiNodeId node, const UiImage& image);

		void ClearImage(UiNodeId node);

		void SetScroll(UiNodeId node, UiPoint offset); // Clamped to content on the next Layout.

		UiPoint GetScroll(UiNodeId node) const;

		void Layout(UiPoint framebufferSize, float dpiScale = 1.0f);

		float GetDpiScale() const; // Of the last Layout (device pixels per logical unit).

		// Lays out again with the last canvas when the document changed since (empty before
		// the first Layout).
		UiRect GetBounds(UiNodeId node) const;

		bool IsLayoutCurrent() const; // False after a mutation until the next Layout.

		std::uint64_t GetLayoutRevision() const;

		// Nodes measured (not served from the measure cache) by the last Layout.
		std::uint32_t GetMeasuredNodeCount() const;

		// Rebuilds only the paint of nodes whose content, placement or atlas changed.
		// Lays out again first when needed. With a `parallelFor`, glyphs the atlas lacks are drawn
		// through it first: a new screen's worth of them on one thread is a dropped frame or three.
		const std::vector<UiPaintQuad>& Paint(Text::GlyphAtlas& atlas, const Text::GlyphAtlas::ParallelFor& parallelFor = {});

		// Nodes whose paint was rebuilt by the last Paint.
		std::uint32_t GetRepaintedNodeCount() const;

		// Generates the atlas entries of every glyph the laid-out document shows, with
		// distance fields built through parallelFor (for example JobSystem::ParallelFor),
		// so a following Paint only looks glyphs up. Lays out again first when needed. Returns the
		// number of glyphs added.
		std::size_t PrewarmGlyphs(Text::GlyphAtlas& atlas, const Text::GlyphAtlas::ParallelFor& parallelFor = {});

		// Input uses framebuffer pixels. Events and callbacks are deferred until input
		// routing ends; callbacks may mutate the document safely. HitTest, the pointer methods
		// and the other queries lay out again with the last canvas when needed.
		UiNodeId HitTest(UiPoint framebufferPoint) const;

		void PointerMove(UiPoint framebufferPoint);

		void PointerDown(UiPoint framebufferPoint, UiKeyModifiers modifiers = {});

		void PointerUp(UiPoint framebufferPoint);

		void CancelPointer(); // Platform focus loss / pointer cancellation.

		// Scrolls the innermost clipped, scrollable node under the point; true if it moved.
		bool Wheel(UiPoint framebufferPoint, UiPoint delta);

		// The pointer left this document (another canvas took it): hover ends. A pressed
		// node keeps its capture until PointerUp/CancelPointer.
		void PointerLeave();

		// Any pointer button: Left is PointerDown/PointerUp; the others only emit
		// ButtonDown/ButtonUp to the node under the pointer (no focus, press or click),
		// and drop a click-to-place drag. PointerDown/PointerUp also emit them for Left.
		void ButtonDown(UiPoint framebufferPoint, UiPointerButton button, UiKeyModifiers modifiers = {});

		void ButtonUp(UiPoint framebufferPoint, UiPointerButton button, UiKeyModifiers modifiers = {});

		// The last pointer position in canvas logical units (a dragged item's place).
		UiPoint GetPointerPosition() const;

		// Clicks on the same node within `seconds` (document time, advanced by Update) and
		// `distance` logical units count up (Click::Count) and the second emits DoubleClick.
		void SetDoubleClick(float seconds = 0.4f, float distance = 4.0f);

		// Drag and drop: from now until the drop, the pointer belongs to the drag: hover
		// follows it, DragOver goes to the node under it on every move and no Click is
		// emitted for the press that started it. Typically called from a Press or ButtonDown
		// handler. A removed source cancels silently.
		void BeginDrag(UiNodeId source, const UiDragDesc& desc = {});

		void CancelDrag(); // DragEnd (Value 0) without a Drop.

		bool IsDragging() const;

		UiNodeId GetDragSource() const;

		// Application key codes while the UI has the keyboard: KeyDown/KeyUp events to the
		// focused node, or to the root without focus. Independent of the editing keys
		// (KeyDown(UiKey)). True when a node has focus.
		bool KeyEvent(std::uint32_t key, bool down, UiKeyModifiers modifiers = {});

		void Focus(UiNodeId node); // Empty clears focus; unavailable targets are rejected.

		// Tab order (see UiStyle::TabIndex); wraps around.
		void FocusNext(bool backwards = false);

		// Moves focus to the nearest focusable node in a direction (keyboard arrows,
		// gamepad D-pad); without focus, focuses the first node in tab order. False when
		// nothing lies that way (no wrap-around).
		bool Navigate(UiNavDirection direction);

		// Arrow keys that the focused node does not use navigate (default on).
		void SetArrowNavigation(bool enabled);

		// Enter/Space/gamepad A: toggles checkboxes and toggles, clicks anything else.
		void ActivateFocused();

		UiNodeId GetFocus() const;

		std::vector<UiEvent> DrainEvents();

		// Drops the polling history without handing it out (keeps its capacity).
		void DiscardEvents();

		// One handler per node and event kind; an empty handler unregisters it. The document
		// owns handlers and removes them with their node. Setters from code stay silent.
		void On(UiNodeId node, UiEventKind kind, std::function<void(const UiEvent&)> handler);

		void OnClick(UiNodeId node, std::function<void()> handler);

		void OnValue(UiNodeId node, std::function<void(float)> handler);

		void OnChecked(UiNodeId node, std::function<void(bool)> handler);

		void OnText(UiNodeId node, std::function<void(const std::string&)> handler);

		// Drops handlers and value bindings (both capture gameplay state): call where the
		// captured objects go away while the document stays.
		void ClearCallbacks(UiNodeId node);

		void ClearCallbacks();

		// --- Names: gameplay addresses nodes by name instead of walking the tree. ---
		// A name maps to one node (a later SetName takes the name over); empty clears it.
		void SetName(UiNodeId node, std::string name);

		// The named node, or an invalid id when it does not exist (any more).
		UiNodeId Find(std::string_view name) const;

		// Name-addressed handlers and bindings; false when no node has the name.
		bool OnClick(std::string_view name, std::function<void()> handler);

		bool OnValue(std::string_view name, std::function<void(float)> handler);

		bool OnChecked(std::string_view name, std::function<void(bool)> handler);

		bool BindValue(std::string_view name, float& value);

		bool BindChecked(std::string_view name, bool& value);

		// Sees every dispatched event before the node's own handler (interface sounds,
		// analytics); empty removes it. Kept by ClearCallbacks.
		void SetObserver(std::function<void(const UiEvent&)> observer);

		// --- Value bindings. ---
		// Two-way: input changes call set (with the dispatched callbacks), and every Update
		// shows get()'s value when it changed elsewhere (no events). Gameplay never tracks
		// which control shows which value: bind once, the document keeps them in sync. The
		// binding goes with its node (or Unbind). Checkboxes and toggles read and write 0/1.
		void BindValue(UiNodeId node, std::function<float()> get, std::function<void(float)> set);

		// Binds to a variable that outlives the document (settings, gameplay state).
		void BindValue(UiNodeId node, float& value);

		void BindChecked(UiNodeId node, bool& value);

		void Unbind(UiNodeId node);

		// Called automatically by UiRuntime after routing input and by Update for standalone
		// documents. New events produced by a callback wait for the next dispatch. DrainEvents
		// is an independent polling API and cannot steal callback notifications.
		void DispatchCallbacks();

		// Lays the document out again with the last canvas when it changed since the last
		// Layout (no-op before the first Layout).
		void EnsureLayout();

		// --- Controls (critical-path item 79). ---
		// Makes a node a control: it becomes hit-testable (and focusable unless its behaviour
		// says otherwise); parts must be descendants (see UiControlParts). control.Kind picks a
		// built-in type (Custom keeps the node's current behaviour and replaces its data). The
		// value is clamped and snapped. Kind None removes the behaviour. Throws
		// std::invalid_argument for an invalid range, step, parts or scroll target.
		void SetControl(UiNodeId node, const UiControl& control);

		// Attaches the control type registered under `type` (UiControlRegistry: the built-in
		// names or a gameplay control) with its data.
		void SetControl(UiNodeId node, std::string_view type, const UiControl& control = {});

		// Attaches a control instance (a behaviour that is not registered by name).
		void SetControl(UiNodeId node, std::unique_ptr<UiControlBehavior> behavior, const UiControl& control = {});

		// Attaches a new T and returns it: document.AttachControl<HealthBar>(node).
		template <class T> T& AttachControl(UiNodeId node, const UiControl& control = {})
		{
			auto behavior = std::make_unique<T>();
			T& typed = *behavior;
			SetControl(node, std::move(behavior), control);
			return typed;
		}

		// The node's control behaviour (null when it is not a control).
		UiControlBehavior* GetControlBehavior(UiNodeId node) const;

		const UiControl& GetControl(UiNodeId node) const;

		// From code: clamped and snapped, no events. Scroll bars set their target's offset;
		// selection owners take the selected index (-1: none), clamped to the options.
		void SetValue(UiNodeId node, float value);

		float GetValue(UiNodeId node) const;

		void SetChecked(UiNodeId node, UiCheckState state); // From code: no events.

		UiCheckState GetChecked(UiNodeId node) const;

		// Registers an extra part: slider Tick marks at `value` (direct children of the
		// slider), or Options of a selection owner at the integral index `value` (inside a
		// radio group or list view, anywhere for a dropdown; the node becomes an Option
		// control: hit-testable, never focusable). Registering an index again moves it (virtual
		// rows); UiPartRole::None releases it. Throws std::invalid_argument otherwise.
		void SetPartRole(UiNodeId part, UiNodeId control, UiPartRole role, float value = 0.0f);

		// The option node showing an index of a selection owner (empty when not bound).
		UiNodeId FindOption(UiNodeId owner, std::uint32_t index) const;

		std::uint32_t GetOptionCount(UiNodeId owner) const; // ItemCount, else the registered options.

		// --- Popups: menus, dropdown lists, tooltips, modal dialogs. ---
		// A popup is a child of the root that the document shows, places (after Layout, in
		// canvas logical units, kept inside the canvas), paints above everything else in
		// opening order and dismisses. Opening an open popup moves it to the top and
		// replaces its description. Throws std::invalid_argument for a node that is not a
		// child of the root, or an unknown anchor.
		void OpenPopup(UiNodeId popup, const UiPopupDesc& desc = {});

		bool ClosePopup(UiNodeId popup); // Also closes every popup opened after it.

		void CloseAllPopups();

		bool IsPopupOpen(UiNodeId popup) const;

		UiNodeId GetTopPopup() const;

		// Tooltips: after the pointer rests on target (or a descendant) for delaySeconds
		// (through Update), tooltip opens below the pointer; leaving, pressing or scrolling
		// closes it. An empty tooltip removes the registration.
		void SetTooltip(UiNodeId target, UiNodeId tooltip, float delaySeconds = 0.5f);

		// Context menus: OpenContextMenu opens the menu registered on the node under the
		// point (or its nearest ancestor) at the point; OpenContextMenuForFocus opens the
		// focused node's (or its ancestors') below it. False when there is none.
		void SetContextMenu(UiNodeId target, UiNodeId menu);

		bool OpenContextMenu(UiPoint framebufferPoint);

		bool OpenContextMenuForFocus();

		// Closes the light-dismiss popups, as a press outside all of them would (a press on
		// another canvas: UiCanvasRouter calls it).
		void DismissPopups();

		// Adjusts the scroll of clipped ancestors so the node's bounds are visible. Requires
		// a current Layout; the new offsets apply at the next Layout.
		void ScrollIntoView(UiNodeId node);

		// --- Visual states and theming. ---
		// Rules applied after the theme class's rules (per-node overrides).
		void SetStateRules(UiNodeId node, std::vector<UiStateRule> rules);

		const std::vector<UiStateRule>& GetStateRules(UiNodeId node) const;

		UiState GetState(UiNodeId node) const;

		// The paint the node is drawn with, as of the last Paint or Update.
		const UiResolvedVisual& GetVisual(UiNodeId node) const;

		// The document theme (a default dark theme without fonts initially). Changing it
		// re-applies every themed node. Null is rejected.
		void SetTheme(std::shared_ptr<const UiTheme> theme);

		const std::shared_ptr<const UiTheme>& GetTheme() const;

		// Themes a node now and on every SetTheme (UiThemeClass::None unthemes it, keeping
		// its current style).
		void SetThemeClass(UiNodeId node, UiThemeClass themeClass, UiThemeApply apply = UiThemeApply::All);

		UiThemeClass GetThemeClass(UiNodeId node) const;

		// Advances tweens, paint transitions, toggle knobs and overlay scroll bar fades by seconds
		// and resolves visual states. True while anything is still animating. Knob motion
		// needs a Layout afterwards (IsLayoutCurrent turns false).
		bool Update(float seconds);

		bool IsAnimating() const;

		// --- Tweens: style properties animated over time by Update. ---
		// Eases the node's properties from their current values (or `from`, applied at once,
		// before Delay) to `to`. A property already tweening on the node is taken over from
		// where it is, so reversing mid-way stays smooth. Layout properties lay the document out
		// again every frame they move; paint properties only repaint. Throws
		// std::invalid_argument for non-finite or out-of-range values or timings.
		void Tween(UiNodeId node, const UiTweenValues& to, const UiTweenDesc& desc = {}, const UiTweenValues& from = {});

		// The same tween on every direct child, staggered (UiTweenDesc::Stagger); OnComplete
		// runs once after the last child.
		void TweenChildren(UiNodeId parent, const UiTweenValues& to, const UiTweenDesc& desc = {}, const UiTweenValues& from = {});

		// Ends the node's tweens, at their targets (finish; their OnComplete still runs) or
		// where they are.
		void StopTweens(UiNodeId node, bool finish = false);

		bool IsTweening(UiNodeId node) const;

		// Changes whenever Paint's output changed (render surfaces redraw only then).
		std::uint64_t GetPaintRevision() const;

		// --- Editable text (critical-path item 79). ---
		// Editable nodes are focusable and hit-testable; they need text fonts. Carets move
		// by grapheme clusters, words (Control) and lines; Shift extends the selection.
		void SetEditable(UiNodeId node, bool editable, const UiTextEditOptions& options = {});

		bool IsEditable(UiNodeId node) const;

		UiTextSelection GetSelection(UiNodeId node) const;

		void SetSelection(UiNodeId node, UiTextSelection selection); // Snapped to caret stops.

		// Routes to the focused node: editing and caret keys for editable nodes, Tab focus
		// traversal and Enter/Space activation otherwise. True when consumed.
		bool KeyDown(UiKey key, UiKeyModifiers modifiers = {});

		// Committed text from the platform (after IME composition). Replaces the selection.
		void TextInput(std::string_view utf8);

		// IME preedit shown at the caret (underlined), not part of GetText(); empty ends
		// it. cursor is a byte offset in the preedit text.
		void SetComposition(std::string_view utf8, std::uint32_t cursor);

		const std::string& GetComposition() const;

		void SetClipboard(UiClipboard clipboard);

		// True while an editable node has focus: start platform text input.
		bool WantsTextInput() const;

		// The caret rectangle of the focused editable node in framebuffer pixels (IME
		// candidate window placement); empty otherwise. Requires current Layout.
		UiRect GetTextInputRect() const;

		// Caret blink phase; the application owns the timing (UiRuntime blinks every canvas).
		void SetCaretVisible(bool visible);

		// Changes each time a node gains focus, by any path (Focus, pointer, Tab, popups). A
		// canvas router uses it to give the keyboard to a document that focused a node itself.
		std::uint64_t GetFocusRevision() const;

	  private:

		friend class UiControlContext;

		struct Impl;
		std::unique_ptr<Impl> impl;

	};

} // namespace Swim::UI

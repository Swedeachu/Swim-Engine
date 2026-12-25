#pragma once

#include "Editor/Ui/Icons.h"
#include "Editor/Ui/Style.h"
#include "Engine/Input/InputSystem.h"
#include "Engine/Systems/Text/GlyphAtlas.h"
#include "Engine/Systems/Text/TextLayout.h"
#include "Engine/Systems/UI/UiDocument.h"

#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace SwimEditor
{

	struct Point
	{
		float X = 0.0f;
		float Y = 0.0f;
	};

	// Logical units, top left origin. Panels are laid out by cutting pieces off a rectangle.
	struct Rect
	{
		float X = 0.0f;
		float Y = 0.0f;
		float W = 0.0f;
		float H = 0.0f;

		float Right() const { return X + W; }

		float Bottom() const { return Y + H; }

		bool Contains(Point p) const { return p.X >= X && p.Y >= Y && p.X < X + W && p.Y < Y + H; }

		Rect CutTop(float height);

		Rect CutBottom(float height);

		Rect CutLeft(float width);

		Rect CutRight(float width);

		Rect Inset(float x, float y) const { return { X + x, Y + y, std::max(0.0f, W - 2 * x), std::max(0.0f, H - 2 * y) }; }

		Rect Inset(float all) const { return Inset(all, all); }

		Rect Intersect(const Rect& other) const;

		Rect Center(float width, float height) const { return { X + (W - width) * 0.5f, Y + (H - height) * 0.5f, width, height }; }
	};

	using WidgetId = std::uint64_t;

	struct Interaction
	{
		bool Hovered = false;
		bool Held = false;	   // The left button went down on it and is still down.
		bool Pressed = false;  // This frame.
		bool Released = false; // This frame, wherever the pointer is.
		bool Clicked = false;  // Released over it, and not dragged.
		bool DoubleClicked = false;
		bool RightClicked = false;
		bool DragStarted = false;
		bool Dragging = false;
		Point Delta; // Of the pointer this frame, while dragging.
	};

	// What an editing control reports: Changed while it changes, Committed when that is over
	// (the button let go, Enter, focus lost), so that a whole drag becomes one undo step.
	struct EditResult
	{
		bool Changed = false;
		bool Committed = false;

		EditResult& operator|=(const EditResult& other)
		{
			Changed |= other.Changed;
			Committed |= other.Committed;
			return *this;
		}
	};

	enum class Align : std::uint8_t
	{
		Left,
		Center,
		Right,
	};

	enum class Font : std::uint8_t
	{
		Regular,
		Bold,
		Mono,
	};

	struct GuiFonts
	{
		std::shared_ptr<const Swim::Text::FontCollection> Regular;
		std::shared_ptr<const Swim::Text::FontCollection> Bold;
		std::shared_ptr<const Swim::Text::FontCollection> Mono;
	};

	struct DragPayload
	{
		std::string Type; // "entity", "asset", "panel".
		std::string Data;
		std::string Label;
	};

	// The editor's own interface: it is drawn anew every frame from what there is (the scene,
	// the selection), so nothing shown can be out of date, and its output is the engine's list
	// of UI quads, drawn in one instanced call (docs/Editor.md). Widgets are functions; the
	// state they need between frames (focus, scroll, open popups) is kept here by id.
	class Gui
	{

	  public:

		// --- Frame

		void SetFonts(GuiFonts value) { fonts = std::move(value); }

		void SetIcons(const IconAtlas* atlas, std::uint32_t texture, std::uint32_t sampler)
		{
			icons = atlas;
			iconTexture = texture;
			iconSampler = sampler;
		}

		// What somebody else has for now: the game, or the view while the camera flies.
		struct Taken
		{
			bool Keys = false; // The interface sees no key, not even that Ctrl is held.
			std::optional<Point> Pointer; // It is hidden and moves something: for the interface it rests here.
		};

		void Begin(const Swim::Input::InputSystem& input, Swim::Text::GlyphAtlas& glyphs, Point size, float scale, double seconds, const Taken& taken);

		// The quads of the frame; valid until the next Begin.
		std::span<const Swim::UI::UiPaintQuad> End();

		Point GetSize() const { return size; }

		float GetScale() const { return scale; }

		Point GetMouse() const { return mouse; }

		Point GetMouseDelta() const { return { mouse.X - lastMouse.X, mouse.Y - lastMouse.Y }; }

		float GetWheel() const { return wheel; }

		void EatWheel() { wheel = 0.0f; }

		bool IsShift() const { return shift; }

		bool IsControl() const { return control; }

		bool IsAlt() const { return alt; }

		// A key pressed this frame (repeats included) with exactly these modifiers, while no
		// text is being edited and no dialog is up. Asking uses it up.
		bool Shortcut(Swim::Platform::KeyCode key, bool withControl = false, bool withShift = false);

		bool KeyPressed(Swim::Platform::KeyCode key) const; // Whatever has the focus.

		Swim::Platform::CursorShape GetCursor() const { return cursor; }

		void SetCursor(Swim::Platform::CursorShape shape) { cursor = shape; }

		bool WantsText() const { return editing != 0; }

		// Some widget has the pointer, or a popup is open.
		bool IsBusy() const { return active != 0 || !popups.empty(); }

		bool IsMouseDown() const { return down[0]; }

		double GetSeconds() const { return time; }

		// How deep clips, names, scroll areas and popups are nested, to get back there when what
		// was being drawn did not end them (it threw).
		struct Mark
		{
			std::size_t Clips = 0;
			std::size_t Ids = 0;
			std::size_t Path = 0;
			std::size_t Scrolls = 0;
			std::size_t Popups = 0;
			std::size_t Layers = 0;
			int Layer = 0;
		};

		Mark GetMark() const { return { clips.size(), ids.size(), path.size(), scrolls.size(), openPopups.size(), layerStack.size(), layer }; }

		void Return(const Mark& mark)
		{
			clips.resize(std::min(clips.size(), mark.Clips));
			ids.resize(std::min(ids.size(), mark.Ids));
			path.resize(std::min(path.size(), mark.Path));
			scrolls.resize(std::min(scrolls.size(), mark.Scrolls));
			openPopups.resize(std::min(openPopups.size(), mark.Popups));
			layerStack.resize(std::min(layerStack.size(), mark.Layers));
			layer = mark.Layer;
		}

		// --- Painting

		void Fill(const Rect& rect, const Color& color, float radius = 0.0f);

		void Box(const Rect& rect, const Color& fill, const Color& border, float radius = 0.0f, float width = 1.0f);

		void GradientFill(const Rect& rect, const Color& from, const Color& to, bool horizontal, float radius = 0.0f);

		void Shadow(const Rect& rect, float radius);

		void DrawIcon(Icon icon, const Rect& rect, const Color& color, float iconSize = 16.0f);

		// A picture registered with the renderer, cut to fill the rectangle.
		void Image(const Rect& rect, std::uint32_t texture, float aspect);

		// Cut off with "..." when it does not fit.
		void Text(std::string_view text, const Rect& rect, const Color& color, Align align = Align::Left, float fontSize = Style::FontSize,
			Font font = Font::Regular);

		// Wrapped; the height it took. With `draw` false it only measures.
		float TextBlock(std::string_view text, const Rect& rect, const Color& color, float fontSize = Style::FontSize, Font font = Font::Regular,
			bool draw = true);

		float MeasureText(std::string_view text, float fontSize = Style::FontSize, Font font = Font::Regular);

		void PushClip(const Rect& rect);

		void PopClip();

		const Rect& GetClip() const { return clips.back(); }

		// --- Identity. A widget's id comes from its label and the ids around it.

		void PushId(std::string_view name);

		void PushId(std::uint64_t number) { PushId(std::to_string(number)); }

		void PopId();

		// Names from here on begin with this one alone, whatever is around it.
		void PushRoot(std::string_view name);

		void PopRoot() { PopId(); }

		WidgetId MakeId(std::string_view name) const;

		Interaction Interact(std::string_view name, const Rect& rect);

		bool IsHovered(const Rect& rect) const; // Not covered by a popup and inside the clip.

		// --- Controls

		bool Button(std::string_view label, const Rect& rect, bool enabled = true, bool primary = false);

		bool IconButton(std::string_view name, Icon icon, const Rect& rect, std::string_view tooltip, bool on = false, bool enabled = true,
			const Color* tint = nullptr);

		bool Checkbox(std::string_view name, const Rect& rect, bool& value, bool mixed = false);

		// A number that is dragged sideways, or typed after a double click.
		struct NumberOptions
		{
			double Min = -1.0e300;
			double Max = 1.0e300;
			double Step = 0.0; // Per unit of dragging; 0: by the size of the value.
			bool Integer = false;
			bool Slider = false; // Shows how far between Min and Max.
			bool Mixed = false;	 // The selected things differ.
			const Color* Mark = nullptr; // A stripe at the left (axis colours).
		};

		EditResult Number(std::string_view name, const Rect& rect, double& value, const NumberOptions& options);

		EditResult TextField(std::string_view name, const Rect& rect, std::string& value, std::string_view hint = {}, Icon icon = Icon::None,
			bool mixed = false);

		// Every keystroke counts as a change (search fields).
		EditResult LiveTextField(std::string_view name, const Rect& rect, std::string& value, std::string_view hint = {}, Icon icon = Icon::None);

		// Puts the keyboard into a text field and selects what is in it.
		void FocusText(std::string_view name);

		bool Combo(std::string_view name, const Rect& rect, std::string& value, std::span<const std::string> choices, bool mixed = false);

		// Linear colour with a picker behind it.
		EditResult ColorField(std::string_view name, const Rect& rect, std::array<float, 4>& value, bool withAlpha, bool mixed = false);

		// --- Scrolling. Returns the rectangle to lay contents out in, moved up by the scroll;
		// EndScroll gets the height they took.

		Rect BeginScroll(std::string_view name, const Rect& rect, float contentHeight = -1.0f);

		void EndScroll(float contentHeight);

		// Moves the scroll area that is open so that this part of it can be seen.
		void ScrollTo(float top, float bottom);

		float& State(std::string_view name, float initial = 0.0f) { return State(MakeId(name), initial); }

		float& State(WidgetId id, float initial) { return states.try_emplace(id, initial).first->second; }

		// --- Popups: above everything, closed by a click elsewhere or Escape.

		void OpenPopup(std::string_view name, const Rect& anchor);

		bool IsPopupOpen(std::string_view name) const;

		// The rectangle to draw into, or nothing when it is not open. Pair with EndPopup.
		std::optional<Rect> BeginPopup(std::string_view name, float width, float height);

		void EndPopup();

		void ClosePopup(); // The one that is being drawn, and all on top of it.

		void ClosePopups();

		// Rows for a menu drawn in a popup. Separators have no label.
		struct MenuItem
		{
			std::string Label;
			std::string Keys;
			bool Enabled = true;
			bool Checked = false;
			Icon Symbol = Icon::None;
			std::function<void()> Action;
			std::vector<MenuItem> Items; // Another menu beside it, instead of an action.
			Color Tint{ 0, 0, 0, 0 };	 // Of the symbol; without alpha the usual one.
		};

		// Draws a menu when its popup is open, and runs what was chosen.
		void Menu(std::string_view name, std::span<const MenuItem> items);

		// --- Dialogs: like popups, but in the middle, and nothing else can be used meanwhile.

		std::optional<Rect> BeginDialog(std::string_view name, float width, float height, std::string_view title);

		void EndDialog();

		// --- Drag and drop

		void StartDrag(DragPayload payload) { drag = std::move(payload); }

		const DragPayload* GetDrag() const { return drag ? &*drag : nullptr; }

		// Over the rectangle with a payload of this type: 1, and 2 when it was dropped there.
		int DropTarget(const Rect& rect, std::string_view type);

		void CancelDrag() { drag.reset(); }

		// A payload of this type was let go this frame and nobody took it yet; asking takes it.
		bool TakeDrop(std::string_view type);

		bool WasPressed() const { return pressed[0] || pressed[1]; }

		bool IsRightDown() const { return down[1]; }

		bool IsMiddleDown() const { return down[2]; }

		bool WasRightPressed() const { return pressed[1]; }

		bool WasMiddlePressed() const { return pressed[2]; }

		bool HasPopup() const { return !popups.empty(); }

		// --- Tooltips

		void Tooltip(const Rect& rect, std::string_view text);

		// --- Driving it without hands: where each widget was in the last frame, by the names
		// around it and its own ("Inspector/Light/Intensity").

		void SetRecording(bool value) { recording = value; }

		const std::map<std::string, Rect, std::less<>>& GetNames() const { return names; }

	  private:

		// What was chosen, to be run when all menus are gone.
		std::function<void()> DrawMenu(std::string_view name, std::span<const MenuItem> items);

		struct Popup
		{
			WidgetId Id = 0;
			Rect Anchor;
			Rect Area; // Where it was drawn last.
			bool Drawn = false;
			bool Fresh = true; // Opened this frame: the click that did it must not close it.
			bool Dialog = false;
			bool Beside = false; // Right of its anchor, not under it.
		};

		struct Scroll
		{
			WidgetId Id = 0;
			Rect Area;
			float Offset = 0.0f;
			bool BarHeld = false;
			bool BarHovered = false;
		};

		static Rect ThumbOf(const Rect& area, float contentHeight, float offset);

		struct EditState
		{
			std::string Text;
			std::string Before;
			std::uint32_t Caret = 0;
			std::uint32_t Anchor = 0;
			float ScrollX = 0.0f;
			double Blink = 0.0;
			std::vector<std::pair<std::string, std::uint32_t>> Undo;
			std::size_t UndoPosition = 0;
		};

		struct TextKey
		{
			std::string Text;
			std::uint32_t Size = 0; // 64ths.
			std::uint8_t Face = 0;
			std::uint32_t Wrap = 0;

			bool operator==(const TextKey&) const = default;
		};

		struct TextKeyHash
		{
			std::size_t operator()(const TextKey& key) const;
		};

		struct CachedText
		{
			std::shared_ptr<const Swim::Text::TextLayout> Layout;
			std::uint64_t Used = 0;
		};

		const Swim::Text::TextLayout& Layout(std::string_view text, float fontSize, Font font, float wrap = 0.0f);

		void DrawLayout(const Swim::Text::TextLayout& layout, float x, float y, const Color& color);

		void Emit(Swim::UI::UiPaintQuad quad);

		int CurrentLayer() const { return layer; }

		bool Covered(Point p) const; // By a popup above the layer being drawn.

		EditResult EditText(WidgetId id, std::string_view name, const Rect& rect, std::string& value, std::string_view hint, Icon icon, bool live,
			bool mixed);

		void BeginEditing(WidgetId id, std::string text);

		void PushUndo();

		void ReplaceSelection(std::string_view text);

		GuiFonts fonts;
		const IconAtlas* icons = nullptr;
		std::uint32_t iconTexture = 0;
		std::uint32_t iconSampler = 0;
		const Swim::Input::InputSystem* input = nullptr;
		Swim::Text::GlyphAtlas* glyphs = nullptr;

		Point size;
		float scale = 1.0f;
		double time = 0.0;
		double deltaTime = 0.0;
		std::uint64_t frame = 0;
		Point mouse;
		Point lastMouse;
		Point pressedAt;
		float wheel = 0.0f;
		bool down[3]{};
		bool pressed[3]{};
		bool released[3]{};
		bool shift = false;
		bool control = false;
		bool alt = false;
		std::vector<Swim::Platform::KeyCode> keys;
		Swim::Platform::CursorShape cursor = Swim::Platform::CursorShape::Arrow;

		static constexpr int LayerCount = 10; // The panels, floating things, popups on popups, tooltips.
		std::vector<Swim::UI::UiPaintQuad> layers[LayerCount];
		std::vector<Swim::UI::UiPaintQuad> output;
		int layer = 0;
		std::vector<Rect> clips;
		std::vector<WidgetId> ids;
		std::vector<std::string> path;
		std::unordered_map<WidgetId, float> states;
		std::unordered_map<TextKey, CachedText, TextKeyHash> texts;

		WidgetId active = 0; // The left button went down on it.
		bool dragging = false;
		WidgetId lastClick = 0;
		double lastClickTime = -10.0;
		Point lastClickAt;
		WidgetId editing = 0; // The text field with the keyboard.
		bool editingSeen = false;
		WidgetId wantsFocus = 0;
		bool focusNext = false; // Tab: the next field drawn takes the keyboard.
		EditState edit;
		double numberStart = 0.0; // Of a drag, without rounding.
		std::array<float, 3> pickerHsv{};
		WidgetId pickerFor = 0;

		WidgetId menuItem = 0; // The menu's row the pointer rests on, and since when.
		double menuItemSince = 0.0;
		std::vector<Popup> popups;
		std::vector<std::size_t> openPopups; // Being drawn.
		std::vector<Rect> floatingAreas;	 // Layer 1, last frame.
		std::vector<Rect> nextFloatingAreas;
		std::vector<Scroll> scrolls;
		std::vector<int> layerStack;

		std::optional<DragPayload> drag;
		bool dropped = false;

		std::string tooltip;
		Rect tooltipFor;
		double tooltipSince = 0.0;
		bool tooltipSeen = false;

		bool recording = false;
		std::map<std::string, Rect, std::less<>> names;
		std::map<std::string, Rect, std::less<>> nextNames;

	  public:

		// Panels that float above the docked ones: what is under them cannot be reached.
		void BeginFloating(const Rect& area);

		void EndFloating();

		// Painting only, above everything but tooltips (where a drop would go).
		void BeginOverlay();

		void EndOverlay();

	};

} // namespace SwimEditor
